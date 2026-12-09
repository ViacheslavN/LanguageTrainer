#include "BuiltinLanguages.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace app
		{
			namespace
			{
				common::SLanguageProfilePtr English(bool british)
				{
					auto language = std::make_shared<common::SLanguageProfile>();
					language->id = british ? "en-british" : "en-american";
					language->languageCode = "en";
					language->displayName = british ? "English (British)" : "English (American)";
					language->espeakVoice = british ? "en-gb" : "en-us";
					language->ttsVoice = british ? "bf_emma" : "af_heart";
					language->ttsBackend = "kokoro";
					language->translationCode = "eng_Latn";
					language->calibrationFile = "calibration_en.json";
					language->calibrated = true;
					return language;
				}

				class CBuiltinLanguageRegistry final : public common::ILanguageRegistry
				{
				public:
					CBuiltinLanguageRegistry()
						: m_languages{ English(false), English(true) }
					{
					}

					std::vector<common::SLanguageProfilePtr> GetLanguages() const override { return m_languages; }

					common::SLanguageProfilePtr FindLanguage(const std::string& id) const override
					{
						for (const common::SLanguageProfilePtr& language : m_languages)
						{
							if (language->id == id)
								return language;
						}
						return nullptr;
					}

					common::SLanguageProfilePtr GetDefaultLanguage() const override { return m_languages.front(); }

				private:
					std::vector<common::SLanguageProfilePtr> m_languages;
				};
			}

			common::ILanguageRegistryPtr CreateBuiltinLanguageRegistry()
			{
				return std::make_shared<CBuiltinLanguageRegistry>();
			}

			std::string GetSpeechToTextModelId(const common::SLanguageProfile& language)
			{
				if (language.languageCode == "en")
					return "whisper-base-en";
				return std::string();
			}

			std::string GetSpeechToTextModelFile(const std::string& modelId)
			{
				if (modelId == "whisper-base-en")
					return "ggml-base.en.bin";
				return std::string();
			}

			std::string GetSynthesizerModelId(const common::SLanguageProfile& language)
			{
				if (language.ttsBackend == "kokoro" && language.languageCode == "en")
					return "kokoro-en";
				return std::string();
			}
		}
	}
}
