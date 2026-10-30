#pragma once

#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace phonetics
		{
			// IPA strings -> comparable phone tokens, exactly as the scoring calibration was
			// made: both the reference (espeak) and the recognizer output go through
			// TokenizeIpa and NormalizePhones, so the two sequences line up token by token.

			// "h ə l oʊ" -> {"h","ə","l","oʊ"}: whitespace-separated tokens. A string without
			// any space is split into code points instead, so a one-phone word like "oʊ"
			// becomes {"o","ʊ"} - a quirk of the calibrated pipeline, kept on purpose.
			std::vector<std::string> TokenizeIpa(const std::string& ipa);

			// Strips suprasegmental marks the two sides use differently (length ː ˑ,
			// aspiration ʰ, stress ˈ ˌ, syllabic, non-syllabic, tie bars, glottal ˀ) and
			// folds notation variants of one sound (ɹ ɾ ɻ -> r, æ ɐ -> a, ᵻ ɨ -> ɪ, ɚ ɝ -> ə,
			// oʊ əʊ -> o). Tokens left empty are dropped.
			std::vector<std::string> NormalizePhones(const std::vector<std::string>& tokens);

			// The recognizer's phones (CTC tokens) the way the scorer compares them: joined
			// with spaces, tokenized and normalized.
			std::vector<std::string> NormalizeRecognized(const std::vector<std::string>& tokens);

			// UTF-8 helpers shared by the phonemizer.
			bool IsUnicodeSpace(char32_t c);                               // Python str.isspace()
			std::vector<std::string> SplitOnWhitespace(const std::string& text);   // Python str.split()
			std::string StripWhitespace(const std::string& text);         // Python str.strip()
		}
	}
}
