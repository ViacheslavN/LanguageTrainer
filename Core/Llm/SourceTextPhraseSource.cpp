#include "SourceTextPhraseSource.h"

#include "Core/Common/Text.h"

#include <mutex>

namespace LanguageTrainer
{
	namespace core
	{
		namespace llm
		{
			namespace
			{
				class CSourceTextPhraseSource final : public IPhraseSource
				{
				public:
					std::string GetName() const override { return "source text"; }

					std::string NextPhrase(const SPhraseRequest& request, const common::ICancelToken* /*cancel*/) override
					{
						const std::vector<std::string> sentences = common::SplitSentences(request.sourceText);
						if (sentences.empty())
							return std::string();

						std::lock_guard<std::mutex> lock(m_mutex);
						// The reference hashes text.strip(); comparing the stripped text is the same test.
						const std::string text = common::StripText(request.sourceText);
						if (!m_started || text != m_text)
						{
							m_started = true;
							m_text = text;
							m_next = 0;
						}
						const std::string phrase = sentences[m_next % sentences.size()];
						m_next = (m_next + 1) % sentences.size();
						return phrase;
					}

					void Reset() override
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						m_started = false;
						m_text.clear();
						m_next = 0;
					}

				private:
					std::mutex m_mutex;
					bool m_started = false;
					std::string m_text;
					size_t m_next = 0;
				};
			}

			IPhraseSourcePtr CreateSourceTextPhraseSource()
			{
				return std::make_shared<CSourceTextPhraseSource>();
			}
		}
	}
}
