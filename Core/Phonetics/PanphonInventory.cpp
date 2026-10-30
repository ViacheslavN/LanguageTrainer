#include "PhoneInventory.h"

#include "FeatureTable.h"
#include "IpaText.h"

#include <unordered_map>

namespace LanguageTrainer
{
	namespace core
	{
		namespace phonetics
		{
			namespace
			{
				// Example words for the "work on" hints, keyed by the normalized phone (length
				// and stress marks stripped, r/a/ɪ/ə/o folded - see NormalizePhones).
				const std::unordered_map<std::string, std::string>& EnglishExamples()
				{
					static const std::unordered_map<std::string, std::string> examples = {
						{ "p", "pen" }, { "b", "bad" }, { "t", "tea" }, { "d", "did" }, { "k", "cat" }, { "ɡ", "get" },
						{ "f", "fall" }, { "v", "van" }, { "θ", "think" }, { "ð", "this" }, { "s", "see" }, { "z", "zoo" },
						{ "ʃ", "she" }, { "ʒ", "vision" }, { "h", "hat" }, { "tʃ", "chair" }, { "dʒ", "jump" },
						{ "m", "man" }, { "n", "no" }, { "ŋ", "sing" }, { "l", "leg" }, { "r", "red" }, { "j", "yes" },
						{ "w", "wet" }, { "ʔ", "uh-oh" }, { "i", "see" }, { "ɪ", "sit" }, { "ɛ", "bed" }, { "a", "cat" },
						{ "ɑ", "father" }, { "ɒ", "lot" }, { "ɔ", "law" }, { "ʊ", "put" }, { "u", "food" }, { "ʌ", "cup" },
						{ "ə", "about" }, { "ɜ", "bird" }, { "e", "bed" }, { "o", "go" }, { "eɪ", "day" }, { "aɪ", "my" },
						{ "ɔɪ", "boy" }, { "aʊ", "now" }, { "ɪə", "near" }, { "ɛə", "hair" }, { "ʊə", "tour" }
					};
					return examples;
				}

				class CPanphonInventory : public IPhoneInventory
				{
				public:
					CPanphonInventory()
						: m_table(CFeatureTable::Get())
					{
					}

					std::vector<std::string> Tokenize(const std::string& ipa) const override
					{
						return TokenizeIpa(ipa);
					}

					std::vector<std::string> Normalize(const std::vector<std::string>& phones) const override
					{
						return NormalizePhones(phones);
					}

					bool IsKnown(const std::string& phone) const override
					{
						CFeatureTable::TFeatures features;
						return m_table->Lookup(phone, features);
					}

					double Distance(const std::string& a, const std::string& b) const override
					{
						return m_table->Distance(a, b);
					}

					std::string ExampleWord(const std::string& phone, const std::string& languageCode) const override
					{
						if (languageCode.rfind("en", 0) != 0)
							return std::string();
						const auto& examples = EnglishExamples();
						const auto found = examples.find(phone);
						return found != examples.end() ? found->second : std::string();
					}

				private:
					CFeatureTablePtr m_table;
				};
			}

			IPhoneInventoryPtr CreatePanphonInventory()
			{
				return std::make_shared<CPanphonInventory>();
			}
		}
	}
}
