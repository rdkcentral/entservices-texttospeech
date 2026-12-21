#include "TTSConfiguration.h"

#include "TTSCommon.h"
#include "UtilsJsonRpc.h"

#define TTS_CONFIGURATION_STORE "/opt/persistent/tts.setting.ini"
#define UPDATE_AND_RETURN(o, n) if(o != n) { o = n; return true; }

namespace TTS {

TTSConfiguration::TTSConfiguration() :
    m_ttsEndPoint(""),
    m_ttsEndPointSecured(""),
    m_language("en-US"),
    m_voice(""),
    m_volume(1.0),
    m_pitch(1.0),
    m_rate(1.0),
    m_primVolDuck(25),
    m_preemptiveSpeaking(true),
    m_enabled(false)
{
}

TTSConfiguration::~TTSConfiguration()
{
}

TTSConfiguration::TTSConfiguration(TTSConfiguration& config)
{
    m_ttsEndPoint = config.m_ttsEndPoint;
    m_ttsEndPointSecured = config.m_ttsEndPointSecured;
    m_language = config.m_language;
    m_voice = config.m_voice;
    m_volume = config.m_volume;
    m_pitch = config.m_pitch;
    m_rate = config.m_rate;
    m_primVolDuck = config.m_primVolDuck;
    m_preemptiveSpeaking = config.m_preemptiveSpeaking;
    m_enabled = config.m_enabled;
}

TTSConfiguration& TTSConfiguration::operator=(const TTSConfiguration& config)
{
    if (this != &config) {
        m_ttsEndPoint = config.m_ttsEndPoint;
        m_ttsEndPointSecured = config.m_ttsEndPointSecured;
        m_language = config.m_language;
        m_voice = config.m_voice;
        m_volume = config.m_volume;
        m_pitch = config.m_pitch;
        m_rate = config.m_rate;
        m_primVolDuck = config.m_primVolDuck;
        m_preemptiveSpeaking = config.m_preemptiveSpeaking;
        m_enabled = config.m_enabled;
    }

    return *this;
}

bool TTSConfiguration::setEndPoint(const std::string endpoint)
{
    if (!endpoint.empty()) {
        UPDATE_AND_RETURN(m_ttsEndPoint, endpoint);
    }

    TTSLOG_VERBOSE("Invalid TTSEndPoint input \"%s\"", endpoint.c_str());
    return false;
}

bool TTSConfiguration::setSecureEndPoint(const std::string endpoint)
{
    if (!endpoint.empty()) {
        UPDATE_AND_RETURN(m_ttsEndPointSecured, endpoint);
    }

    TTSLOG_VERBOSE("Invalid Secured TTSEndPoint input \"%s\"", endpoint.c_str());
    return false;
}


bool TTSConfiguration::setLanguage(const std::string language)
{
    if (!language.empty()) {
        UPDATE_AND_RETURN(m_language, language);
    }

    TTSLOG_VERBOSE("Empty Language input");
    return false;
}

bool TTSConfiguration::setVoice(const std::string voice)
{
    if (!voice.empty()) {
        UPDATE_AND_RETURN(m_voice, voice);
    }

    TTSLOG_VERBOSE("Empty Voice input");
    return false;
}

bool TTSConfiguration::setVolume(const double volume)
{
    if (volume >= 0.1 && volume <= 1.0) {
        UPDATE_AND_RETURN(m_volume, volume);
    }

    TTSLOG_VERBOSE("Invalid Volume input \"%lf\"", volume);
    return false;
}

bool TTSConfiguration::setPitch(const double pitch)
{
    if ((pitch >= 0.0 &&
         pitch <= 2.0)) {

        UPDATE_AND_RETURN(m_pitch, pitch);
    }

    TTSLOG_VERBOSE("Invalid pitch input \"%lf\"", pitch);
    return false;
}

bool TTSConfiguration::setRate(const double rate)
{
    if (rate >= 0.0 && rate <= 10.0) {
        UPDATE_AND_RETURN(m_rate, rate);
    }

    TTSLOG_VERBOSE("Invalid Rate input \"%u\"", rate);
    return false;
}

bool TTSConfiguration::setPrimVolDuck(const int8_t primvolduck)
{
    if (primvolduck >= 0 && primvolduck <= 100) {
        UPDATE_AND_RETURN(m_primVolDuck, primvolduck);
    }

    TTSLOG_VERBOSE("Invalid PrimVolDuck input \"%d\"", primvolduck);
    return false;
}

bool TTSConfiguration::setEnabled(const bool enabled)
{
    UPDATE_AND_RETURN(m_enabled, enabled);
    return false;
}

void TTSConfiguration::setPreemptiveSpeak(const bool preemptive)
{
    m_preemptiveSpeaking = preemptive;
}

bool TTSConfiguration::loadFromConfigStore()
{
    return WPEFramework::Plugin::_readFromFile(
        TTS_CONFIGURATION_STORE,
        *this);
}

bool TTSConfiguration::updateConfigStore()
{
    return WPEFramework::Plugin::_writeToFile(
        TTS_CONFIGURATION_STORE,
        *this);
}

bool TTSConfiguration::updateWith(TTSConfiguration& nConfig)
{
    bool updated = false;

    setEndPoint(nConfig.m_ttsEndPoint);
    setSecureEndPoint(nConfig.m_ttsEndPointSecured);

    updated |= setLanguage(nConfig.m_language);
    updated |= setVoice(nConfig.m_voice);
    updated |= setVolume(nConfig.m_volume);
    updated |= setRate(nConfig.m_rate);

    return updated;
}

} // namespace TTS