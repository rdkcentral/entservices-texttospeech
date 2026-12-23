#ifndef _TTS_ENGINE_H_
#define _TTS_ENGINE_H_

#include "TTSCommon.h"
#include "TTSSpeaker.h"
#include "TTSConfiguration.h"
#include <ITTSProvider.h>

#include <interfaces/ITextToSpeech.h>

#include <vector>
#include <set>

typedef rdk::tts::ITTSProvider* (*CreateProviderFn)();
typedef void (*DestroyProviderFn)(rdk::tts::ITTSProvider*);

namespace TTS {

class TTSEventCallback {
public:
    TTSEventCallback() {}
    virtual ~TTSEventCallback() {}

    virtual void onTTSStateChanged(bool enabled) { (void)enabled; }
    virtual void onVoiceChanged(std::string voice) { (void)voice; }
    virtual void onWillSpeak(SpeechData &data) { (void)data; }
    virtual void onConfigChanged(const WPEFramework::Exchange::ITextToSpeech::DeviceConfiguration& config) { (void)config; }
    virtual void onSpeechStart(SpeechData &data) { (void)data; }
    virtual void onSpeechPause(uint32_t speechId,string callsign) { (void)speechId; }
    virtual void onSpeechResume(uint32_t speechId,string callsign) { (void)speechId; }
    virtual void onSpeechCancelled(std::vector<uint32_t> speechIds,string callsign) { (void)speechIds; }
    virtual void onSpeechInterrupted(uint32_t speechId,string callsign) { (void)speechId; }
    virtual void onNetworkError(uint32_t speechId, string callsign) { (void)speechId; }
    virtual void onPlaybackError(uint32_t speechId, string callsign) { (void)speechId; }
    virtual void onSpeechComplete(SpeechData &data) { (void)data; }
    virtual void onVoicesChanged(){}
};

class TTSManager : public TTSSpeakerClient{
public:
    static TTSManager *create(TTSEventCallback *eventCallback);
    TTSManager(TTSEventCallback *eventCallback);
    virtual ~TTSManager();

    TTS_Error enableTTS(bool enable);
    bool isTTSEnabled();
	bool loadProvider();
	bool isProviderReady() const;

    bool cacheSupportedVoices(std::set<std::string>& supportedLanguages);
    bool validateLanguageAndVoice(const std::string& language,std::string& voice) const;
	
    TTS_Error getVoices(std::string language,std::vector<WPEFramework::Exchange::ITextToSpeech::VoiceInfo>& voices);
    TTS_Error setDeviceConfiguration(WPEFramework::Exchange::ITextToSpeech::DeviceConfiguration &configuration);
    TTS_Error getDeviceConfiguration(WPEFramework::Exchange::ITextToSpeech::DeviceConfiguration &configuration);
    TTS_Error setPrimaryVolDuck(const uint8_t prim);
    TTS_Error setACL(std::string method,std::string apps);
	TTS_Error setProviderConfiguration(const std::string& config);

    //Access control
    bool setAccessList(const string &key,const string &value);
    bool checkAccess(const string &method,string &callsign);

    //Speak APIs
    TTS_Error speak(int speechId, std::string callsign, std::string text);
    TTS_Error speakWithUtterance(int speechId, std::string callsign, const WPEFramework::Exchange::ITextToSpeech::SpeechUtterance &utterance, std::string text);
    TTS_Error pause(uint32_t id);
    TTS_Error resume(uint32_t id);
    TTS_Error shut(uint32_t id);
    TTS_Error isSpeaking(uint32_t id, bool &speaking);
    TTS_Error getSpeechState(uint32_t id, SpeechState &state);
    TTS_Error clearAudioPipeline();

    virtual TTSConfiguration *configuration() {return &m_defaultConfiguration;}

    //Speak Events
    virtual void willSpeak(uint32_t speech_id, std::string callsign, std::string text);
    virtual void started(uint32_t speech_id, std::string callsign, std::string text);
    virtual void spoke(uint32_t speech_id, std::string callsign, std::string text);
    virtual void paused(uint32_t speech_id, std::string callsign);
    virtual void resumed(uint32_t speech_id, std::string callsign);
    virtual void cancelled(std::vector<uint32_t> &speeches, std::string callsign);
    virtual void interrupted(uint32_t speech_id, std::string callsign);
    virtual void networkerror(uint32_t speech_id, std::string callsign);
    virtual void playbackerror(uint32_t speech_id, std::string callsign);

private:
    TTSConfiguration m_defaultConfiguration;
    TTSEventCallback *m_callback;
	void* m_providerLibrary;
	rdk::tts::ITTSProvider* m_provider;
	DestroyProviderFn m_destroyProvider;
	bool m_providerReady;
    TTSSpeaker *m_speaker;
    bool m_needsConfigStoreUpdate;
    std::map<std::string,std::string> m_accessControlList;
    std::map<std::string,std::vector<rdk::tts::Voice>> m_supportedVoices;
};

} // namespace TTS

#endif