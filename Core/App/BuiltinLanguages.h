#pragma once

#include "Core/Common/Language.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace app
		{
			// The languages compiled into the app: English, American (the default) and British.
			// Data files under <resourceDir>/languages will replace this list.
			common::ILanguageRegistryPtr CreateBuiltinLanguageRegistry();

			// The catalogue id of the synthesizer model a language speaks with ("kokoro-en");
			// empty when its backend has no model in the catalogue.
			std::string GetSynthesizerModelId(const common::SLanguageProfile& language);

			// The catalogue id of the speech-to-text model that understands a language
			// ("whisper-base-en"), and its file inside the model's folder; empty when the
			// catalogue has none for the language yet.
			std::string GetSpeechToTextModelId(const common::SLanguageProfile& language);
			std::string GetSpeechToTextModelFile(const std::string& modelId);

			// The catalogue id of the language model that writes feedback, and its file inside
			// the model's folder.
			const char* const LanguageModelId = "qwen3-4b";
			const char* const LanguageModelFile = "Qwen3-4B-Q4_K_M.gguf";

			// The catalogue id of the speech recognizer all languages share.
			const char* const RecognizerModelId = "wav2vec2-phoneme";
		}
	}
}
