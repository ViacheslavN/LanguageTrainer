#include "AppSettings.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>

namespace LanguageTrainer
{
	namespace core
	{
		namespace app
		{
			namespace
			{
				namespace fs = std::filesystem;
				using nlohmann::json;

				const int SettingsVersion = 1;

				const char* ProviderName(asr::EExecutionProvider provider)
				{
					switch (provider)
					{
					case asr::EExecutionProvider::Cpu: return "cpu";
					case asr::EExecutionProvider::Cuda: return "cuda";
					case asr::EExecutionProvider::DirectML: return "directml";
					case asr::EExecutionProvider::CoreML: return "coreml";
					}
					return "cpu";
				}

				asr::EExecutionProvider ProviderOf(const std::string& name)
				{
					if (name == "cuda")
						return asr::EExecutionProvider::Cuda;
					if (name == "directml")
						return asr::EExecutionProvider::DirectML;
					if (name == "coreml")
						return asr::EExecutionProvider::CoreML;
					return asr::EExecutionProvider::Cpu;
				}

				// Typed reads that keep the default when the key is missing or of another type.
				void Read(const json& object, const char* key, std::string& value)
				{
					const auto found = object.find(key);
					if (found != object.end() && found->is_string())
						value = found->get<std::string>();
				}

				void Read(const json& object, const char* key, bool& value)
				{
					const auto found = object.find(key);
					if (found != object.end() && found->is_boolean())
						value = found->get<bool>();
				}

				void Read(const json& object, const char* key, uint32_t& value)
				{
					const auto found = object.find(key);
					if (found != object.end() && found->is_number_unsigned() && found->get<uint64_t>() <= UINT32_MAX)
						value = found->get<uint32_t>();
				}

				void Read(const json& object, const char* key, double& value)
				{
					const auto found = object.find(key);
					if (found != object.end() && found->is_number())
						value = found->get<double>();
				}

				void Read(const json& object, const char* key, float& value)
				{
					const auto found = object.find(key);
					if (found != object.end() && found->is_number())
						value = found->get<float>();
				}

				const json* Section(const json& object, const char* key)
				{
					const auto found = object.find(key);
					return found != object.end() && found->is_object() ? &*found : nullptr;
				}

				enum { DictationStyle = 2 };   // see FromJson

				// Keeps 'candidate' when it is valid, else the default.
				template <typename T>
				T ValidOrDefault(const T& candidate)
				{
					try
					{
						Validate(candidate);
						return candidate;
					}
					catch (const std::exception&)
					{
						return T();
					}
				}

				SAppSettings FromJson(const json& root)
				{
					SAppSettings settings;
					if (const json* audio = Section(root, "audio"))
					{
						SAudioSettings value;
						Read(*audio, "microphone", value.microphoneId);
						Read(*audio, "speaker", value.speakerId);
						if (const json* recorder = Section(*audio, "recorder"))
						{
							Read(*recorder, "silenceThreshold", value.recorder.silenceThreshold);
							Read(*recorder, "silenceTimeoutMs", value.recorder.silenceTimeoutMs);
							Read(*recorder, "maxLengthMs", value.recorder.maxLengthMs);
							// 20 s was the default before the limit became 2 minutes, and files
							// saved then carry it (there was no way to choose it): take the new one
							if (value.recorder.maxLengthMs == 20000)
								value.recorder.maxLengthMs = audio::SRecorderParams().maxLengthMs;
							Read(*recorder, "normalize", value.recorder.normalize);
						}
						// the device ids are kept even when the recorder values are not
						SAudioSettings checked = ValidOrDefault(value);
						checked.microphoneId = value.microphoneId;
						checked.speakerId = value.speakerId;
						settings.audio = checked;
					}
					if (const json* learning = Section(root, "learning"))
					{
						Read(*learning, "language", settings.learning.languageId);
						Read(*learning, "autoPlayPrompt", settings.learning.autoPlayPrompt);
						Read(*learning, "playBackTake", settings.learning.playBackTake);
						std::string retellingCheck;
						Read(*learning, "retellingCheck", retellingCheck);
						if (retellingCheck == "model")
							settings.learning.retellingCheck = retelling::ERetellingCheck::LanguageModel;
						if (const json* dictation = Section(*learning, "dictation"))
						{
							dictation::SDictationOptions value;
							std::string pause;
							// The way of dictating changed (style 2: a few words said once, a long
							// pause): values saved for the earlier way would bring it back.
							uint32_t style = 0;
							Read(*dictation, "style", style);
							Read(*dictation, "speed", value.speed);
							if (style == DictationStyle)
							{
								Read(*dictation, "dictationSpeed", value.dictationSpeed);
								Read(*dictation, "repeats", value.repeats);
								Read(*dictation, "pause", pause);
								dictation::ParsePause(pause, value.pause);
								Read(*dictation, "wordPause", value.wordPause);
								Read(*dictation, "speakPunctuation", value.speakPunctuation);
								Read(*dictation, "partWords", value.partWords);
								Read(*dictation, "sentenceFirst", value.sentenceFirst);
							}
							try
							{
								dictation::Validate(value);
								settings.learning.dictation = value;
							}
							catch (const std::exception&)
							{
							}
						}
						if (const json* languages = Section(*learning, "languages"))
						{
							for (auto it = languages->begin(); it != languages->end(); ++it)
							{
								if (!it.value().is_object())
									continue;
								SLanguageSettings value;
								Read(it.value(), "voice", value.voice);
								Read(it.value(), "randomVoice", value.randomVoice);
								Read(it.value(), "promptSpeed", value.promptSpeed);
								Read(it.value(), "level", value.level);
								Read(it.value(), "translationTarget", value.translationTarget);
								settings.learning.languages[it.key()] = ValidOrDefault(value);
							}
						}
					}
					if (const json* models = Section(root, "models"))
					{
						SModelSettings value;
						Read(*models, "root", value.root);
						std::string provider;
						Read(*models, "provider", provider);
						value.provider = ProviderOf(provider);
						Read(*models, "threads", value.threads);
						Read(*models, "gpu", value.gpu);
						Read(*models, "python", value.python);
						Read(*models, "seedDir", value.seedDir);
						settings.models = ValidOrDefault(value);
					}
					return settings;
				}

				json ToJson(const SAppSettings& settings)
				{
					json languages = json::object();
					for (const auto& item : settings.learning.languages)
					{
						languages[item.first] = {
							{ "voice", item.second.voice },
							{ "randomVoice", item.second.randomVoice },
							{ "promptSpeed", item.second.promptSpeed },
							{ "level", item.second.level },
							{ "translationTarget", item.second.translationTarget },
						};
					}
					return {
						{ "version", SettingsVersion },
						{ "audio", {
							{ "microphone", settings.audio.microphoneId },
							{ "speaker", settings.audio.speakerId },
							{ "recorder", {
								{ "silenceThreshold", settings.audio.recorder.silenceThreshold },
								{ "silenceTimeoutMs", settings.audio.recorder.silenceTimeoutMs },
								{ "maxLengthMs", settings.audio.recorder.maxLengthMs },
								{ "normalize", settings.audio.recorder.normalize },
							} },
						} },
						{ "learning", {
							{ "language", settings.learning.languageId },
							{ "autoPlayPrompt", settings.learning.autoPlayPrompt },
							{ "playBackTake", settings.learning.playBackTake },
							{ "retellingCheck", settings.learning.retellingCheck == retelling::ERetellingCheck::LanguageModel ? "model" : "keywords" },
							{ "dictation", {
								{ "style", uint32_t(DictationStyle) },
								{ "speed", settings.learning.dictation.speed },
								{ "dictationSpeed", settings.learning.dictation.dictationSpeed },
								{ "repeats", settings.learning.dictation.repeats },
								{ "pause", dictation::ToString(settings.learning.dictation.pause) },
								{ "wordPause", settings.learning.dictation.wordPause },
								{ "speakPunctuation", settings.learning.dictation.speakPunctuation },
								{ "partWords", settings.learning.dictation.partWords },
								{ "sentenceFirst", settings.learning.dictation.sentenceFirst },
							} },
							{ "languages", languages },
						} },
						{ "models", {
							{ "root", settings.models.root },
							{ "provider", ProviderName(settings.models.provider) },
							{ "threads", settings.models.threads },
							{ "gpu", settings.models.gpu },
							{ "python", settings.models.python },
							{ "seedDir", settings.models.seedDir },
						} },
					};
				}
			}

			void Validate(const SAudioSettings& settings)
			{
				const audio::SRecorderParams& recorder = settings.recorder;
				if (!(recorder.silenceThreshold >= 0.0f && recorder.silenceThreshold < 1.0f))
					throw CommonLib::CExcBase("Settings: the silence threshold {0} is not in 0..1", recorder.silenceThreshold);
				if (recorder.silenceTimeoutMs < 300 || recorder.silenceTimeoutMs > 60000)
					throw CommonLib::CExcBase("Settings: the silence timeout {0} ms is not in 300..60000", recorder.silenceTimeoutMs);
				if (recorder.maxLengthMs < 1000 || recorder.maxLengthMs > 600000)
					throw CommonLib::CExcBase("Settings: the longest take {0} ms is not in 1000..600000", recorder.maxLengthMs);
			}

			void Validate(const SLanguageSettings& settings)
			{
				if (!(settings.promptSpeed >= 0.5 && settings.promptSpeed <= 2.0))
					throw CommonLib::CExcBase("Settings: the prompt speed {0} is not in 0.5..2", settings.promptSpeed);
				if (settings.level > 5)
					throw CommonLib::CExcBase("Settings: the level {0} is not in 0..5", settings.level);
			}

			void Validate(const SModelSettings& settings)
			{
				if (settings.threads > 256)
					throw CommonLib::CExcBase("Settings: {0} threads is not in 0..256", settings.threads);
			}

			SAppSettings LoadSettings(const std::string& settingsFile, std::string& problem)
			{
				problem.clear();
				const fs::path path = fs::u8path(settingsFile);
				std::error_code ec;
				if (settingsFile.empty() || !fs::exists(path, ec))
					return SAppSettings();
				try
				{
					std::ifstream file(path, std::ios::binary);
					if (!file)
						throw std::runtime_error("the file cannot be opened");
					const json root = json::parse(file);
					if (!root.is_object())
						throw std::runtime_error("it is not a JSON object");
					return FromJson(root);
				}
				catch (const std::exception& exc)
				{
					problem = "The settings file '" + settingsFile + "' could not be read (" + exc.what() + "); the defaults are used.";
					return SAppSettings();
				}
			}

			void SaveSettings(const std::string& settingsFile, const SAppSettings& settings)
			{
				const fs::path path = fs::u8path(settingsFile);
				fs::path temporary = path;
				temporary += ".tmp";
				try
				{
					if (path.has_parent_path())
						fs::create_directories(path.parent_path());
					{
						std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
						file << ToJson(settings).dump(1, '\t') << '\n';
						file.flush();
						if (!file)
							throw std::runtime_error("writing failed");
					}
					fs::rename(temporary, path);   // replaces the old file in one step
				}
				catch (const std::exception& exc)
				{
					std::error_code ec;
					fs::remove(temporary, ec);
					throw CommonLib::CExcBase("Settings: cannot save '{0}': {1}", settingsFile, std::string(exc.what()));
				}
			}
		}
	}
}
