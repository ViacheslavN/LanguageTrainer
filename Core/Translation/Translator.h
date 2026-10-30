#pragma once

#include "Core/Common/Cancel.h"
#include "Core/Common/Progress.h"

#include <memory>
#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace translation
		{
			// Offline translation of the practice phrase into the user's language
			// (reference: NLLB-200 distilled 600M; here CTranslate2). Language codes are
			// FLORES-200 ("eng_Latn", "rus_Cyrl", "ces_Latn"), SLanguageProfile::translationCode.
			// Blocking; worker thread. One call at a time per instance.
			class ITranslator
			{
			public:
				virtual ~ITranslator() = default;

				virtual std::string GetModelName() const = 0;
				virtual bool IsLanguageSupported(const std::string& code) const = 0;

				// Returns an empty string when cancelled. Throws CommonLib::CExcBase.
				virtual std::string Translate(const std::string& text, const std::string& sourceCode,
					const std::string& targetCode, const common::ICancelToken* cancel) = 0;
			};

			typedef std::shared_ptr<ITranslator> ITranslatorPtr;

			class ITranslatorFactory
			{
			public:
				virtual ~ITranslatorFactory() = default;

				// Loads the model lazily on first use or now (seconds). Throws CommonLib::CExcBase.
				virtual ITranslatorPtr CreateTranslator(const std::string& modelPath, common::IProgressListener* progress) = 0;
			};

			typedef std::shared_ptr<ITranslatorFactory> ITranslatorFactoryPtr;
		}
	}
}
