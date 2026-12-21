#include "TTSManager.h"

namespace TTS {

TTSManager* TTSManager::create(TTSEventCallback *eventCallback)
{
    TTSLOG_TRACE("TTSManager::create");
    return new TTSManager(eventCallback);
}

TTSManager::TTSManager(TTSEventCallback *callback) :
    m_callback(callback),
    m_providerLibrary(nullptr),
	m_provider(nullptr),
    m_destroyProvider(nullptr),
	m_providerReady(false),
    m_speaker(nullptr)
    {

    TTSLOG_TRACE("TTSManager::TTSManager");
	loadProvider();
    // Setup Speaker passing the read configuration
	if(m_provider)
	{
        m_speaker = new TTSSpeaker(m_defaultConfiguration,m_provider);
	}
    m_needsConfigStoreUpdate = false;
}

TTSManager::~TTSManager() {
    TTSLOG_TRACE("TTSManager::~TTSManager");
    TTSEventCallback dummyCallback;
    m_callback = &dummyCallback;

    // Clear Speaker Instance
    if(m_speaker) {
        delete m_speaker;
        m_speaker = NULL;
    }
	if (m_provider && m_destroyProvider)
    {
        m_destroyProvider(m_provider);
        m_provider = nullptr;
    }

    if (m_providerLibrary)
    {
        dlclose(m_providerLibrary);
        m_providerLibrary = nullptr;
    }

    m_providerReady = false;
}
bool TTSManager::loadProvider()
{
    m_providerLibrary =
        dlopen(
            "/opt/vihaan/libtts_provider_entos.so",
            RTLD_NOW);

    if (!m_providerLibrary)
    {
        TTSLOG_ERROR(
            "Failed to load provider library");

        return false;
    }

    auto createProvider =
        reinterpret_cast<CreateProviderFn>(
            dlsym(
                m_providerLibrary,
                "CreateProvider"));

    m_destroyProvider =
        reinterpret_cast<DestroyProviderFn>(
            dlsym(
                m_providerLibrary,
                "DestroyProvider"));

    if (!createProvider || !m_destroyProvider)
    {
        TTSLOG_ERROR(
            "CreateProvider symbol not found");

        dlclose(m_providerLibrary);
        m_providerLibrary = nullptr;

        return false;
    }

    m_provider = createProvider();

    if (!m_provider)
    {
        TTSLOG_ERROR(
            "Provider creation failed");

        return false;
    }

    return true;
}

TTS_Error TTSManager::enableTTS(bool enable) {
    static bool force = true; 
    if(force || m_defaultConfiguration.setEnabled(enable)) {
        if(!m_defaultConfiguration.enabled())
            shut(0);
        TTSLOG_INFO("TTS is %s", m_defaultConfiguration.enabled()? "Enabled" : "Disabled");
        m_defaultConfiguration.updateConfigStore();
        m_callback->onTTSStateChanged(m_defaultConfiguration.enabled());
        m_speaker->ensurePipeline(m_defaultConfiguration.enabled());
        force = false;
    }
    return TTS_OK;
}

bool TTSManager::cacheSupportedVoices(std::set<std::string>& supportedLanguages)
{
 if (!m_provider)
    {
        TTSLOG_ERROR("TTS Provider is not initialized");
        return false;
    }

    rdk::tts::ProviderStatus status;
    const auto voices = m_provider->listVoices(status);

    if (status != rdk::tts::ProviderStatus::Ok ||
        voices.empty())
    {
        return false;
    }

    std::map<std::string,
        std::vector<rdk::tts::Voice>> newCache;

    std::set<std::string> newLanguages;

    for (const auto& voice : voices)
    {
        if (voice.language.empty() || voice.voice.empty())
            continue;

        newCache[voice.language].push_back(voice);
        newLanguages.insert(voice.language);
    }

    if (newCache.empty())
        return false;

    m_supportedVoices = std::move(newCache);
    supportedLanguages = std::move(newLanguages);

    return true;
}

bool TTSManager::validateLanguageAndVoice(
    const std::string& language,
    std::string& voice) const
{
    const auto it =
        m_supportedVoices.find(language);

    if (it == m_supportedVoices.end())
    {
        TTSLOG_ERROR(
            "Unsupported language: %s",
            language.c_str());

        return false;
    }

    const auto& supportedVoices = it->second;

    if (!voice.empty())
    {
        for (const auto& entry : supportedVoices)
        {
            if (entry.voice == voice)
            {
                return true;
            }
        }

        TTSLOG_WARNING(
            "Unsupported voice '%s' for language '%s'. "
            "Using default voice.",
            voice.c_str(),
            language.c_str());
    }

    for (const auto& entry : supportedVoices)
    {
        if (entry.isDefault && !entry.voice.empty())
        {
            voice = entry.voice;

            TTSLOG_INFO(
                "Selected default voice '%s' for language '%s'",
                voice.c_str(),
                language.c_str());

            return true;
        }
    }

    TTSLOG_ERROR(
        "No default voice configured for language '%s'",
        language.c_str());

    return false;
}


bool TTSManager::isTTSEnabled() {
    return m_defaultConfiguration.enabled();
}

TTS_Error TTSManager::getVoices(
    std::string language,
    std::vector<WPEFramework::Exchange::ITextToSpeech::VoiceInfo>& voices)
{
    voices.clear();

    if (m_supportedVoices.empty())
    {
        TTSLOG_ERROR(
            "Supported voice cache is empty");

        return TTS_FAIL;
    }

    for (const auto& entry : m_supportedVoices)
    {
        if (!language.empty() &&
            entry.first != language)
        {
            continue;
        }

        for (const auto& providerVoice : entry.second)
        {
            WPEFramework::Exchange::ITextToSpeech::VoiceInfo voiceInfo;

            voiceInfo.name = providerVoice.voice;
            voiceInfo.language = providerVoice.language;
            voiceInfo.isDefault = providerVoice.isDefault;

            voices.push_back(voiceInfo);
        }
    }

    if (!language.empty() && voices.empty())
    {
        TTSLOG_ERROR(
            "No voices found for language: %s",
            language.c_str());

        return TTS_FAIL;
    }

    return TTS_OK;
}

TTS_Error TTSManager::setDeviceConfiguration(WPEFramework::Exchange::ITextToSpeech::DeviceConfiguration &configuration) {
    std::string v = m_defaultConfiguration.voice();
    
    bool endpointUpdated = false;
    endpointUpdated |= m_defaultConfiguration.setEndPoint(configuration.ttsEndPoint);
    endpointUpdated |= m_defaultConfiguration.setSecureEndPoint(configuration.ttsEndPointSecured);

    bool languageUpdated = false;
    /* Set default voice for the language only when voice is empty*/
    if(!configuration.language.empty() && configuration.voice.empty()) {
        std::vector<WPEFramework::Exchange::ITextToSpeech::VoiceInfo> voices;
        if (getVoices(configuration.language, voices) != TTS_OK)
        {
           TTSLOG_WARNING(
            "No voices are defined for language '%s'",
            configuration.language.c_str());
           return TTS_FAIL;
        }
	    auto defaultVoice =
        std::find_if(
            voices.begin(),
            voices.end(),
            [](const auto& v)
            {
                return v.isDefault;
            });

        if (defaultVoice == voices.end())
        {
            TTSLOG_WARNING(
                "No default voice found for language '%s'",
                configuration.language.c_str());

            return TTS_FAIL;
        }

        m_needsConfigStoreUpdate |=
            m_defaultConfiguration.setVoice(
                defaultVoice->name);

        languageUpdated =
            m_defaultConfiguration.setLanguage(
                configuration.language);

        m_needsConfigStoreUpdate |=
            languageUpdated;    
    }
    else {
        m_needsConfigStoreUpdate |= m_defaultConfiguration.setVoice(configuration.voice);
        languageUpdated = m_defaultConfiguration.setLanguage(configuration.language);
        m_needsConfigStoreUpdate |= languageUpdated;
    }

    m_needsConfigStoreUpdate |= m_defaultConfiguration.setVolume(configuration.volume);
    m_needsConfigStoreUpdate |= m_defaultConfiguration.setRate(configuration.rate);
    m_needsConfigStoreUpdate |= m_defaultConfiguration.setPitch(configuration.pitch);

    TTSLOG_INFO("Default config updated, endPoint=%s, secureEndPoint=%s, lang=%s, voice=%s, vol=%lf, rate=%lf, pitch=%lf",
            m_defaultConfiguration.endPoint().c_str(),
            m_defaultConfiguration.secureEndPoint().c_str(),
            m_defaultConfiguration.language().c_str(),
            m_defaultConfiguration.voice().c_str(),
            m_defaultConfiguration.volume(),
            m_defaultConfiguration.rate(),
            m_defaultConfiguration.pitch());

    if(v !=  m_defaultConfiguration.voice())
         m_callback->onVoicesChanged();
	
    //if any of the configuration attribute changes..config store gets updated
    if(m_needsConfigStoreUpdate)
    {
        m_defaultConfiguration.updateConfigStore();
        m_callback->onConfigChanged(configuration);
        m_needsConfigStoreUpdate = false;
    }
    return TTS_OK;
}

TTS_Error TTSManager::setProviderConfiguration(
    const std::string& config)
{
    if (!m_provider)
    {
        TTSLOG_ERROR(
            "Provider not initialized");

        return TTS_FAIL;
    }

    auto status =
        m_provider->configure(config);

    if (status != rdk::tts::ProviderStatus::Ok)
    {
        TTSLOG_ERROR(
            "Provider configuration failed");
        m_providerReady = false;
        return TTS_FAIL;
    }

    status = m_provider->open();

    if (status != rdk::tts::ProviderStatus::Ok)
    {
        TTSLOG_ERROR(
            "Provider open failed");
        m_providerReady = false;
        return TTS_FAIL;
    }
    m_providerReady = true;
    TTSLOG_INFO("Provider Library is configured and ready");
    return TTS_OK;
}

bool TTSManager::isProviderReady() const
{
    return m_provider &&
           m_providerReady;
}

TTS_Error TTSManager::setPrimaryVolDuck(const uint8_t prim)
{
    m_needsConfigStoreUpdate |= m_defaultConfiguration.setPrimVolDuck(prim);
    return TTS_OK;
}

TTS_Error TTSManager::setACL(const std::string method,const std::string apps)
{
   setAccessList(method,apps);
   //abort existing speech if any
   if(m_speaker)
        m_speaker->cancelSpeech(0);
   return TTS_OK;
}

bool TTSManager::setAccessList(const string &key,const string &value)
{
    std::map<std::string,std::string>::iterator itr = m_accessControlList.find(key);
    if (itr !=  m_accessControlList.end())
    {
        TTSLOG_INFO("method %s found in accesslist...replacing value with %s\n",key.c_str(),value.c_str());
        itr->second= value;
        return 1;
    }
    else
    {
        TTSLOG_INFO("method %s not found..inserting to accesslist with value %s\n",key.c_str(),value.c_str());
        m_accessControlList.insert(std::make_pair(key,value));
        return 0;
    }
}

bool TTSManager::checkAccess(const string &method,string &callsign)
{
    if(!m_accessControlList.empty())
    {
        std::map<std::string,std::string>::iterator itr = m_accessControlList.find(method);
        if (itr !=  m_accessControlList.end())
        {
            string app_quote =  '\"' + callsign + '\"';//wrap it with double quote
            TTSLOG_INFO("method %s found in accesslist and can be accessed by %s\n",method.c_str(),(itr->second).c_str());
            if((itr->second).find(app_quote) != std::string::npos)
            {
                TTSLOG_INFO("%s app has access to method  %s\n",callsign.c_str(),method.c_str());
                return true;
            }

            TTSLOG_WARNING("%s app does not have access to method  %s\n",callsign.c_str(),method.c_str());
            return false;
        }
        else
        {
            TTSLOG_WARNING("method :%s not found in accesslist\n",method.c_str());
            return false;
        }
    }
    else
    {
        return true;
    }
}

TTS_Error TTSManager::getDeviceConfiguration(WPEFramework::Exchange::ITextToSpeech::DeviceConfiguration &configuration) {
    TTSLOG_TRACE("Getting Default Device Configuration");

    configuration.ttsEndPoint = m_defaultConfiguration.endPoint();
    configuration.ttsEndPointSecured = m_defaultConfiguration.secureEndPoint();
    configuration.language = m_defaultConfiguration.language();
    configuration.voice = m_defaultConfiguration.voice();
    configuration.volume = m_defaultConfiguration.volume();
    configuration.rate = m_defaultConfiguration.rate();
    configuration.pitch = m_defaultConfiguration.pitch();

    return TTS_OK;
}

TTS_Error TTSManager::speak(int speechId, std::string callsign, std::string text) {
    TTSLOG_TRACE("Speak");

    if (!isProviderReady())
    {
        TTSLOG_ERROR("Provider is not configured");
        return TTS_INVALID_CONFIGURATION;
    }
    
    if(text.empty() || text.find_first_not_of(' ') == std::string::npos) {
        TTSLOG_ERROR("Invalid Text Provided from app");
        return TTS_FAIL;
    }
    
    if(m_speaker) {
        if(checkAccess("speak", callsign))
        {
            m_speaker->speak(this, speechId , callsign, text, true, m_defaultConfiguration.primVolDuck());
        }
        else
        {
            TTSLOG_WARNING("No Speak access for callsign %s\n",callsign.c_str());
            return TTS_NO_ACCESS;
        }
    }

    return TTS_OK;
}

TTS_Error TTSManager::speakWithUtterance(int speechId, std::string callsign, const WPEFramework::Exchange::ITextToSpeech::SpeechUtterance &utterance, std::string text) {
    TTSLOG_TRACE("SpeakWithUtterance");

    if (!isProviderReady())
    {
        TTSLOG_ERROR("Provider is not configured");
        return TTS_INVALID_CONFIGURATION;
    }
        
    if(text.empty() || text.find_first_not_of(' ') == std::string::npos) {
        TTSLOG_ERROR("Invalid Text Provided from app");
        return TTS_FAIL;
    }
    
    if(m_speaker) {
        if(callsign.empty() || checkAccess("speak", callsign))
        {
            m_speaker->speakWithUtterance(this, speechId , callsign, text, utterance, m_defaultConfiguration.primVolDuck());
        }
        else
        {
            TTSLOG_WARNING("No Speak access for callsign %s\n",callsign.c_str());
            return TTS_NO_ACCESS;
        }
    }

    return TTS_OK;
}

TTS_Error TTSManager::pause(uint32_t id) {
    TTSLOG_TRACE("Pause");

    if(m_speaker && m_speaker->pause(id))
        return TTS_OK;

    return TTS_FAIL;
}

TTS_Error TTSManager::resume(uint32_t id) {
    TTSLOG_TRACE("Resume");

    if(m_speaker && m_speaker->resume(id))
        return TTS_OK;

    return TTS_FAIL;
}

TTS_Error TTSManager::shut(uint32_t id) {
    TTSLOG_TRACE("Shut");

    if(m_speaker)
        m_speaker->cancelSpeech(id);

    return TTS_OK;
}

TTS_Error TTSManager::isSpeaking(uint32_t id, bool &speaking) {
    speaking = (m_speaker && m_speaker->isSpeaking(id));
    return TTS_OK;
}

TTS_Error TTSManager::getSpeechState(uint32_t id, SpeechState &state) {
    TTSLOG_TRACE("getSpeechState");

    if(m_speaker)
        state =  m_speaker->getSpeechState(id);

    return TTS_OK;
}

void TTSManager::willSpeak(uint32_t speech_id, std::string callsign, std::string text) {
    TTSLOG_TRACE(" [%d, %s]", speech_id, text.c_str());

    SpeechData d;
    d.id = speech_id;
    d.callsign = callsign;
    d.text = text;
    m_callback->onWillSpeak(d);
}

void TTSManager::started(uint32_t speech_id, std::string callsign, std::string text) {
    TTSLOG_TRACE(" [%d, %s]", speech_id, text.c_str());

    SpeechData d;
    d.id = speech_id;
    d.callsign = callsign;
    d.text = text;
    m_callback->onSpeechStart(d);
}

void TTSManager::spoke(uint32_t speech_id, std::string callsign, std::string text) {
    TTSLOG_TRACE(" [%d, %s]", speech_id, text.c_str());

    SpeechData d;
    d.id = speech_id;
    d.callsign = callsign;
    d.text = text;
    m_callback->onSpeechComplete(d);
}

void TTSManager::paused(uint32_t speech_id, std::string callsign) {
    TTSLOG_TRACE(" [id=%d]", speech_id);

    m_callback->onSpeechPause(speech_id, callsign);
}

void TTSManager::resumed(uint32_t speech_id, std::string callsign) {
    TTSLOG_WARNING(" [id=%d]", speech_id);

    m_callback->onSpeechResume(speech_id, callsign);
}

void TTSManager::cancelled(std::vector<uint32_t> &speeches, std::string callsign) {
    if(speeches.size() <= 0)
        return;

    m_callback->onSpeechCancelled(speeches, callsign);
}

void TTSManager::interrupted(uint32_t speech_id, std::string callsign) {
    TTSLOG_WARNING(" [id=%d]", speech_id);

    m_callback->onSpeechInterrupted(speech_id, callsign);
}

void TTSManager::networkerror(uint32_t speech_id, std::string callsign){
    TTSLOG_WARNING(" [id=%d]", speech_id);

    m_callback->onNetworkError(speech_id, callsign);
}

void TTSManager::playbackerror(uint32_t speech_id, std::string callsign){
    TTSLOG_WARNING(" [id=%d]", speech_id);

    m_callback->onPlaybackError(speech_id, callsign);
}

} // namespace TTS
