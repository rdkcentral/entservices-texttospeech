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

#include "TextToSpeech.h"
#include "TextToSpeechValidator.h"
#include "UtilsJsonRpc.h"
#include "UtilsUnused.h"
#include "impl/TTSCommon.h"
#include "UtilsString.h"

#define GET_STR(map, key, def) ((map.HasLabel(key) && !map[key].String().empty() && map[key].String() != "null") ? map[key].String() : def)

namespace WPEFramework {
namespace Plugin {

    void TextToSpeech::RegisterAll()
    {
        Register("enabletts", &TextToSpeech::Enable, this);
        Register("getvoices", &TextToSpeech::GetVoices, this);
        Register("speakwithutterance", &TextToSpeech::SpeakWithUtterance, this);
        Register("listvoices", &TextToSpeech::ListVoices, this);
        Register("setdeviceconfiguration", &TextToSpeech::SetDeviceConfiguration, this);
        Register("getdeviceconfiguration", &TextToSpeech::GetDeviceConfiguration, this);
        Register("setttsconfiguration", &TextToSpeech::SetConfiguration, this);
        Register("getttsconfiguration", &TextToSpeech::GetConfiguration, this);
        Register("isttsenabled", &TextToSpeech::IsEnabled, this);
        Register("speak", &TextToSpeech::Speak, this);
        Register("cancel", &TextToSpeech::Cancel, this);
        Register("pause", &TextToSpeech::Pause, this);
        Register("resume", &TextToSpeech::Resume, this);
        Register("isspeaking", &TextToSpeech::IsSpeaking, this);
        Register("getspeechstate", &TextToSpeech::GetSpeechState, this);
        Register("setACL", &TextToSpeech::SetACL, this);
        Register("getapiversion", &TextToSpeech::getapiversion, this);
        Register("getinterfaceversion", &TextToSpeech::GetInterfaceVersion, this);
        Register("getcapability", &TextToSpeech::GetCapability, this);
        Register("getcapabilities", &TextToSpeech::GetCapabilities, this);

        InputValidation::Instance().setLogger([] (const char *log) { TTSLOG_WARNING(log); });
        InputValidation::Instance().addValidator("double_str", ExpectedValues<std::string>("^-?[0-9]+(\\.[0-9]+)?"));
        InputValidation::Instance().addValidator("primvolduckpercent", ExpectedValues<std::string>("^-?[0-9]+$"));
    }
    
    bool TextToSpeech::AddToAccessList(const string &key,const string &value)
    {
        std::map<std::string,std::string>::iterator itr;
        itr = m_AccessList.find(key);
        if (itr != m_AccessList.end())
        {  
            TTSLOG_INFO("method %s found in accesslist...replacing value with %s\n",key.c_str(),value.c_str());
            itr->second= value;
            return 1;
        }
        else
        {   
            TTSLOG_INFO("method %s not found..inserting to accesslist with value %s\n",key.c_str(),value.c_str());
            m_AccessList.insert(std::make_pair(key,value));
            return 0;
        }
    }   

    bool TextToSpeech::HasAccess(const string &method,string &app)
    {
        std::map<std::string,std::string>::iterator itr;
        itr = m_AccessList.find(method);
        if (itr != m_AccessList.end())
        {   
            string value = itr->second;
            string app_quote =  '\"' + app + '\"';//wrap it with double quote
            std::string::size_type pos = value.find(app_quote);
            TTSLOG_INFO("method %s found in accesslist and can be accessed by %s\n",method.c_str(),value.c_str());
            if(pos != std::string::npos)
            {
                TTSLOG_INFO("%s app has access to method  %s\n",app.c_str(),method.c_str());
                return true;
            }

            TTSLOG_WARNING("%s app does not have access to method  %s\n",app.c_str(),method.c_str());
            return false;
        }
        else
        {
            TTSLOG_WARNING("method :%s not found in accesslist\n",method.c_str());
            return false;
        }
    }

uint32_t TextToSpeech::SetACL(const JsonObject& parameters, JsonObject& response)
    {
        if(_tts) {
            CHECK_TTS_PARAMETER_RETURN_ON_FAIL("accesslist");
            TTSLOG_INFO("SetACL request:%s\n",parameters["accesslist"].String().c_str());
            JsonArray list = parameters["accesslist"].Array();

            for (JsonArray::Iterator it = list.Elements(); it.Next();)
            {
                JsonObject accesslist = it.Current().Object();

                std::string method = accesslist["method"].String();
                std::string apps = accesslist["apps"].String();
                Utils::String::trim(apps);

                if (method != "speak" ||  apps.empty() || apps == "NULL")
                {
                    TTSLOG_WARNING("SetACL wrong input parameters\n");
                    returnResponse(false);
                }
            }

            for (JsonArray::Iterator it = list.Elements(); it.Next();)
            {
                JsonObject accesslist = it.Current().Object();
                _tts->SetACL(accesslist["method"].String(), accesslist["apps"].String());
            }

            returnResponse(true);
        }
        return Core::ERROR_NONE;
    }

    uint32_t TextToSpeech::Enable(const JsonObject& parameters, JsonObject& response)
    {
        if(_tts) {
            CHECK_TTS_PARAMETER_RETURN_ON_FAIL("enabletts");
            _tts->Enable(parameters["enabletts"].Boolean());
            response["TTS_Status"] = static_cast<uint32_t> (TTS::TTS_OK);
            returnResponse(true);
        }
        return Core::ERROR_NONE;
    }

    uint32_t TextToSpeech::ListVoices(const JsonObject& parameters, JsonObject& response)
    {
        if(_tts) {
            CHECK_TTS_PARAMETER_RETURN_ON_FAIL("language");
            RPC::IStringIterator* voices = nullptr;
            auto status = _tts->ListVoices(parameters["language"].String(), voices);
            if (voices == nullptr || status != Core::ERROR_NONE) {
               response["TTS_Status"] = static_cast<uint32_t> (TTS::TTS_FAIL);
               response["message"] = "Failed to list voices";
               if (voices) {
                  voices->Release();
               }
               returnResponse(false);
            }
            JsonArray arr;
            string element;
            while (voices->Next(element) == true) {
                arr.Add(JsonValue(element));
            }
            response["voices"] = arr;
            response["TTS_Status"] = static_cast<uint32_t> (TTS::TTS_OK);
            voices->Release();
            returnResponse(true);
        }
        return Core::ERROR_NONE;
    }

    uint32_t TextToSpeech::GetConfiguration(const JsonObject& parameters, JsonObject& response)
    {
        if(_tts) {
            Exchange::ITextToSpeech::Configuration ttsConfig;
            _tts->GetConfiguration(ttsConfig);
            response["ttsendpoint"]         = ttsConfig.ttsEndPoint;
            response["ttsendpointsecured"]  = ttsConfig.ttsEndPointSecured;
            response["language"]            = ttsConfig.language;
            response["voice"]               = ttsConfig.voice;
            response["speechrate"]          = ttsConfig.speechRate;
            response["rate"]                = (int) ttsConfig.rate;
            response["volume"]              = std::to_string(ttsConfig.volume);
            response["TTS_Status"] = static_cast<uint32_t> (TTS::TTS_OK);
            returnResponse(true);
         }
         return Core::ERROR_NONE;
    }

    uint32_t TextToSpeech::GetInterfaceVersion(const JsonObject& parameters, JsonObject& response)
    {
        if(_tts) {
            uint32_t version = 0;
            _tts->GetInterfaceVersion(version);
            response["version"] = version;
            response["TTS_Status"] = static_cast<uint32_t> (TTS::TTS_OK);
            returnResponse(true);
         }
         return Core::ERROR_NONE;
    }

    uint32_t TextToSpeech::GetDeviceConfiguration(const JsonObject& parameters, JsonObject& response)
    {
        if(_tts) {
            Exchange::ITextToSpeech::DeviceConfiguration ttsConfig;
            _tts->GetDeviceConfiguration(ttsConfig);
            response["ttsendpoint"]         = ttsConfig.ttsEndPoint;
            response["ttsendpointsecured"]  = ttsConfig.ttsEndPointSecured;
            response["language"]            = ttsConfig.language;
            response["voice"]               = ttsConfig.voice;
            response["rate"]                = ttsConfig.rate;
            response["volume"]              = ttsConfig.volume;
            response["pitch"]              = ttsConfig.pitch;
            response["TTS_Status"] = static_cast<uint32_t> (TTS::TTS_OK);
            returnResponse(true);
         }
         return Core::ERROR_NONE;
    }

    uint32_t TextToSpeech::SetConfiguration(const JsonObject& parameters, JsonObject& response)
    {
        if(_tts) {
            Exchange::ITextToSpeech::TTSErrorDetail status = Exchange::ITextToSpeech::TTSErrorDetail::TTS_FAIL;
            Exchange::ITextToSpeech::Configuration config;
            config.ttsEndPoint = GET_STR(parameters, "ttsendpoint", "");
            config.ttsEndPointSecured = GET_STR(parameters, "ttsendpointsecured", "");
            config.language = GET_STR(parameters, "language", "");        
            #ifndef UNIT_TESTING
            config.voice = ""; //ignore voice from app           
            #else
            config.voice = GET_STR(parameters, "voice", "");
            #endif
            config.speechRate = GET_STR(parameters, "speechrate", "");

            std::string proxyVolume = GET_STR(parameters, "volume", "0.0");
            if(!InputValidation::Instance().validate("double_str", proxyVolume))
                goto config_failure;
            config.volume = (uint8_t) std::stod(proxyVolume);

            if(parameters.HasLabel("rate")) {
                int rate=0;
                getNumberParameter("rate", rate);
                config.rate = static_cast<uint8_t>(rate);
            } else {
                config.rate = 0;
            }

            if(parameters.HasLabel("authinfo")) {
                JsonObject auth = parameters["authinfo"].Object();
                if(auth["type"].String().compare("apikey") == 0) {
                    _tts->SetAPIKey(GET_STR(auth, "value", ""));
                } else {
                    goto config_failure;
                }
            }

            if(parameters.HasLabel("fallbacktext")) {
                JsonObject fallback = parameters["fallbacktext"].Object();
                _tts->SetFallbackText(fallback["scenario"].String(), fallback["value"].String());
            }

            if(parameters.HasLabel("primvolduckpercent")) {
                std::string primVolDuckProxy = GET_STR(parameters, "primvolduckpercent", "-1");
                if(!InputValidation::Instance().validate("primvolduckpercent", primVolDuckProxy))
                    goto config_failure;

                int8_t primVolDuck = (int8_t) std::stoi(primVolDuckProxy);
                if(Core::ERROR_NONE != _tts->SetPrimaryVolDuck(primVolDuck))
                    goto config_failure;
            }

            _tts->SetConfiguration(config, status);

        config_failure:
            response["TTS_Status"] = static_cast<uint32_t>(status);
            returnResponse(status == Exchange::ITextToSpeech::TTSErrorDetail::TTS_OK);
        }
        return Core::ERROR_NONE;
    }

    uint32_t TextToSpeech::GetCapability(const JsonObject& parameters, JsonObject& response)
    {
        if (_tts) {
            Exchange::ITextToSpeech::TTSErrorDetail status = Exchange::ITextToSpeech::TTSErrorDetail::TTS_FAIL;
            CHECK_TTS_PARAMETER_RETURN_ON_FAIL("capability");
            string capabilityString = parameters["capability"].String();
            Exchange::ITextToSpeech::Capability capability = Exchange::ITextToSpeech::Capability::UNSET;
            if (capabilityString == "RAW_TEXT") {
                capability = Exchange::ITextToSpeech::Capability::RAW_TEXT;
            } else if (capabilityString == "SSML") {
                capability = Exchange::ITextToSpeech::Capability::SSML;
            }
            bool hasCapability = false;
            if (_tts->GetCapability(capability, hasCapability) == Core::ERROR_NONE) {
                response["HasCapability"] = hasCapability;
                status = Exchange::ITextToSpeech::TTSErrorDetail::TTS_OK;
            }
            response["TTS_Status"] = static_cast<uint32_t>(status);
            returnResponse(status == Exchange::ITextToSpeech::TTSErrorDetail::TTS_OK);
        }
        return Core::ERROR_NONE;
    }

    uint32_t TextToSpeech::GetCapabilities(const JsonObject& parameters, JsonObject& response)
    {
        if (_tts) {
            Exchange::ITextToSpeech::TTSErrorDetail status = Exchange::ITextToSpeech::TTSErrorDetail::TTS_FAIL;
            Exchange::ITextToSpeech::ICapabilityIterator* capabilities = nullptr;

            if(_tts->GetCapabilities(capabilities) == Core::ERROR_NONE){
                JsonArray capabilityArray;
                Exchange::ITextToSpeech::Capability capability;
                while (capabilities->Next(capability)) {
                    switch (capability) {
                    case Exchange::ITextToSpeech::Capability::RAW_TEXT:
                        capabilityArray.Add("RAW_TEXT");
                        break;

                    case Exchange::ITextToSpeech::Capability::SSML:
                        capabilityArray.Add("SSML");
                        break;

                    default:
                        break;
                    }
                }
                response["Capabilities"] = capabilityArray;
                capabilities->Release();
                status = Exchange::ITextToSpeech::TTSErrorDetail::TTS_OK;
            }
            response["TTS_Status"] = static_cast<uint32_t>(status);
            returnResponse(status == Exchange::ITextToSpeech::TTSErrorDetail::TTS_OK);
        }
        return Core::ERROR_NONE;
    }

      uint32_t TextToSpeech::SetDeviceConfiguration(const JsonObject& parameters, JsonObject& response)
    {
        if(_tts) {
            Exchange::ITextToSpeech::TTSErrorDetail status = Exchange::ITextToSpeech::TTSErrorDetail::TTS_FAIL;
            Exchange::ITextToSpeech::DeviceConfiguration config;
            config.ttsEndPoint = GET_STR(parameters, "ttsendpoint", "");
            config.ttsEndPointSecured = GET_STR(parameters, "ttsendpointsecured", "");
            config.language = GET_STR(parameters, "language", "");        
            #ifndef UNIT_TESTING
            config.voice = ""; //ignore voice from app           
            #else
            config.voice = GET_STR(parameters, "voice", "");
            #endif
            
            std::string proxyRate;
            std::string proxyPitch;
            std::string proxyVolume = GET_STR(parameters, "volume", "-1.0");
            if(!InputValidation::Instance().validate("double_str", proxyVolume))
                goto config_failure;
            config.volume = std::stod(proxyVolume);

            proxyRate = GET_STR(parameters, "rate", "-1.0");
            if(!InputValidation::Instance().validate("double_str", proxyRate))
                goto config_failure;
            config.rate = std::stod(proxyRate);

            proxyPitch = GET_STR(parameters, "pitch", "-1.0");
            if(!InputValidation::Instance().validate("double_str", proxyPitch))
                goto config_failure;
            config.pitch = std::stod(proxyPitch);
			
	    if(parameters.HasLabel("primvolduckpercent")) {
                std::string primVolDuckProxy = GET_STR(parameters, "primvolduckpercent", "-1");
                if(!InputValidation::Instance().validate("primvolduckpercent", primVolDuckProxy))
                    goto config_failure;

                int8_t primVolDuck = (int8_t) std::stoi(primVolDuckProxy);
                if(Core::ERROR_NONE != _tts->SetPrimaryVolDuck(primVolDuck))
                    goto config_failure;
            }
			
	    if(parameters.HasLabel("providerconfig")) {
		const std::string providerConfig = GET_STR(parameters,"providerconfig","");
		if (providerConfig.empty())
                    goto config_failure;
		if(Core::ERROR_NONE != _tts->SetProviderConfiguration(providerConfig))
                    goto config_failure;
				
	    }

            if(_tts->SetDeviceConfiguration(config) == Core::ERROR_NONE) {
                status = Exchange::ITextToSpeech::TTSErrorDetail::TTS_OK;
            }
            config_failure:
                response["TTS_Status"] = static_cast<uint32_t>(status);
                returnResponse(status == Exchange::ITextToSpeech::TTSErrorDetail::TTS_OK);
        }
        return Core::ERROR_NONE;
    }

    uint32_t TextToSpeech::GetVoices(const JsonObject& parameters,
                                 JsonObject& response)
    {
        if (_tts) {

            CHECK_TTS_PARAMETER_RETURN_ON_FAIL("language");

            Exchange::ITextToSpeech::IVoiceInfoIterator* voices = nullptr;

            auto status =
                _tts->GetVoices(parameters["language"].String(), voices);

            if ((voices == nullptr) || (status != Core::ERROR_NONE)) {

                response["TTS_Status"] = static_cast<uint32_t> (TTS::TTS_FAIL);
                response["message"] = "Failed to get voices";
                if (voices) {
                    voices->Release();
                } 
                returnResponse(false);
            }
            JsonArray arr;
            Exchange::ITextToSpeech::VoiceInfo voiceInfo;

            while (voices->Next(voiceInfo) == true) {
                JsonObject voice;
                voice["name"] = voiceInfo.name;
                voice["language"] = voiceInfo.language;
                voice["default"] = voiceInfo.isDefault;
                arr.Add(voice);
            }
            response["voices"] = arr;
            response["TTS_Status"] = static_cast<uint32_t> (TTS::TTS_OK);

            voices->Release();

            returnResponse(true);
        }
        return Core::ERROR_NONE;
    }

    uint32_t TextToSpeech::IsEnabled(const JsonObject& parameters ,JsonObject& response)
    {
        if(_tts) {
             bool isenabled = false;
             static_cast<const WPEFramework::Exchange::ITextToSpeech*>(_tts)->Enable(isenabled);
             response["isenabled"] = isenabled;
             response["TTS_Status"] = static_cast<uint32_t>(TTS::TTS_OK);
             returnResponse(true);
        }
        return Core::ERROR_NONE;
    }

    uint32_t TextToSpeech::Speak(const JsonObject& parameters, JsonObject& response)
    {
        CHECK_TTS_PARAMETER_RETURN_ON_FAIL("text");
        if(_tts) {
            uint32_t speechid;
            Exchange::ITextToSpeech::TTSErrorDetail status;
            _tts->Speak(parameters["callsign"].String(),parameters["text"].String(),speechid,status);
            response["speechid"] = (int) speechid;
            response["TTS_Status"] = static_cast<uint32_t>(status);
            returnResponse(status ==  Exchange::ITextToSpeech::TTSErrorDetail::TTS_OK);
        }
        return Core::ERROR_NONE;
    }

    uint32_t TextToSpeech::SpeakWithUtterance(const JsonObject& parameters, JsonObject& response)
    {
        CHECK_TTS_PARAMETER_RETURN_ON_FAIL("text");
        if(_tts) {
            uint32_t speechid= 0;
            Exchange::ITextToSpeech::TTSErrorDetail status = Exchange::ITextToSpeech::TTSErrorDetail::TTS_FAIL;
            // speechContext is optional
            JsonObject speechContext;
            Exchange::ITextToSpeech::SpeechUtterance utterance;
            if (parameters.HasLabel("speechContext")) {
                speechContext = parameters["speechContext"].Object();
            }
            else
            {
                _tts->Speak(parameters["callsign"].String(),parameters["text"].String(),speechid,status);
                response["speechid"] = (int) speechid;
                response["TTS_Status"] = static_cast<uint32_t>(status);
                returnResponse(status ==  Exchange::ITextToSpeech::TTSErrorDetail::TTS_OK);
            }
            utterance.language = GET_STR(speechContext, "language", "");               
            utterance.voice = GET_STR(speechContext, "voice", "");

            std::string proxyPitch;
            std::string proxyRate;
            std::string proxyVolume = GET_STR(speechContext, "volume", "-1.0");
            if(!InputValidation::Instance().validate("double_str", proxyVolume)){
                status = Exchange::ITextToSpeech::TTSErrorDetail::TTS_INVALID_CONFIGURATION;
                goto config_failure;
            }
            try{
                utterance.volume = std::stod(proxyVolume);
            } catch (...) {
                TTSLOG_ERROR("Failed to convert volume to double: %s", proxyVolume.c_str());
                status = Exchange::ITextToSpeech::TTSErrorDetail::TTS_INVALID_CONFIGURATION;
                goto config_failure;
            }

            proxyRate = GET_STR(speechContext, "rate", "-1.0");
            if(!InputValidation::Instance().validate("double_str", proxyRate)){
                status = Exchange::ITextToSpeech::TTSErrorDetail::TTS_INVALID_CONFIGURATION;
                goto config_failure;
            }
            try{
                utterance.rate = std::stod(proxyRate);
            } catch (...) {
                TTSLOG_ERROR("Failed to convert rate to double: %s", proxyRate.c_str());
                status = Exchange::ITextToSpeech::TTSErrorDetail::TTS_INVALID_CONFIGURATION;
                goto config_failure;
            }

            proxyPitch = GET_STR(speechContext, "pitch", "-1.0");
            if(!InputValidation::Instance().validate("double_str", proxyPitch)){
                status = Exchange::ITextToSpeech::TTSErrorDetail::TTS_INVALID_CONFIGURATION;
                goto config_failure;
            }
            try{
                utterance.pitch = std::stod(proxyPitch);
            } catch (...) {
                TTSLOG_ERROR("Failed to convert pitch to double: %s", proxyPitch.c_str());
                status = Exchange::ITextToSpeech::TTSErrorDetail::TTS_INVALID_CONFIGURATION;
                goto config_failure;
            }
            
            _tts->SpeakWithUtterance(parameters["callsign"].String(), utterance, parameters["text"].String(), speechid, status) ;
            response["speechid"] = (int) speechid;
            config_failure:
                response["TTS_Status"] = static_cast<uint32_t>(status);
                returnResponse(status ==  Exchange::ITextToSpeech::TTSErrorDetail::TTS_OK);
        }
        return Core::ERROR_NONE;
    }

    uint32_t TextToSpeech::Cancel(const JsonObject& parameters, JsonObject& response)
    {
        CHECK_TTS_PARAMETER_RETURN_ON_FAIL("speechid");
        if(_tts) {
            auto status = _tts->Cancel(parameters["speechid"].Number());
            response["TTS_Status"] = ((status == Core::ERROR_NONE) ? \
                static_cast<uint32_t>(TTS::TTS_OK) : static_cast<uint32_t>(TTS::TTS_FAIL));
            if(status == Core::ERROR_NONE){
                returnResponse(true);
            }
            else {
                returnResponse(false);
            }
        }
        return Core::ERROR_NONE;
    }

    uint32_t TextToSpeech::Pause(const JsonObject& parameters, JsonObject& response)
    {
        CHECK_TTS_PARAMETER_RETURN_ON_FAIL("speechid");
        if(_tts) {
            Exchange::ITextToSpeech::TTSErrorDetail status;
            _tts->Pause(parameters["speechid"].Number(),status);
            response["TTS_Status"] = static_cast<uint32_t>(status);
            returnResponse(status ==  Exchange::ITextToSpeech::TTSErrorDetail::TTS_OK);
        }
        return Core::ERROR_NONE;
    }

    uint32_t TextToSpeech::Resume(const JsonObject& parameters, JsonObject& response)
    {
        CHECK_TTS_PARAMETER_RETURN_ON_FAIL("speechid");
        if(_tts) {
            Exchange::ITextToSpeech::TTSErrorDetail status;
            _tts->Resume(parameters["speechid"].Number(),status);
            response["TTS_Status"] = static_cast<uint32_t>(status);
            returnResponse(status == Exchange::ITextToSpeech::TTSErrorDetail::TTS_OK);
        }
        return Core::ERROR_NONE;
    }

    uint32_t TextToSpeech::IsSpeaking(const JsonObject& parameters, JsonObject& response)
    {
        if(_tts) {
            bool isspeaking = false;
            Exchange::ITextToSpeech::SpeechState state;
            auto status = _tts->GetSpeechState(parameters["speechid"].Number(),state);

            if(state == Exchange::ITextToSpeech::SpeechState::SPEECH_IN_PROGRESS)
               isspeaking = true;

            response["speaking"] = isspeaking;
            response["TTS_Status"] = ((status == Core::ERROR_NONE) ? \
                static_cast<uint32_t>(TTS::TTS_OK) : static_cast<uint32_t>(TTS::TTS_FAIL));
            if(status == Core::ERROR_NONE){
                returnResponse(true);
            }
            else{
                returnResponse(false);
            }
        }
        return Core::ERROR_NONE;
    }

    uint32_t TextToSpeech::GetSpeechState(const JsonObject& parameters, JsonObject& response)
    {
        if(_tts) {
            Exchange::ITextToSpeech::SpeechState state;
            auto status = _tts->GetSpeechState(parameters["speechid"].Number(),state);
            response["speechstate"] = (int) state;
            response["TTS_Status"] = ((status == Core::ERROR_NONE) ? \
                static_cast<uint32_t>(TTS::TTS_OK) : static_cast<uint32_t>(TTS::TTS_FAIL));
            if(status == Core::ERROR_NONE){
                returnResponse(true);
            }
            else{   
                returnResponse(false);
            }
        }
        return Core::ERROR_NONE;
    }

    uint32_t TextToSpeech::getapiversion(const JsonObject& parameters, JsonObject& response)
    {
        UNUSED(parameters);

        response["version"] = ITEXTTOSPEECH_VERSION;

        returnResponse(true);
    }

} // namespace Plugin
} // namespace WPEFramework
