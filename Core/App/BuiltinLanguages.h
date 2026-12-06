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

			// The catalogue id of the speech recognizer all languages share.
			const char* const RecognizerModelId = "wav2vec2-phoneme";
		}
	}
}
