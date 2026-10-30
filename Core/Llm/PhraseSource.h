#pragma once

#include "Core/Common/Cancel.h"
#include "Core/Common/Language.h"

#include <cstdint>
#include <memory>
#include <string>

namespace LanguageTrainer
{
	namespace core
	{
		namespace llm
		{
			enum class EPhraseLength
			{
				Full,       // one complete sentence
				Fragment    // a 2-4 word fragment
			};

			struct SPhraseRequest
			{
				common::SLanguageProfilePtr language;
				uint32_t level = 3;            // index into language->levels (0..5)
				EPhraseLength length = EPhraseLength::Full;
				std::string sourceText;        // the practice text the phrase is derived from
			};

			// Where the next practice phrase comes from (reference: LLMManager, or the source
			// text's own sentences in order when the LLM is off). Blocking; worker thread.
			class IPhraseSource
			{
			public:
				virtual ~IPhraseSource() = default;

				virtual std::string GetName() const = 0;

				// Returns an empty string when cancelled or when the source is exhausted.
				// Throws CommonLib::CExcBase.
				virtual std::string NextPhrase(const SPhraseRequest& request, const common::ICancelToken* cancel) = 0;

				// Start over (new source text, new session).
				virtual void Reset() = 0;
			};

			typedef std::shared_ptr<IPhraseSource> IPhraseSourcePtr;
		}
	}
}
