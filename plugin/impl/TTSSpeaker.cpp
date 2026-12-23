#include "TTSSpeaker.h"
#include <systemaudioplatform.h>
#include <unistd.h>

#define INT_FROM_ENV(env, default_value) ((getenv(env) ? atoi(getenv(env)) : 0) > 0 ? atoi(getenv(env)) : default_value)
#define TTS_CONFIGURATION_STORE "/opt/persistent/tts.setting.ini"
#define UPDATE_AND_RETURN(o, n) if(o != n) { o = n; return true; }

namespace TTS {
	
TTSSpeaker::TTSSpeaker(TTSConfiguration &config,rdk::tts::ITTSProvider* provider) :
    m_defaultConfig(config),
	m_provider(provider),
    m_clientSpeaking(NULL),
    m_currentSpeech(NULL),
    m_isSpeaking(false),
    m_isPaused(false),
    m_audioType(rdk::tts::AudioType::MP3),
    m_pipeline(NULL),
    m_appsrc(NULL),
    m_audioSink(NULL),
    m_audioVolume(NULL),
    m_main_loop(NULL),
    m_main_context(NULL),
    m_main_loop_thread(NULL),
    m_pipelineError(false),
    m_networkError(false),
    m_providerError(false),
    m_runThread(true),
    m_busThread(true),
    m_flushed(false),
    m_isEOS(false),
    m_ensurePipeline(false),
    m_busWatch(0),
    m_duration(0),
    m_pipelineConstructionFailures(0),
    m_maxPipelineConstructionFailures(INT_FROM_ENV("MAX_PIPELINE_FAILURE_THRESHOLD", 1)) {

        setenv("GST_DEBUG", "2", 0);
        setenv("GST_REGISTRY_UPDATE", "no", 0);
        setenv("GST_REGISTRY_FORK", "no", 0);

        m_main_loop_thread = g_thread_new("BusWatch", (void* (*)(void*)) event_loop, this);
        m_gstThread = new std::thread(GStreamerThreadFunc, this);
        systemAudioInitialize();

}

TTSSpeaker::~TTSSpeaker() {
    if(m_isSpeaking)
        m_flushed = true;
    m_runThread = false;
    m_busThread = false;
		
    m_condition.notify_one();
	
	if (m_feedThread.joinable())
    {
        m_feedThread.join();
    }

    if(m_gstThread) {
        m_gstThread->join();
		delete m_gstThread;
        m_gstThread = NULL;
    }

    if (m_main_loop &&
    g_main_loop_is_running(m_main_loop))
    {
       g_main_loop_quit(m_main_loop);
    }

    if (m_main_loop_thread) {
        g_thread_join(m_main_loop_thread);
        g_thread_unref(m_main_loop_thread);
        m_main_loop_thread = nullptr;
    }
	 destroyPipeline();
	 m_audioSource.reset();
	 systemAudioDeinitialize();
}

void TTSSpeaker::ensurePipeline(bool flag) {
    std::unique_lock<std::mutex> mlock(m_queueMutex);
    TTSLOG_WARNING("%s", __FUNCTION__);
    m_ensurePipeline = flag;
    m_condition.notify_one();
}

int TTSSpeaker::speak(TTSSpeakerClient *client, uint32_t id, std::string callsign, std::string text, bool secure,int8_t primVolDuck) {
    TTSLOG_TRACE("id=%d, text=\"%s\"", id, text.c_str());

    // If force speak is set, clear old queued data & stop speaking
    if(client->configuration()->isPreemptive())
        reset();

    SpeechData data(client, id, callsign, text, secure, primVolDuck);
    queueData(data);

    return 0;
}

int TTSSpeaker::speakWithUtterance(TTSSpeakerClient *client, uint32_t id, std::string callsign, std::string text, WPEFramework::Exchange::ITextToSpeech::SpeechUtterance utterance, int8_t primVolDuck) {
    TTSLOG_TRACE("id=%d, text=\"%s\"", id, text.c_str());
    SpeechData data(client, id, callsign, text, primVolDuck, utterance);
	// If force speak is set, clear old queued data & stop speaking
    if(client->configuration()->isPreemptive())
        reset();
    
    queueData(data);
    return 0;
}

SpeechState TTSSpeaker::getSpeechState(uint32_t id) {
    // See if the speech is in progress i.e Speaking / Paused
    {
        std::lock_guard<std::mutex> lock(m_stateMutex);
        if(m_currentSpeech && id == m_currentSpeech->id) {
            if(m_isPaused)
                return SPEECH_PAUSED;
            else
                return SPEECH_IN_PROGRESS;
        }
    }

    // Or in queue
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        for(auto it = m_queue.begin(); it != m_queue.end(); ++it) {
            if(it->id == id)
                return SPEECH_PENDING;
        }
    }

    return SPEECH_NOT_FOUND;
}


void TTSSpeaker::feedAudio()
{
    constexpr size_t BUFFER_SIZE = 8192;

    std::vector<uint8_t> buffer(
        BUFFER_SIZE);

    while (true)
    {
        int bytes =
            m_audioSource->read(
                buffer.data(),
                buffer.size());

        if (bytes <= 0)
        {
            gst_app_src_end_of_stream(
                GST_APP_SRC(
                    m_appsrc));

            break;
        }

        GstBuffer* gstBuffer =
            gst_buffer_new_allocate(
                nullptr,
                bytes,
                nullptr);

        gst_buffer_fill(
            gstBuffer,
            0,
            buffer.data(),
            bytes);

        GstFlowReturn flow =
            GST_FLOW_OK;

        g_signal_emit_by_name(
            m_appsrc,
            "push-buffer",
            gstBuffer,
            &flow);

        gst_buffer_unref(
            gstBuffer);

        if (flow != GST_FLOW_OK)
        {
            break;
        }
    }
}


bool TTSSpeaker::reset()
{
    TTSLOG_VERBOSE("Resetting Speaker");
    cancelSpeech();
    flushQueue();
    return true;
}

bool TTSSpeaker::isSpeaking(uint32_t id) {
    std::lock_guard<std::mutex> lock(m_stateMutex);

    if(m_currentSpeech) {
        if(id == m_currentSpeech->id)
            return m_isSpeaking;
    }

    return false;
}

bool TTSSpeaker::cancelSpeech(uint32_t id)
{
    TTSLOG_VERBOSE("Cancelling current speech");
    bool status = false;

    if (m_isSpeaking &&
        m_currentSpeech &&
        ((m_currentSpeech->id == id) ||
         (id == 0)))
    {

        if (m_provider)
        {
            m_provider->cancelAll();
        }

        m_isPaused = false;
        m_flushed = true;

        status = true;

        m_condition.notify_one();
    }

    return status;
}

bool TTSSpeaker::pause(uint32_t id) {
    if(!m_isSpeaking || !m_currentSpeech || (id != m_currentSpeech->id))
        return false;

    if(m_pipeline) {
        if(!m_isPaused) {
            m_isPaused = true;
            gst_element_set_state(m_pipeline, GST_STATE_PAUSED);
            TTSLOG_INFO("Set state to PAUSED");
            return true;
        }
    }
    return false;
}

bool TTSSpeaker::resume(uint32_t id) {
    if(!m_isSpeaking || !m_currentSpeech || (id != m_currentSpeech->id))
        return false;

    if(m_pipeline) {
        if(m_isPaused) {
            gst_element_set_state(m_pipeline, GST_STATE_PLAYING);
            TTSLOG_INFO("Set state to PLAYING");
            return true;
        }
    }
    return false;
}

void TTSSpeaker::setSpeakingState(bool state, TTSSpeakerClient *client) {
    std::lock_guard<std::mutex> lock(m_stateMutex);

    m_isSpeaking = state;
    m_clientSpeaking = client;
    
    // If thread just completes speaking (called only from GStreamerThreadFunc),
    // it will take the next text from queue, no need to keep
    // m_flushed (as nothing is being spoken, which needs bail out)
    if(state == false)
        m_flushed = false;
}

void TTSSpeaker::queueData(SpeechData data) {
    std::lock_guard<std::mutex> lock(m_queueMutex);
    m_queue.push_back(data);
    m_condition.notify_one();
}

void TTSSpeaker::flushQueue() {
    std::lock_guard<std::mutex> lock(m_queueMutex);
    m_queue.clear();
}

SpeechData TTSSpeaker::dequeueData() {
    std::lock_guard<std::mutex> lock(m_queueMutex);
    SpeechData d;
    d = m_queue.front();
    m_queue.pop_front();
    m_flushed = false;
    return d;
}

bool TTSSpeaker::waitForStatus(GstState expected_state, uint32_t timeout_ms) {
    // wait for the pipeline to get to pause so we know we have the audio device
    if(m_pipeline) {
        GstState state = GST_STATE_NULL;
        GstState pending;

        auto timeout = std::chrono::system_clock::now() + std::chrono::milliseconds(timeout_ms);

        do {
            std::unique_lock<std::mutex> mlock(m_queueMutex);
            m_condition.wait_until(mlock, timeout, [this, &state, &pending, expected_state] () {
                    // Speaker has flushed the data, no need wait for the completion
                    // must break and reset the pipeline
                    if(m_flushed) {
                        TTSLOG_VERBOSE("Bailing out because of forced text queue (m_flushed=true)");
                        return true;
                    }

                    gst_element_get_state(m_pipeline, &state, &pending, GST_CLOCK_TIME_NONE);
                    if(state == expected_state)
                        return true;

                    return false;
                });
        } while(!m_flushed && state != expected_state && timeout > std::chrono::system_clock::now());

        if(state == expected_state) {
            TTSLOG_VERBOSE("Got Status : expected_state = %d, new_state = %d", expected_state, state);
            return true;
        }

        TTSLOG_WARNING("Timed Out waiting for state %s, currentState %s",
                gst_element_state_get_name(expected_state), gst_element_state_get_name(state));
        return false;
    }

    return true;
}

void TTSSpeaker::waitForAudioToFinishTimeout(float timeout_s) {
    TTSLOG_TRACE("timeout_s=%f", timeout_s);

    auto timeout = std::chrono::system_clock::now() + std::chrono::seconds((unsigned long)timeout_s);
    auto startTime = std::chrono::system_clock::now();
    gint64 lastPosition = 0;

    auto playbackInterrupted = [this] () -> bool { return !m_pipeline || m_pipelineError || m_flushed; };
    auto playbackCompleted = [this] () -> bool { return m_isEOS; };

    while(timeout > std::chrono::system_clock::now()) {
        std::unique_lock<std::mutex> mlock(m_queueMutex);
        m_condition.wait_until(mlock, timeout, [this, playbackInterrupted, playbackCompleted] () {
            return playbackInterrupted() || playbackCompleted();
        });

        if(playbackInterrupted() || playbackCompleted()) {
            if(m_flushed)
                TTSLOG_VERBOSE("Bailing out because of forced text queue (m_flushed=true)");
            break;
        } else {
            if(m_isPaused) {
                timeout = std::chrono::system_clock::now() + std::chrono::seconds((unsigned long)timeout_s);
            } else {
                if(m_duration > 0 && m_duration != (gint64)GST_CLOCK_TIME_NONE &&
                    std::chrono::system_clock::now() < startTime + std::chrono::nanoseconds(m_duration)) {
                    timeout = std::chrono::system_clock::now() + std::chrono::seconds((unsigned long)timeout_s);
                    TTSLOG_VERBOSE("Not reached duration");
                } else {
                    // This is a workaround for broken BRCM PCM Sink duration query - To be deleted once that is fixed
                    m_duration = 0;
                    gint64 position = 0;
                    if (!(gst_element_query_position(m_pipeline, GST_FORMAT_TIME, &position)))
                    {
                        TTSLOG_ERROR("gst_element_query_position call failed");
                    }
                    if(position > 0 && position != (gint64)GST_CLOCK_TIME_NONE && position > lastPosition) {
                        TTSLOG_VERBOSE("Reached/Invalid duration, last position=%" GST_TIME_FORMAT ", current position=%" GST_TIME_FORMAT,
                                GST_TIME_ARGS(lastPosition), GST_TIME_ARGS(position));
                        timeout = std::chrono::system_clock::now() + std::chrono::seconds((unsigned long)timeout_s);
                        lastPosition = position;
                    }
                }
            }
        }
    }
    TTSLOG_INFO("m_isEOS=%d, m_pipeline=%p, m_pipelineError=%d, m_flushed=%d",
            m_isEOS, m_pipeline, m_pipelineError, m_flushed);

    // Irrespective of EOS / Timeout reset pipeline
    if(m_pipeline)
        gst_element_set_state(m_pipeline, GST_STATE_NULL);

    if(!m_isEOS)
        TTSLOG_ERROR("Stopped waiting for audio to finish without hitting EOS!");
    m_isEOS = false;
}

void TTSSpeaker::speakText(
    TTSConfiguration& config,
    SpeechData& data)
{
	m_providerError = false ;

    if (!m_provider)
    {
		m_providerError = true;
		TTSLOG_ERROR("Provider unavailable");
        return;
    }

    rdk::tts::SynthesisRequest req;
    
    req.text = data.text;
    req.language = (data.hasUtterance && !data.utterance.language.empty()) ? data.utterance.language : config.language();
    req.voice =  (data.hasUtterance && !data.utterance.voice.empty()) ? data.utterance.voice : config.voice();
    req.rate = (data.hasUtterance && data.utterance.rate != TTS::UNSPECIFIED_UTTERANCE_RATE) ? data.utterance.rate : config.rate();
    req.pitch =  (data.hasUtterance && data.utterance.pitch != TTS::UNSPECIFIED_UTTERANCE_PITCH) ? data.utterance.pitch : config.pitch();
    req.volume =  (data.hasUtterance && data.utterance.volume != TTS::UNSPECIFIED_UTTERANCE_VOLUME) ? data.utterance.volume : config.volume();

    TTSLOG_INFO(
    "TTS Request language=%s voice=%s rate=%lf volume=%lf pitch=%lf",
    req.language.c_str(),
    req.voice.c_str(),
    req.rate,
    req.volume,
    req.pitch);

    rdk::tts::SynthesisStatus status;

    m_audioSource =
        m_provider->synthesize(
            req,
            m_audioFormat,
            status);

    if (status != rdk::tts::SynthesisStatus::Ok)
    {
		m_providerError = true;
        TTSLOG_ERROR("Provider synthesis failed. status=%d",
            static_cast<int>(status));
        return;
    }
    if (!m_audioSource)
    {
		m_providerError = true;
        TTSLOG_ERROR(
            "Provider returned null audio source");

        return;
    }

    if(!m_pipeline || m_audioFormat.type != getPipelineAudioType())
    {
        TTSLOG_INFO("pipeline needs updation");
        destroyPipeline();
        createPipeline(m_audioFormat.type);
        if (!m_pipeline)
        {
            TTSLOG_ERROR("Pipeline creation failed");
            m_audioSource.reset();
            return;
        }
    }
    else
    {
        TTSLOG_INFO("re-use existing pipeline.");
    }

    m_currentSpeech = &data;

    if(data.hasUtterance && (data.utterance.volume != TTS::UNSPECIFIED_UTTERANCE_VOLUME)) {
        g_object_set(G_OBJECT(m_audioVolume), "volume", (double) (data.utterance.volume), NULL);
    }
    else{
        // PCM Sink seems to be accepting volume change before PLAYING state
        g_object_set(G_OBJECT(m_audioVolume), "volume", (double) (data.client->configuration()->volume()), NULL);
    }

    gst_element_set_state(
        m_pipeline,
        GST_STATE_PLAYING);

    m_feedThread =
        std::thread(
            &TTSSpeaker::feedAudio,
            this);

    waitForAudioToFinishTimeout(
        m_audioFormat.type ==
            rdk::tts::AudioType::PCM
            ? 60
            : 10);

    if (m_feedThread.joinable())
    {
        m_feedThread.join();
    }
    m_currentSpeech = NULL;
    m_audioSource.reset();
}

void TTSSpeaker::createPipeline(rdk::tts::AudioType type) {
   m_isEOS = false;
   //GstCaps *audiocaps = NULL;
   //GstElement *capsfilter = NULL;
   
   if(!m_ensurePipeline || m_pipeline) {
        TTSLOG_WARNING("Skipping Pipeline creation");
        return;
   }

   TTSLOG_WARNING("Creating Pipeline...");
   m_pipeline = gst_pipeline_new(NULL);
   if (!m_pipeline) {
        m_pipelineConstructionFailures++;
        TTSLOG_ERROR("Failed to create gstreamer pipeline");
        return;
   }

   m_appsrc =
            gst_element_factory_make(
                "appsrc",
                nullptr);
   if (!m_appsrc)
   {
        gst_object_unref(m_pipeline);
        m_pipeline = nullptr;
        return;
   }

   g_object_set(G_OBJECT(m_appsrc),"is-live",TRUE,"stream-type",
            GST_APP_STREAM_TYPE_STREAM,"format",GST_FORMAT_TIME,
            nullptr);
   
   bool result = TRUE;
   if(type == rdk::tts::AudioType::PCM)
   {
       GstCaps* caps =
                gst_caps_new_simple(
                    "audio/x-raw", "format",G_TYPE_STRING,
                    m_audioFormat.pcmConfig.format.c_str(),
                    "rate",G_TYPE_INT,
                    m_audioFormat.pcmConfig
                        .rateHz,
                    "channels",
                    G_TYPE_INT,
                    m_audioFormat.pcmConfig
                        .channels,
                    "layout",
                    G_TYPE_STRING,
                    "interleaved",
                    nullptr);

        g_object_set(
                G_OBJECT(m_appsrc),"caps",caps,nullptr);
        gst_caps_unref(caps);
        #ifndef UNIT_TESTING
              result =
                systemAudioGeneratePipeline(
                    m_pipeline,
                    m_appsrc,
                    nullptr,
                    &m_audioSink,
                    &m_audioVolume,
                    PCM,
                    APP,
                    DATA,
                    false);
        #else

        #endif
   }
   else
   {  //mp3
      #ifndef UNIT_TESTING
              result =
                systemAudioGeneratePipeline(
                    m_pipeline,
                    m_appsrc,
                    nullptr,
                    &m_audioSink,
                    &m_audioVolume,
                    MP3,
                    APP,
                    DATA,
                    false);
      #else

      #endif  
   }

   if(!result) {
        TTSLOG_ERROR("failed to link elements!");
        gst_object_unref(m_pipeline);
        m_pipeline = NULL;
        m_pipelineConstructionFailures++;
        return;
    }

    m_audioType = type;
    g_object_set(G_OBJECT(m_audioVolume), "volume", (double) (m_defaultConfig.volume() ), NULL);
    TTSLOG_WARNING ("gst_element_get_bus\n");
    GstBus *bus = gst_element_get_bus(m_pipeline);
    m_busWatch = gst_bus_add_watch(bus, GstBusCallback, (gpointer)(this));
    gst_object_unref(bus);

    m_pipelineConstructionFailures = 0;
    resetPipeline();
}

void TTSSpeaker::resetPipeline() {
    TTSLOG_WARNING("Resetting Pipeline...");

    // Detect pipe line error and destroy the pipeline if any
    if(m_pipelineError) {
        TTSLOG_WARNING("Pipeline error occured, attempting to recover by re-creating pipeline");

        // Try to recover from errors by destroying the pipeline
        destroyPipeline();
    }
    m_pipelineError = false;
    m_networkError = false;
    m_isPaused = false;
    m_isEOS = false;

    if(!m_pipeline) {
        // If pipe line is NULL, create one
        createPipeline(m_audioType);
    } else {
        // If pipeline is present, bring it to NULL state
        gst_element_set_state(m_pipeline, GST_STATE_NULL);
        while(!waitForStatus(GST_STATE_NULL, 60*1000));
    }
}

void TTSSpeaker::destroyPipeline() {
    TTSLOG_WARNING("Destroying Pipeline...");

    if(m_pipeline) {
        gst_element_set_state(m_pipeline, GST_STATE_NULL);
        waitForStatus(GST_STATE_NULL, 1*1000);
        g_source_remove(m_busWatch);
        gst_object_unref(m_pipeline);
    }

    m_busWatch = 0;
    m_pipeline = NULL;
    m_pipelineConstructionFailures = 0;
    m_condition.notify_one();
}


rdk::tts::AudioType TTSSpeaker::getPipelineAudioType() {
   return m_audioType;
}

bool TTSSpeaker::needsPipelineUpdate() {
   return (m_pipelineConstructionFailures < m_maxPipelineConstructionFailures ? true : !m_queue.empty()) &&
       ((m_ensurePipeline && !m_pipeline) || (m_pipeline && !m_ensurePipeline));
}

void TTSSpeaker::event_loop(void *data)
{
    TTSSpeaker *speaker= (TTSSpeaker*) data;
    speaker->m_main_context = g_main_context_new();
    speaker->m_main_loop = g_main_loop_new(NULL, false);
    g_main_loop_run(speaker->m_main_loop);
}

void TTSSpeaker::GStreamerThreadFunc(void *ctx) {
    TTSLOG_INFO("Starting GStreamerThread");
    TTSSpeaker *speaker = (TTSSpeaker*) ctx;

    if(!gst_is_initialized())
        gst_init(NULL,NULL);

    while(speaker && speaker->m_runThread) {
        if(speaker->needsPipelineUpdate()) {
            if(speaker->m_ensurePipeline) {
                speaker->createPipeline(speaker->getPipelineAudioType());

                // If pipeline creation fails, send playbackerror to the client and remove the req from queue
                if(!speaker->m_pipeline && !speaker->m_queue.empty()) {
                    SpeechData data = speaker->dequeueData();
                    TTSLOG_ERROR("Pipeline creation failed, sending error for speech=%d from client %p\n", data.id, data.client);
                    data.client->playbackerror(data.id,data.callsign);
                    speaker->m_pipelineConstructionFailures = 0;
                }
            } else {
                speaker->destroyPipeline();
            }
        }

        // Take an item from the queue
        TTSLOG_INFO("Waiting for text input");
        while(speaker->m_runThread && speaker->m_queue.empty() && !speaker->needsPipelineUpdate()) {
            std::unique_lock<std::mutex> mlock(speaker->m_queueMutex);
            speaker->m_condition.wait(mlock, [speaker] () {
                    return (!speaker->m_queue.empty() || !speaker->m_runThread || speaker->needsPipelineUpdate());
                });
        }

        // Stop thread on Speaker's cue
        if(!speaker->m_runThread) {
            if(speaker->m_pipeline) {
                gst_element_set_state(speaker->m_pipeline, GST_STATE_NULL);
                speaker->waitForStatus(GST_STATE_NULL, 1*1000);
            }
            TTSLOG_INFO("Stopping GStreamerThread");
            return;
        }

        if(speaker->needsPipelineUpdate()) {
            continue;
        }

        TTSLOG_INFO("Got text input, list size=%d", speaker->m_queue.size());
        SpeechData data = speaker->dequeueData();

        speaker->setSpeakingState(true, data.client);
        // Inform the client before speaking
        if(!speaker->m_flushed)
            data.client->willSpeak(data.id, data.callsign, data.text);

        // Push it to gstreamer for speaking
        if(!speaker->m_flushed) {
            speaker->speakText(*data.client->configuration(), data);
        }

	// when not speaking, set primary mixgain back to default.
	if(speaker->m_flushed || speaker->m_networkError || !speaker->m_pipeline || speaker->m_pipelineError) {
           systemAudioChangePrimaryVol(MIXGAIN_PRIM,100);
        }
        // Inform the client after speaking
        if(speaker->m_flushed)
            data.client->interrupted(data.id, data.callsign);
        else if(speaker->m_networkError)
            data.client->networkerror(data.id, data.callsign);
		else if (speaker->m_providerError)
            data.client->playbackerror(data.id, data.callsign);
        else if(!speaker->m_pipeline || speaker->m_pipelineError)
            data.client->playbackerror(data.id, data.callsign);
        else {
            systemAudioChangePrimaryVol(MIXGAIN_PRIM, 100);
            data.client->spoke(data.id, data.callsign, data.text);
	}
        speaker->setSpeakingState(false);

        // stop the pipeline until the next tts string...
        speaker->resetPipeline();
    }

    speaker->destroyPipeline();
}

int TTSSpeaker::GstBusCallback(GstBus *, GstMessage *message, gpointer data) {
    TTSSpeaker *speaker = (TTSSpeaker*)data;
    return speaker->handleMessage(message);
}

bool TTSSpeaker::handleMessage(GstMessage *message) {
    GError* error = NULL;
    gchar* debug = NULL;

    if(!m_pipeline) {
        TTSLOG_WARNING("NULL Pipeline");
        return false;
    }

    switch (GST_MESSAGE_TYPE(message)){
        case GST_MESSAGE_ERROR: {
                gst_message_parse_error(message, &error, &debug);
                TTSLOG_ERROR("error! code: %d, %s, Debug: %s", error->code, error->message, debug);
                GST_DEBUG_BIN_TO_DOT_FILE_WITH_TS(GST_BIN(m_pipeline), GST_DEBUG_GRAPH_SHOW_ALL, "error-pipeline");
                m_pipelineError = true;
                m_condition.notify_one();
            }
            break;

        case GST_MESSAGE_WARNING: {
                gst_message_parse_warning(message, &error, &debug);
                TTSLOG_WARNING("warning! code: %d, %s, Debug: %s", error->code, error->message, debug);
            }
            break;

        case GST_MESSAGE_EOS: {
                TTSLOG_INFO("Audio EOS message received");
                m_isEOS = true;
                m_condition.notify_one();
            }
            break;


        case GST_MESSAGE_DURATION_CHANGED: {
                gst_element_query_duration(m_pipeline, GST_FORMAT_TIME, &m_duration);
                TTSLOG_INFO("Duration %" GST_TIME_FORMAT, GST_TIME_ARGS(m_duration));
            }
            break;

        case GST_MESSAGE_STATE_CHANGED: {
                gchar* filename;
                GstState oldstate, newstate, pending;
                gst_message_parse_state_changed (message, &oldstate, &newstate, &pending);

                // Ignore messages not coming directly from the pipeline.
                if (GST_ELEMENT(GST_MESSAGE_SRC(message)) != m_pipeline)
                    break;

                filename = g_strdup_printf("%s-%s", gst_element_state_get_name(oldstate), gst_element_state_get_name(newstate));
                GST_DEBUG_BIN_TO_DOT_FILE_WITH_TS(GST_BIN(m_pipeline), GST_DEBUG_GRAPH_SHOW_ALL, filename);
                g_free(filename);

                // get the name and state
                TTSLOG_VERBOSE("%s old_state %s, new_state %s, pending %s",
                        GST_MESSAGE_SRC_NAME(message) ? GST_MESSAGE_SRC_NAME(message) : "",
                        gst_element_state_get_name (oldstate), gst_element_state_get_name (newstate), gst_element_state_get_name (pending));

                if (oldstate == GST_STATE_NULL && newstate == GST_STATE_READY) {
                } else if (oldstate == GST_STATE_READY && newstate == GST_STATE_PAUSED) {
                    GST_DEBUG_BIN_TO_DOT_FILE_WITH_TS(GST_BIN(m_pipeline), GST_DEBUG_GRAPH_SHOW_ALL, "paused-pipeline");
                } else if (oldstate == GST_STATE_PAUSED && newstate == GST_STATE_PAUSED) {
                } else if (oldstate == GST_STATE_PAUSED && newstate == GST_STATE_PLAYING) {
                    GST_DEBUG_BIN_TO_DOT_FILE_WITH_TS(GST_BIN(m_pipeline), GST_DEBUG_GRAPH_SHOW_ALL, "playing-pipeline");
                    std::lock_guard<std::mutex> lock(m_stateMutex);
                    if(m_clientSpeaking) {
                        if(m_isPaused) {
                            m_isPaused = false;
                            systemAudioChangePrimaryVol(MIXGAIN_PRIM, m_currentSpeech->primVolDuck);
                            m_clientSpeaking->resumed(m_currentSpeech->id, m_currentSpeech->callsign);
                            m_condition.notify_one();
                        } else {
                            m_clientSpeaking->started(m_currentSpeech->id, m_currentSpeech->callsign, m_currentSpeech->text);
                        }
                    }
                } else if (oldstate == GST_STATE_PLAYING && newstate == GST_STATE_PAUSED) {
                    std::lock_guard<std::mutex> lock(m_stateMutex);
                    if(m_clientSpeaking && m_isPaused) {
                        systemAudioChangePrimaryVol(MIXGAIN_PRIM, 100);
                        m_clientSpeaking->paused(m_currentSpeech->id, m_currentSpeech->callsign);
                        m_condition.notify_one();
                    }
                } else if (oldstate == GST_STATE_PAUSED && newstate == GST_STATE_READY) {
                } else if (oldstate == GST_STATE_READY && newstate == GST_STATE_NULL) {
                }
            }
            break;

        default:
            break;
    }

    if(error)
        g_error_free(error);

    if(debug)
        g_free(debug);

    return true;
}

}// namespace TTS
