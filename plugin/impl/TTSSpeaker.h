#ifndef _TTS_SPEAKER_H_
#define _TTS_SPEAKER_H_

#include <gst/gst.h>
#include <gst/audio/audio.h>
#include <gst/app/gstappsrc.h>
#include <gst/app/gstappsink.h>

#include <ITTSProvider.h>
#include <map>
#include <list>
#include <mutex>
#include <thread>
#include <vector>
#include <condition_variable>

#include "TTSCommon.h"
#include "TTSConfiguration.h"
#include <interfaces/ITextToSpeech.h>
// --- //

namespace TTS {

#define DEFAULT_RATE  50
#define DEFAULT_WPM 200
#define MAX_VOLUME 100

// --- //
  
class TTSSpeakerClient {
public:
    virtual TTSConfiguration* configuration() = 0;
    virtual void willSpeak(uint32_t speech_id, std::string callsign, std::string text) = 0;
    virtual void started(uint32_t speech_id, std::string callsign, std::string text) = 0;
    virtual void spoke(uint32_t speech_id, std::string callsign, std::string text) = 0;
    virtual void paused(uint32_t speech_id, std::string callsign) = 0;
    virtual void resumed(uint32_t speech_id, std::string callsign) = 0;
    virtual void cancelled(std::vector<uint32_t> &speeches, std::string callsign) = 0;
    virtual void interrupted(uint32_t speech_id, std::string callsign) = 0;
    virtual void networkerror(uint32_t speech_id, std::string callsign) = 0;
    virtual void playbackerror(uint32_t speech_id, std::string callsign) = 0;
};

struct SpeechData {
    public:
        SpeechData() 
        : client(NULL),
          secure(false), 
          id(0), 
          callsign(), 
          text(), 
          primVolDuck(25), 
          hasUtterance(false), 
          utterance() 
          {}

        SpeechData(TTSSpeakerClient *c, 
              uint32_t i, 
              std::string callsign,
              std::string t, 
              bool s=false,
              int8_t vol=25) 
        : client(c), 
          secure(s), 
          id(i), 
          callsign(callsign), 
          text(t), 
          primVolDuck(vol), 
          hasUtterance(false),
          utterance() 
          {}

        SpeechData(TTSSpeakerClient *c,
               uint32_t i,
               std::string callsign,
               std::string t,
               int8_t vol,
               const WPEFramework::Exchange::ITextToSpeech::SpeechUtterance& u)
        : client(c),
          secure(false),
          id(i),
          callsign(std::move(callsign)),
          text(std::move(t)),
          primVolDuck(vol),
          hasUtterance(true),
          utterance(u) {}

        SpeechData(const SpeechData& n)
        : client(n.client),
          secure(n.secure),
          id(n.id),
          callsign(n.callsign),
          text(n.text),
          primVolDuck(n.primVolDuck),
          hasUtterance(n.hasUtterance),
          utterance(n.utterance) {}

        ~SpeechData() {}

        TTSSpeakerClient *client;
        bool secure;
        uint32_t id;
        std::string callsign;
        std::string text;
        int8_t primVolDuck;
        bool hasUtterance;
        WPEFramework::Exchange::ITextToSpeech::SpeechUtterance utterance;
};

class TTSSpeaker {
public:
    TTSSpeaker(TTSConfiguration &config,rdk::tts::ITTSProvider* provider);
    ~TTSSpeaker();

    void ensurePipeline(bool flag=true);

    // Speak Functions
    int speak(TTSSpeakerClient* client, uint32_t id, std::string callsign, std::string text, bool secure,int8_t primVolDuck); // Formalize data to speak API
    int speakWithUtterance(TTSSpeakerClient *client, uint32_t id, std::string callsign, std::string text, \
      WPEFramework::Exchange::ITextToSpeech::SpeechUtterance utterance, int8_t primVolDuck);
    bool isSpeaking(uint32_t id);
    SpeechState getSpeechState(uint32_t id);
    bool cancelSpeech(uint32_t id=0);
    bool reset();

    bool pause(uint32_t id = 0);
    bool resume(uint32_t id = 0);

private:

    // Private Data
    TTSConfiguration &m_defaultConfig;
	  rdk::tts::ITTSProvider* m_provider;
    TTSSpeakerClient *m_clientSpeaking;
    SpeechData *m_currentSpeech;
    bool m_isSpeaking;
    bool m_isPaused;

    std::mutex m_stateMutex;
    std::condition_variable m_condition;

    std::list<SpeechData> m_queue;
    std::mutex m_queueMutex;
    void queueData(SpeechData);
    void flushQueue();
    SpeechData dequeueData();
    rdk::tts::AudioType m_audioType;

    // Private functions
    inline void setSpeakingState(bool state, TTSSpeakerClient *client=NULL);

    // GStreamer Releated members
    GstElement  *m_pipeline;
    GstElement  *m_appsrc;
    GstElement  *m_audioSink;
    GstElement  *m_audioVolume;
    GMainLoop   *m_main_loop;
    GMainContext *m_main_context;
    GThread     *m_main_loop_thread;
    bool        m_pipelineError;
    bool        m_networkError;
	  bool        m_providerError;
    bool        m_runThread;
    bool        m_busThread;
    bool        m_flushed;
    bool        m_isEOS;
    bool        m_ensurePipeline;
    std::thread *m_gstThread;
    guint       m_busWatch;
    gint64      m_duration;
    uint8_t     m_pipelineConstructionFailures;
    const uint8_t     m_maxPipelineConstructionFailures;

    static void GStreamerThreadFunc(void *ctx);
    void createPipeline(rdk::tts::AudioType type);
    void resetPipeline();
    rdk::tts::AudioType getPipelineAudioType();
    void destroyPipeline();

    // GStreamer Helper functions
    bool needsPipelineUpdate();
    void feedAudio();
    void speakText(TTSConfiguration &config, SpeechData &data);
    bool waitForStatus(GstState expected_state, uint32_t timeout_ms);
    void waitForAudioToFinishTimeout(float timeout_s);
    bool handleMessage(GstMessage*);
    static int GstBusCallback(GstBus *bus, GstMessage *message, gpointer data);
    static void event_loop(void *data);
	
	std::thread m_feedThread;
	std::unique_ptr<rdk::tts::IAudioSource> m_audioSource;
	rdk::tts::AudioFormat m_audioFormat;
	
};

} // namespace TTS

#endif