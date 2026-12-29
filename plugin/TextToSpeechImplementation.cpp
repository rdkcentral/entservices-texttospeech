/*
 * If not stated otherwise in this file or this component's LICENSE file the
 * following copyright and licenses apply:
 *
 * Copyright 2020 RDK Management
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "TextToSpeechImplementation.h"
#include <sys/prctl.h>
#include "UtilsJsonRpc.h"
#include <mutex>
#include <fstream>
#include <sstream>

#include "TextToSpeechValidator.h"

#define TTS_MAJOR_VERSION 1
#define TTS_MINOR_VERSION 0
#define TTS_CONFIG_FILE_PATH "/etc/entservices/ttsConfig.json"

#define GET_STR(map, key, def) ((map.HasLabel(key) && !map[key].String().empty() && map[key].String() != "null") ? map[key].String() : def)

#undef returnResponse
#define returnResponse(success) \
    response["success"] = success; \
    CONVERT_PARAMETERS_FROMJSON(); \
    LOGTRACEMETHODFIN(); \
    return (Core::ERROR_NONE);

namespace WPEFramework {
namespace Plugin {


    SERVICE_REGISTRATION(TextToSpeechImplementation, TTS_MAJOR_VERSION, TTS_MINOR_VERSION);

    TTS::TTSManager* TextToSpeechImplementation::_ttsManager = NULL;

    TextToSpeechImplementation::TextToSpeechImplementation() : _adminLock()
    {
        if(!_ttsManager)
            _ttsManager = TTS::TTSManager::create(this);
    }

    TextToSpeechImplementation::~TextToSpeechImplementation()
    {
        if(_ttsManager) {
            delete _ttsManager;
            _ttsManager = NULL;
        }
    }

    static bool readTTSConfigFile(const std::string& path, std::string& out)
    {
        std::ifstream file(path, std::ios::in | std::ios::binary);
        if (!file.is_open()) {
            return false;
        }
        std::ostringstream ss;
        ss << file.rdbuf();   // read entire file
        out = ss.str();
        return !out.empty();
    }

    uint32_t TextToSpeechImplementation::Configure(PluginHost::IShell* service)
    {
        if(!_ttsManager)
            return 0;

        InputValidation::Instance().setLogger([] (const char *log) { TTSLOG_WARNING(log); });
        InputValidation::Instance().addValidator("ttsendpoint", ExpectedValues<std::string>("^https?://[a-zA-Z0-9]+.*"));
        InputValidation::Instance().addValidator("ttsendpointsecured", ExpectedValues<std::string>("^https://[a-zA-Z0-9]+.*"));
        InputValidation::Instance().addValidator("speechid", ExpectedValues<uint32_t>(1, UINT32_MAX));
        InputValidation::Instance().addValidator<double>("rate",[](const double& v) {
           return (v >= 0.1 && v <= 10.0);
        });
        InputValidation::Instance().addValidator<double>("volume",[](const double& v) {
        return (v >= 0.0 && v <= 1.0);
        });
        InputValidation::Instance().addValidator("primvolduckpercent", ExpectedValues<std::string>("^-?[0-9]+$"));
        InputValidation::Instance().addValidator("setPrimaryVolDuck", ExpectedValues<uint8_t>(0, 100));
        InputValidation::Instance().addValidator<double>("utteranceRate", [](const double& v) {return (v == -1.0) || (v >= 0.1 && v <= 10.0); });
        InputValidation::Instance().addValidator<double>("utteranceVolume", [](const double& v) {return (v == -1.0) || (v >= 0.0 && v <= 1.0); });
        InputValidation::Instance().addValidator<double>("pitch", [](const double& v) { return (v == -1.0) || (v >= 0.0 && v <= 2.0);});

        TTS::TTSConfiguration *ttsConfig = _ttsManager->configuration();

        JsonObject config;
        std::string jsonText;
        if (!readTTSConfigFile(TTS_CONFIG_FILE_PATH, jsonText)) {
            TTSLOG_ERROR("Failed to read ttsconfig JSON file %s", TTS_CONFIG_FILE_PATH);
        }
        TTSLOG_INFO("tts config %s\n", jsonText.c_str());
        config.FromString(jsonText);

        ttsConfig->setEndPoint(GET_STR(config, "endpoint", ""));
        ttsConfig->setSecureEndPoint(GET_STR(config, "secureendpoint", ""));
        ttsConfig->setLanguage(GET_STR(config, "language", "en-US"));
        ttsConfig->setVoice(GET_STR(config, "voice", ""));
        ttsConfig->setVolume(std::stod(GET_STR(config, "volume", "1.0")));
        ttsConfig->setRate(std::stod(GET_STR(config, "rate", "1.0")));
        ttsConfig->setPitch(std::stod(GET_STR(config, "pitch", "1.0")));
        ttsConfig->setPrimVolDuck(std::stoi(GET_STR(config,"primvolduckpercent", "0")));

        ttsConfig->loadFromConfigStore();
        std::set<std::string> supportedLanguages;
        std::vector<WPEFramework::Exchange::ITextToSpeech::VoiceInfo> voices;

        // Cache supported voices and populate supportedLanguages set
        if (!_ttsManager->cacheSupportedVoices(supportedLanguages))
        {
            TTSLOG_ERROR("Failed to initialize supported voice cache");
        }

        InputValidation::Instance().addValidator("language",ExpectedValues<std::string>(supportedLanguages));
        TTSLOG_INFO("TTSEndPoint : %s", ttsConfig->endPoint().c_str());
        TTSLOG_INFO("SecureTTSEndPoint : %s", ttsConfig->secureEndPoint().c_str());
        TTSLOG_INFO("Language : %s", ttsConfig->language().c_str());
        TTSLOG_INFO("Voice : %s", ttsConfig->voice().c_str());
        TTSLOG_INFO("Volume : %lf", ttsConfig->volume());
        TTSLOG_INFO("Rate : %u", ttsConfig->rate());
        TTSLOG_INFO("Pitch : %lf", ttsConfig->pitch());
        TTSLOG_INFO("PrimaryVolumeDuck percentage : %d", ttsConfig->primVolDuck());
        TTSLOG_INFO("TTS is %s", ttsConfig->enabled()? "Enabled" : "Disabled");
       
        _ttsManager->enableTTS(ttsConfig->enabled());
        return 0;
    }

    Core::hresult TextToSpeechImplementation::Register(Exchange::ITextToSpeech::INotification* sink)
    {
        _adminLock.Lock();

        // Make sure a sink is not registered multiple times.
        ASSERT(std::find(_notificationClients.begin(), _notificationClients.end(), sink) == _notificationClients.end());

        _notificationClients.push_back(sink);
        sink->AddRef();

        _adminLock.Unlock();

        TRACE_L1("Registered a sink on the browser %p", sink);

        return Core::ERROR_NONE;
    }

    Core::hresult TextToSpeechImplementation::Unregister(Exchange::ITextToSpeech::INotification* sink)
    {
        _adminLock.Lock();

        std::list<Exchange::ITextToSpeech::INotification*>::iterator index(std::find(_notificationClients.begin(), _notificationClients.end(), sink));

        if (index != _notificationClients.end()) {
            (*index)->Release();
            _notificationClients.erase(index);
            TRACE_L1("Unregistered a sink on the browser %p", sink);
        }
         
        //callsign based unregister
        std::map<string,Exchange::ITextToSpeech::INotification*>::iterator callsignIndex;
        for (callsignIndex = _notificationCallsignClients.begin(); callsignIndex != _notificationCallsignClients.end(); ++callsignIndex)
        {
           if (callsignIndex->second == sink)
           {
               (callsignIndex->second)->Release();
               _notificationCallsignClients.erase(callsignIndex);
               TRACE_L1("Unregistered a sink on the browser %p", sink);
           }
        }

        _adminLock.Unlock();

        return Core::ERROR_NONE;
    }

    Core::hresult TextToSpeechImplementation::RegisterWithCallsign(const string callsign, Exchange::ITextToSpeech::INotification* sink)
    {
        _adminLock.Lock();
        TTSLOG_INFO("TTS thunder RegisterWithCallsign %s\n",callsign);

        _notificationCallsignClients[callsign] = sink;

        sink->AddRef();

        _adminLock.Unlock();

        TRACE_L1("Registered a sink on the browser %p", sink);

        return Core::ERROR_NONE;
    }

    uint32_t TextToSpeechImplementation::Request(PluginHost::IStateControl::command command)
    {
        // Not implemented
        return Core::ERROR_GENERAL;
    }

    Core::hresult TextToSpeechImplementation::Enable(const bool enable)
    {
        CHECK_TTS_MANAGER_RETURN_ON_FAIL();

        _adminLock.Lock();
        auto status = _ttsManager->enableTTS(enable);
        _adminLock.Unlock();

        TTSLOG_INFO("Enable TTS %s", enable ? "Enabled" : "Disabled");
        logResponse(status);
        return (status == TTS::TTS_OK) ? (Core::ERROR_NONE) : (Core::ERROR_GENERAL);
    }

    Core::hresult TextToSpeechImplementation::GetVoices(const string& language,Exchange::ITextToSpeech::IVoiceInfoIterator*& voices) const
    {
        CHECK_TTS_MANAGER_RETURN_ON_FAIL();

        TTSLOG_INFO("GetVoices\n");
        std::vector<Exchange::ITextToSpeech::VoiceInfo> ttsVoices;
        auto status = TTS::TTS_FAIL;

        _adminLock.Lock();
        TTSLOG_INFO("_ttsManager->getVoices");
        status = _ttsManager->getVoices(language, ttsVoices);
        _adminLock.Unlock();
        
        if (status == TTS::TTS_OK) {
            for (const auto& voice : ttsVoices) {
                TTSLOG_INFO("Voice Name : %s, Language : %s, IsDefault : %s",voice.name.c_str(),voice.language.c_str(),voice.isDefault ? "true" : "false");
            } 
            voices = Core::Service<RPC::IteratorType<IVoiceInfoIterator>>::Create<IVoiceInfoIterator>(ttsVoices);
            if (voices == nullptr) {
                TTSLOG_ERROR("Failed to create voice iterator");
                status = TTS::TTS_FAIL;
            }
        }
        logResponse(status);

        return (status == TTS::TTS_OK) ? Core::ERROR_NONE : Core::ERROR_GENERAL;
   } 

    Core::hresult TextToSpeechImplementation::ListVoices(const string language, RPC::IStringIterator*& voices) const
    {
        //deprecated, use GetVoices instead
        return (Core::ERROR_GENERAL);
    }

    Core::hresult TextToSpeechImplementation::SetConfiguration(const Exchange::ITextToSpeech::Configuration &object, Exchange::ITextToSpeech::TTSErrorDetail &ttsStatus)
    {
        //deprecated, use SetDeviceConfiguration instead
        return (Core::ERROR_GENERAL);
    }

    Core::hresult TextToSpeechImplementation::SetDeviceConfiguration(const Exchange::ITextToSpeech::DeviceConfiguration &object)
    {
        CHECK_TTS_MANAGER_RETURN_ON_FAIL();

        if((!object.ttsEndPoint.empty() && !InputValidation::Instance().validate("ttsendpoint", object.ttsEndPoint))
        || (!object.ttsEndPointSecured.empty() && !InputValidation::Instance().validate("ttsendpointsecured", object.ttsEndPointSecured))
        || (!InputValidation::Instance().validate("utteranceRate", object.rate))
        || (!InputValidation::Instance().validate("pitch", object.pitch))
        || (!InputValidation::Instance().validate("utteranceVolume", object.volume))) {
            TTSLOG_WARNING("Input device configuration(s) are invalid");
            return Core::ERROR_GENERAL;
        }

        Exchange::ITextToSpeech::DeviceConfiguration config;
        config.ttsEndPoint = object.ttsEndPoint;
        config.ttsEndPointSecured = object.ttsEndPointSecured;
        config.language =  object.language;
        config.voice =  object.voice;
        config.volume = object.volume;
        config.rate =  object.rate;
        config.pitch =  object.pitch;

        _adminLock.Lock();
        // Validate language and resolve voice using
        // the cached provider voice list.
        if (!config.language.empty())
        {
            if (!_ttsManager->validateLanguageAndVoice(
                config.language,
                config.voice))
            {
                TTSLOG_ERROR(
                    "Unsupported language or no default voice: %s",
                    config.language.c_str());

                _adminLock.Unlock();

                return Core::ERROR_GENERAL;
            }
        }
        auto status = _ttsManager->setDeviceConfiguration(config);
        _adminLock.Unlock();

        TTSLOG_INFO("Set Device Configuration invoked\n");
        TTSLOG_INFO("TTSEndPoint : %s", config.ttsEndPoint.c_str());
        TTSLOG_INFO("SecureTTSEndPoint : %s", config.ttsEndPointSecured.c_str());
        TTSLOG_INFO("Language : %s", config.language.c_str());
        TTSLOG_INFO("Voice : %s", config.voice.c_str());
        TTSLOG_INFO("Volume : %lf",config.volume);
        TTSLOG_INFO("Rate : %lf", config.rate);
        TTSLOG_INFO("Pitch : %lf", config.pitch);

        logResponse(status);
        return (status == TTS::TTS_OK) ? (Core::ERROR_NONE) : (Core::ERROR_GENERAL);
    }

    Core::hresult TextToSpeechImplementation::SetFallbackText(const string scenario, const string value)
    {
       return (Core::ERROR_GENERAL);
    }

    Core::hresult TextToSpeechImplementation::SetPrimaryVolDuck(const uint8_t prim)
    {
        if(!InputValidation::Instance().validate("setPrimaryVolDuck", prim))
            return Core::ERROR_GENERAL;

        _adminLock.Lock();
        _ttsManager->setPrimaryVolDuck((int8_t)prim);
        _adminLock.Unlock();

        TTSLOG_INFO("prim volume duck updated %d\n",prim);
        return (Core::ERROR_NONE);
    }

    Core::hresult TextToSpeechImplementation::SetAPIKey(const string apikey)
    {
        return (Core::ERROR_NONE);
    }

    Core::hresult TextToSpeechImplementation::SetACL(const string method, const string apps)
    {
        CHECK_TTS_MANAGER_RETURN_ON_FAIL();

        if(method != "speak")
            return Core::ERROR_GENERAL;

        if(apps.empty() || apps.c_str()[0] == ' ' || apps == "NULL")
           return Core::ERROR_GENERAL;

        _adminLock.Lock();
        auto status = _ttsManager->setACL(method,apps);
        _adminLock.Unlock();

        TTSLOG_INFO("setACL invoked with method %s and app list %s",method.c_str(),apps.c_str());
        logResponse(status);
        return (status == TTS::TTS_OK) ? (Core::ERROR_NONE) : (Core::ERROR_GENERAL);
    }
    
    Core::hresult TextToSpeechImplementation::GetConfiguration(Exchange::ITextToSpeech::Configuration &exchangeConfig) const
    {
        return (Core::ERROR_GENERAL);
    }

    Core::hresult TextToSpeechImplementation::GetDeviceConfiguration(Exchange::ITextToSpeech::DeviceConfiguration &exchangeDeviceConfig) const
    {
        Exchange::ITextToSpeech::DeviceConfiguration ttsConfig;

        _adminLock.Lock();
        auto status = _ttsManager->getDeviceConfiguration(ttsConfig);
        _adminLock.Unlock();

        if(status == TTS::TTS_OK) {
            exchangeDeviceConfig.ttsEndPoint    = ttsConfig.ttsEndPoint;
            exchangeDeviceConfig.ttsEndPointSecured = ttsConfig.ttsEndPointSecured;
            exchangeDeviceConfig.language           = ttsConfig.language;
            exchangeDeviceConfig.voice              = ttsConfig.voice;
            exchangeDeviceConfig.rate               = ttsConfig.rate;
            exchangeDeviceConfig.volume             = ttsConfig.volume;
            exchangeDeviceConfig.pitch              = ttsConfig.pitch;
        }

        TTSLOG_INFO("Get DeviceConfiguration invoked\n");
        TTSLOG_INFO("TTSEndPoint : %s",  ttsConfig.ttsEndPoint.c_str());
        TTSLOG_INFO("SecureTTSEndPoint : %s", ttsConfig.ttsEndPointSecured.c_str());
        TTSLOG_INFO("Language : %s",  ttsConfig.language.c_str());
        TTSLOG_INFO("Voice : %s",  ttsConfig.voice.c_str());
        TTSLOG_INFO("Volume : %lf", ttsConfig.volume);
        TTSLOG_INFO("Rate : %lf",  ttsConfig.rate);
        TTSLOG_INFO("Pitch : %lf",  ttsConfig.pitch);

        logResponse(status);
        return (status == TTS::TTS_OK) ? (Core::ERROR_NONE) : (Core::ERROR_GENERAL);
    }

    Core::hresult TextToSpeechImplementation::Enable(bool &enable) const
    {
        CHECK_TTS_MANAGER_RETURN_ON_FAIL();

        _adminLock.Lock();
        enable = _ttsManager->isTTSEnabled();
        _adminLock.Unlock();

        TTSLOG_INFO("Is TTS Enabled %s", enable ? "Enabled" : "Disabled");
        return (Core::ERROR_NONE);
    }

    uint32_t nextSpeechId() {
        static uint32_t counter = 0;

        if(counter >= 0xFFFFFFFF)
            counter = 0;

        return ++counter;
    }

    Core::hresult TextToSpeechImplementation::SetProviderConfiguration(
    const string& providerConfig)
    {
    CHECK_TTS_MANAGER_RETURN_ON_FAIL();

    _adminLock.Lock();

    auto status = _ttsManager->setProviderConfiguration(providerConfig);

    _adminLock.Unlock();

    logResponse(status);

    return (status == TTS::TTS_OK)
        ? Core::ERROR_NONE
        : Core::ERROR_GENERAL;
    }
    Core::hresult TextToSpeechImplementation::Speak(const string callsign, const string text, uint32_t &speechid, Exchange::ITextToSpeech::TTSErrorDetail &ttsStatus)
    {
        CHECK_TTS_MANAGER_RETURN_ON_FAIL();

        _adminLock.Lock();
        speechid = nextSpeechId();
        auto status = _ttsManager->speak(speechid,callsign,text);
        ttsStatus = (Exchange::ITextToSpeech::TTSErrorDetail) status;
        _adminLock.Unlock();

        if(status != TTS::TTS_OK)
            speechid = -1;
#if TTS_TEXT_LOG
        /* This log should not be present in prod builds*/
        TTSLOG_INFO("Speak invoked with text %s and speech id returned %d\n",text.c_str(),speechid);
#endif
        logResponse(status);
        return (status == TTS::TTS_OK) ? (Core::ERROR_NONE) : (Core::ERROR_GENERAL);
    }

    Core::hresult TextToSpeechImplementation::SpeakWithUtterance(const string& callsign, const Exchange::ITextToSpeech::SpeechUtterance& utterance, const string& text,\
         uint32_t& speechid, Exchange::ITextToSpeech::TTSErrorDetail &ttsStatus)
    {
        CHECK_TTS_MANAGER_RETURN_ON_FAIL();
        _adminLock.Lock();
        speechid = nextSpeechId();
        if( (!InputValidation::Instance().validate("utteranceRate", utterance.rate))
        || (!InputValidation::Instance().validate("pitch", utterance.pitch))
        || (!InputValidation::Instance().validate("utteranceVolume", utterance.volume))) {
            TTSLOG_WARNING("speak utterance params are invalid: language=%s, voice=%s, volume=%lf, rate=%lf, pitch = %lf\n",
                   utterance.language.c_str(), utterance.voice.c_str(), utterance.volume, utterance.rate, utterance.pitch);
            _adminLock.Unlock();
            ttsStatus = Exchange::ITextToSpeech::TTSErrorDetail::TTS_INVALID_CONFIGURATION;
            speechid = -1;
            return Core::ERROR_GENERAL;
        }
        // Make a copy because voice may need correction
        auto validatedUtterance = utterance;
        // Use configured device language if not supplied
        if (validatedUtterance.language.empty())
        {
            validatedUtterance.language =
                _ttsManager->configuration()->language();
        }
        // Validate language and resolve default voice
        if (!_ttsManager->validateLanguageAndVoice(
            validatedUtterance.language,
            validatedUtterance.voice))
        {
            TTSLOG_ERROR(
                "Unsupported language or no default voice: %s",
                validatedUtterance.language.c_str());

            _adminLock.Unlock();

            ttsStatus =
                Exchange::ITextToSpeech::TTSErrorDetail::
                    TTS_INVALID_CONFIGURATION;

            speechid = static_cast<uint32_t>(-1);

             return Core::ERROR_GENERAL;
        }

        auto status = _ttsManager->speakWithUtterance(speechid, callsign, validatedUtterance, text);
        ttsStatus = (Exchange::ITextToSpeech::TTSErrorDetail) status;
        _adminLock.Unlock();

        if(status != TTS::TTS_OK)
            speechid = -1;
#if TTS_TEXT_LOG
        /* This log should not be present in prod builds*/
        TTSLOG_INFO("SpeakWithUtterance invoked with text %s and speech id returned %d\n",text.c_str(),speechid);
#endif
        logResponse(status);
        return (status == TTS::TTS_OK) ? (Core::ERROR_NONE) : (Core::ERROR_GENERAL);
    }

    Core::hresult TextToSpeechImplementation::GetInterfaceVersion(uint32_t& version) const
    {
        version = ITEXTTOSPEECH_VERSION;
        return Core::ERROR_NONE;
    }

    Core::hresult TextToSpeechImplementation::GetCapability(Capability capability, bool& hasCapability) const
    {
        hasCapability = false;

        switch (capability) {
            case Capability::RAW_TEXT:
                hasCapability = true;/* currently supporting only RAW text */
                break;

            case Capability::SSML:
                /* SSML format needs to be implemented */
                break;

            default:
                break;
        }

        return Core::ERROR_NONE;
    }

    Core::hresult TextToSpeechImplementation::GetCapabilities(ICapabilityIterator*& capabilities) const
    {
        std::vector<Capability> supportedCapabilities = {Capability::RAW_TEXT};
        capabilities = Core::ServiceType<RPC::IteratorType<ICapabilityIterator>>::Create<ICapabilityIterator>(supportedCapabilities);
        if (capabilities == nullptr)
        {
            return Core::ERROR_GENERAL;
        }
        return Core::ERROR_NONE;
    }

    Core::hresult TextToSpeechImplementation::Cancel(const uint32_t speechid)
    {
        CHECK_TTS_MANAGER_RETURN_ON_FAIL();
        auto status = TTS::TTS_FAIL;

        if(InputValidation::Instance().validate("speechid",speechid)) {
            _adminLock.Lock();
            status = _ttsManager->shut(speechid);
            _adminLock.Unlock();
        }

        TTSLOG_INFO("Cancel invoked with speechid %d",speechid);
        logResponse(status);
        return (status == TTS::TTS_OK) ? (Core::ERROR_NONE) : (Core::ERROR_GENERAL);
    }

    Core::hresult TextToSpeechImplementation::Pause(const uint32_t speechid, Exchange::ITextToSpeech::TTSErrorDetail &ttsStatus)
    {
        CHECK_TTS_MANAGER_RETURN_ON_FAIL();

        _adminLock.Lock();
        auto status =  _ttsManager->pause(speechid);
        ttsStatus = (Exchange::ITextToSpeech::TTSErrorDetail) status;
        _adminLock.Unlock();

        TTSLOG_INFO("Pause invoked with speechid %d",speechid);
        logResponse(status);
        return (status == TTS::TTS_OK) ? (Core::ERROR_NONE) : (Core::ERROR_GENERAL);
    }

    Core::hresult TextToSpeechImplementation::Resume(const uint32_t speechid, Exchange::ITextToSpeech::TTSErrorDetail &ttsStatus)
    {
        CHECK_TTS_MANAGER_RETURN_ON_FAIL();

        _adminLock.Lock();
        auto status = _ttsManager->resume(speechid);
        ttsStatus = (Exchange::ITextToSpeech::TTSErrorDetail) status;
        _adminLock.Unlock();

        TTSLOG_INFO("Resume invoked with speechid %d",speechid);
        logResponse(status);
        return (status == TTS::TTS_OK) ? (Core::ERROR_NONE) : (Core::ERROR_GENERAL);
    }


    Core::hresult TextToSpeechImplementation::GetSpeechState(const  uint32_t speechid, Exchange::ITextToSpeech::SpeechState &estate)
    {
        CHECK_TTS_MANAGER_RETURN_ON_FAIL();
        TTS::SpeechState state;
        auto status = TTS::TTS_FAIL;

        if(InputValidation::Instance().validate("speechid", speechid)) {
            _adminLock.Lock();
            status = _ttsManager->getSpeechState(speechid, state);
            _adminLock.Unlock();
        }

        if(status == TTS::TTS_OK)
            estate = (Exchange::ITextToSpeech::SpeechState) state;

        logResponse(status);
        return (status == TTS::TTS_OK) ? (Core::ERROR_NONE) : (Core::ERROR_GENERAL);
    }

    void TextToSpeechImplementation::dispatchEvent(Event event, string callsign, const JsonValue &params)
    {
        Core::IWorkerPool::Instance().Submit(Job::Create(this, event, callsign, params));
    }

    void TextToSpeechImplementation::Dispatch(Event event, string callsign, const JsonValue params)
    {
        _adminLock.Lock();

        std::list<Exchange::ITextToSpeech::INotification*>::iterator index(_notificationClients.begin());

        while (index != _notificationClients.end()) {
            switch(event) {
                case STATE_CHANGED:     (*index)->OnTTSStateChanged(params.Boolean()); break;
                case VOICE_CHANGED:     (*index)->OnVoiceChanged(params.String()); break;
                case WILL_SPEAK:        (*index)->OnSpeechReady(params.Number()); break;
                case SPEECH_START:      (*index)->OnSpeechStarted(params.Number()); break;
                case SPEECH_PAUSE:      (*index)->OnSpeechPaused(params.Number()); break;
                case SPEECH_RESUME:     (*index)->OnSpeechResumed(params.Number()); break;
                case SPEECH_INTERRUPT:  (*index)->OnSpeechInterrupted(params.Number()); break;
                case NETWORK_ERROR:     (*index)->OnNetworkError(params.Number()); break;
                case PLAYBACK_ERROR:    (*index)->OnPlaybackError(params.Number()); break;
                case SPEECH_COMPLETE:   (*index)->OnSpeechComplete(params.Number()); break;
                case VOICES_CHANGED:    (*index)->OnVoicesChanged(); break;
                case CONFIG_CHANGED:{
                    Exchange::ITextToSpeech::DeviceConfiguration config;
                    config.ttsEndPoint = params.Object()["ttsEndPoint"].String();
                    config.ttsEndPointSecured = params.Object()["ttsEndPointSecured"].String();
                    config.language = params.Object()["language"].String();
                    config.voice =  params.Object()["voice"].String();
                    config.volume = params.Object()["volume"].Number();
                    config.rate = params.Object()["rate"].Number();
                    config.pitch = params.Object()["pitch"].Number();

                    (*index)->OnDeviceConfigurationChanged(config);
                    break;
                }
                default: break;
            }
            ++index;
        }

        //notification to client with callsign
        std::map<string,Exchange::ITextToSpeech::INotification*>::iterator callsignindex(_notificationCallsignClients.find(callsign));
        if (callsignindex != _notificationCallsignClients.end()) {
             TTSLOG_INFO("Delivering event to callsign %s \n", (callsignindex->first).c_str());
             switch(event) {
                case WILL_SPEAK:        (callsignindex->second)->OnSpeechReady(params.Number()); break;
                case SPEECH_START:      (callsignindex->second)->OnSpeechStarted(params.Number()); break;
                case SPEECH_PAUSE:      (callsignindex->second)->OnSpeechPaused(params.Number()); break;
                case SPEECH_RESUME:     (callsignindex->second)->OnSpeechResumed(params.Number()); break;
                case SPEECH_INTERRUPT:  (callsignindex->second)->OnSpeechInterrupted(params.Number()); break;
                case NETWORK_ERROR:     (callsignindex->second)->OnNetworkError(params.Number()); break;
                case PLAYBACK_ERROR:    (callsignindex->second)->OnPlaybackError(params.Number()); break;
                case SPEECH_COMPLETE:   (callsignindex->second)->OnSpeechComplete(params.Number()); break;
                case CONFIG_CHANGED:{
                    Exchange::ITextToSpeech::DeviceConfiguration config;
                    config.ttsEndPoint = params.Object()["ttsEndPoint"].String();
                    config.ttsEndPointSecured = params.Object()["ttsEndPointSecured"].String();
                    config.language = params.Object()["language"].String();
                    config.voice =  params.Object()["voice"].String();
                    config.volume = params.Object()["volume"].Number();
                    config.rate = params.Object()["rate"].Number();
                    config.pitch = params.Object()["pitch"].Number();

                    (callsignindex->second)->OnDeviceConfigurationChanged(config);
                    break;
                }
                default: break;            
             }
         }

        _adminLock.Unlock();
    }


    void TextToSpeechImplementation::onConfigChanged(const Exchange::ITextToSpeech::DeviceConfiguration& config)
    {
        TTSLOG_INFO("Notify OnDeviceConfigurationChanged");
        JsonObject params; 
        params["ttsEndPoint"] = JsonValue(config.ttsEndPoint); 
        params["ttsEndPointSecured"] = JsonValue(config.ttsEndPointSecured); 
        params["language"] = JsonValue(config.language); 
        params["voice"] = JsonValue(config.voice); 
        params["volume"] = JsonValue(config.volume); 
        params["rate"] = JsonValue(config.rate); 
        params["pitch"] = JsonValue(config.pitch); 
        dispatchEvent(CONFIG_CHANGED, " ", JsonValue(params));
    }

    void TextToSpeechImplementation::onTTSStateChanged(bool state)
    {
        TTSLOG_INFO("Notify onttsstatechanged, state: %s", (state ? "true" : "false"));
        dispatchEvent(STATE_CHANGED, " ", JsonValue((bool)state));
    }

    void TextToSpeechImplementation::onVoiceChanged(std::string voice)
    {
        TTSLOG_INFO("Notify onvoicechanged, voice: %s", voice.c_str());
        dispatchEvent(VOICE_CHANGED, " ", JsonValue((std::string)voice));
    }

    void TextToSpeechImplementation::onVoicesChanged()
    {
        TTSLOG_INFO("Notify onvoiceschanged");
        dispatchEvent(VOICES_CHANGED, " ",  JsonValue{});
    }

    void TextToSpeechImplementation::onWillSpeak(TTS::SpeechData &data)
    {
        TTSLOG_INFO("Notify onwillspeak, speechId: %d", data.id);
        dispatchEvent(WILL_SPEAK, data.callsign, JsonValue((int)data.id));
    }

    void TextToSpeechImplementation::onSpeechStart(TTS::SpeechData &data)
    {
        TTSLOG_INFO("Notify onspeechstart, speechId: %d", data.id);
        dispatchEvent(SPEECH_START, data.callsign, JsonValue((int)data.id));
    }

    void TextToSpeechImplementation::onSpeechPause(uint32_t speechId, string callsign)
    {
        TTSLOG_INFO("Notify onspeechpause, speechId: %d", speechId);
        dispatchEvent(SPEECH_PAUSE, callsign, JsonValue((int)speechId));
    }

    void TextToSpeechImplementation::onSpeechResume(uint32_t speechId, string callsign)
    {
        TTSLOG_INFO("Notify onspeechresume, speechId: %d", speechId);
        dispatchEvent(SPEECH_RESUME, callsign, JsonValue((int)speechId));
    }

    void TextToSpeechImplementation::onSpeechCancelled(std::vector<uint32_t> speechIds, string callsign)
    {
        std::stringstream ss;
        for(auto it = speechIds.begin(); it != speechIds.end(); ++it)
        {
            if(it != speechIds.begin())
                ss << ",";
            ss << *it;
        }
        JsonObject params;
        params["speechid"]  = ss.str();
        dispatchEvent(SPEECH_CANCEL, callsign, params);
    }

    void TextToSpeechImplementation::onSpeechInterrupted(uint32_t speechId, string callsign)
    {
        TTSLOG_INFO("Notify onspeechinterrupted, speechId: %d", speechId);
        dispatchEvent(SPEECH_INTERRUPT, callsign, JsonValue((int)speechId));
    }

    void TextToSpeechImplementation::onNetworkError(uint32_t speechId, string callsign)
    {
        TTSLOG_INFO("Notify onnetworkerror, speechId: %d", speechId);
        dispatchEvent(NETWORK_ERROR, callsign, JsonValue((int)speechId));
    }

    void TextToSpeechImplementation::onPlaybackError(uint32_t speechId, string callsign)
    {
        TTSLOG_INFO("Notify onplaybackerror, speechId: %d", speechId);
        dispatchEvent(PLAYBACK_ERROR, callsign, JsonValue((int)speechId));
    }

    void TextToSpeechImplementation::onSpeechComplete(TTS::SpeechData &data)
    {
        TTSLOG_INFO("Notify onspeechcomplete, speechId: %d", data.id);
        dispatchEvent(SPEECH_COMPLETE, data.callsign, JsonValue((int)data.id));
    }

    void logResponse(TTS::TTS_Error X)
    {
        switch (X){
            case (TTS::TTS_OK):
                TTSLOG_VERBOSE("%s api operational success with TTS_OK code = %d", __func__, X);
                break;
            case (TTS::TTS_FAIL):
                TTSLOG_ERROR("%s api failed with TTS_FAIL error code = %d", __func__, X);
                break;
            case (TTS::TTS_NOT_ENABLED):
                TTSLOG_ERROR("%s api failed with TTS_NOT_ENABLED error code = %d", __func__, X);
                break;
            case (TTS::TTS_INVALID_CONFIGURATION):
                TTSLOG_ERROR("%s api failed with TTS_INVALID_CONFIGURATION error code = %d", __func__, X);
                break;
            default:
                TTSLOG_ERROR("%s api failed with unknow error code = %d", __func__, X);
        }
    }

    bool _readFromFile(std::string filename, TTS::TTSConfiguration &ttsConfig)
    {
        Core::File file(filename);
        if(file.Open()) {
            JsonObject config;
            if(config.IElement::FromFile(file)) {
                Core::JSON::Boolean enabled = config.Get("enabled").Boolean();
                ttsConfig.setEnabled(enabled.Value());
                ttsConfig.setVolume(std::stod(GET_STR(config,"volume","1.0")));
                ttsConfig.setRate(std::stod(GET_STR(config,"rate","1.0")));
                ttsConfig.setPrimVolDuck(static_cast<int8_t>(std::stoi(GET_STR(config,"primvolduckpercent","0"))));
                ttsConfig.setVoice(GET_STR(config,"voice",""));
                ttsConfig.setLanguage(GET_STR(config,"language",""));
                ttsConfig.setPitch(std::stod(GET_STR(config,"pitch","1.0")));
            return true;
            }
        file.Close();
        }
        return false;
    }   

    std::mutex fileMutex;
    bool _writeToFile(std::string filename, TTS::TTSConfiguration &ttsConfig)
    {
        std::lock_guard<std::mutex> lock(fileMutex);
        Core::File file(filename);
        JsonObject config;
        file.Create();
        config["enabled"] = JsonValue((bool)ttsConfig.enabled());
        config["volume"] = std::to_string(ttsConfig.volume());
        config["rate"] = std::to_string(ttsConfig.rate());
        config["pitch"] = std::to_string(ttsConfig.pitch());
        config["primvolduckpercent"] = std::to_string(ttsConfig.primVolDuck());
        config["voice"] = ttsConfig.voice();
        config["language"] = ttsConfig.language();
        config.IElement::ToFile(file);
        fsync((int)file);
        file.Close();
        return true;
    }

} // namespace Plugin
} // namespace WPEFramework
