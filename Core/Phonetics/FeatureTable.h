#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace phonetics
		{
			// panphon's articulatory feature table (24 features, values +1 / -1 / 0), looked up
			// exactly as the scoring calibration did (panphon 0.22.2, FeatureTable('spe+')):
			//   1. NFD-normalize the phone; tone digits ¹²³⁴⁵ become tone letters ˩˨˧˦˥,
			//   2. split it into the longest known segments, skipping characters that start
			//      none ("<s>" -> "s"),
			//   3. the phone's vector is the FIRST segment's ("tʃ" is one segment; "ɔːɹ" is two,
			//      and only "ɔː" counts).
			class CFeatureTable
			{
			public:
				static const size_t FeatureCount = 24;
				typedef std::array<int8_t, FeatureCount> TFeatures;

				// The table is built once and shared (thread-safe).
				static std::shared_ptr<const CFeatureTable> Get();

				// false when no known segment is in 'phone' (the scorer then counts cost 1).
				bool Lookup(const std::string& phone, TFeatures& features) const;

				// Share of features that differ: 0 for the same string, 1 when either phone is
				// unknown. The substitution cost of the alignment.
				double Distance(const std::string& a, const std::string& b) const;

				// panphon's segmentation of a phone string (NFD), for diagnostics and tests.
				std::vector<std::string> Segments(const std::string& phone) const;

				static std::string Nfd(const std::string& utf8);   // Unicode canonical decomposition
				static const char* const* FeatureNames();          // the 24 names, in order

			private:
				CFeatureTable();

			private:
				std::unordered_map<std::string, TFeatures> m_segments;   // NFD UTF-8 -> features
			};

			typedef std::shared_ptr<const CFeatureTable> CFeatureTablePtr;
		}
	}
}
