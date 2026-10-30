#pragma once

#include <memory>
#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace phonetics
		{
			// IPA tokens and articulatory features (panphon's feature table).
			// Both the reference (espeak) and the recognizer output pass through the same
			// Tokenize/Normalize, so the two sequences are comparable token by token.
			class IPhoneInventory
			{
			public:
				virtual ~IPhoneInventory() = default;

				// "ðə kæt" -> {"ð","ə","k","æ","t"}: multi-character phones (affricates,
				// diphthongs, length marks) stay one token; spaces and stress marks are dropped.
				virtual std::vector<std::string> Tokenize(const std::string& ipa) const = 0;

				// Folds variants the scorer must not punish (e.g. r-colouring spellings,
				// espeak vs recognizer notation for the same sound).
				virtual std::vector<std::string> Normalize(const std::vector<std::string>& phones) const = 0;

				virtual bool IsKnown(const std::string& phone) const = 0;

				// Substitution cost: share of articulatory features that differ (k / 24), 0 = same
				// string, 1 = unknown phone. Double, like the reference, so sums match bit for bit.
				virtual double Distance(const std::string& a, const std::string& b) const = 0;

				// An example word for the "work on" hints ("θ" -> "think"); empty if none.
				virtual std::string ExampleWord(const std::string& phone, const std::string& languageCode) const = 0;
			};

			typedef std::shared_ptr<const IPhoneInventory> IPhoneInventoryPtr;

			// The inventory the scoring was calibrated with: TokenizeIpa / NormalizePhones and
			// panphon 0.22.2 features (CFeatureTable). Thread-safe; cheap to create.
			IPhoneInventoryPtr CreatePanphonInventory();
		}
	}
}
