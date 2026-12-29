#ifndef _TTS_CONFIG_H_
#define _TTS_CONFIG_H_
#include <string>
#include <mutex>
#include <vector>

namespace TTS {
class TTSConfiguration {
public:
    TTSConfiguration();
    TTSConfiguration(TTSConfiguration& obj);
    TTSConfiguration& operator = (const TTSConfiguration& obj);
    ~TTSConfiguration();

    bool setEndPoint(const std::string endpoint);
    bool setSecureEndPoint(const std::string endpoint);
    bool setLanguage(const std::string language);
    bool setVoice(const std::string voice);
    bool setEnabled(const bool dnabled);
    bool setVolume(const double volume);
    bool setRate(const double rate);
    bool setPitch(const double pitch);
    bool setPrimVolDuck(const int8_t primvolduck);
    void setPreemptiveSpeak(const bool preemptive);

    const std::string &endPoint() { return m_ttsEndPoint; }
    const std::string &secureEndPoint() { return m_ttsEndPointSecured; }
    const std::string &language() { return m_language; }
    const double &volume() { return m_volume; }
    const double &pitch() { return m_pitch; }
    const double &rate() { return m_rate; }
    const int8_t &primVolDuck() { return m_primVolDuck; }
    bool enabled() { return m_enabled; }
    bool isPreemptive() { return m_preemptiveSpeaking; }
    bool loadFromConfigStore();
    bool updateConfigStore();
    const std::string &voice() { return m_voice; }

    bool updateWith(TTSConfiguration &config);
    bool isValid();

private:
    std::string m_ttsEndPoint;
    std::string m_ttsEndPointSecured;
    std::string m_language;
    std::string m_voice;
    double m_volume;
    double m_pitch;
    double m_rate;
    int8_t m_primVolDuck;
    bool m_preemptiveSpeaking;
    bool m_enabled;
    std::mutex m_mutex;
};

}//end of TTS namespace

namespace WPEFramework {
namespace Plugin {

bool _readFromFile(
    std::string filename,
    TTS::TTSConfiguration& ttsConfig);

bool _writeToFile(
    std::string filename,
    TTS::TTSConfiguration& ttsConfig);

} // namespace Plugin
} // namespace WPEFramework

#endif