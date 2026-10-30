// Checks the C++ scorer against the reference Python scorer, number for number (==, not
// a tolerance): the panphon feature lookup and distances (golden_features.json) and full
// results for generated attempts under several calibrations (golden_scoring.json).
//
//   ScoringParityTest [folder with the golden files]   (default: next to the executable)
//
// The golden files are made by make_golden.py in this folder.

#include "Core/Phonetics/FeatureTable.h"
#include "Core/Phonetics/IpaText.h"
#include "Core/Phonetics/PhoneInventory.h"
#include "Core/Scoring/PronunciationScorer.h"

#include "CommonLib/CommonLib.h"

#include "nlohmann/json.hpp"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

using namespace LanguageTrainer::core;

namespace
{
	size_t g_failures = 0;
	size_t g_printed = 0;

	void Fail(const std::string& what)
	{
		++g_failures;
		if (++g_printed <= 40)
			std::printf("FAIL %s\n", what.c_str());
	}

	std::string Join(const std::vector<std::string>& items, const char* separator = " ")
	{
		std::string text;
		for (size_t i = 0; i < items.size(); ++i)
			text += (i == 0 ? "" : separator) + items[i];
		return text;
	}

	std::string Fixed(double value, int digits)
	{
		char text[64];
		std::snprintf(text, sizeof(text), "%.*f", digits, value);
		return text;
	}

	nlohmann::json Load(const std::filesystem::path& path)
	{
		std::ifstream stream(path, std::ios::binary);
		if (!stream)
			throw std::runtime_error("cannot open " + path.u8string());
		return nlohmann::json::parse(stream);
	}

	std::filesystem::path ExecutableDirectory(const char* argv0)
	{
#ifdef _WIN32
		(void)argv0;
		wchar_t path[MAX_PATH * 4] = {};
		::GetModuleFileNameW(nullptr, path, DWORD(sizeof(path) / sizeof(path[0])));
		return std::filesystem::path(path).parent_path();
#else
		std::error_code ec;
		const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", ec);
		return ec ? std::filesystem::absolute(argv0).parent_path() : self.parent_path();
#endif
	}

	void CheckFeatures(const nlohmann::json& golden)
	{
		const auto table = phonetics::CFeatureTable::Get();
		size_t phones = 0;
		for (const nlohmann::json& entry : golden["phones"])
		{
			++phones;
			const std::string phone = entry["phone"].get<std::string>();
			const std::vector<std::string> want = entry["segments"].get<std::vector<std::string>>();
			const std::vector<std::string> got = table->Segments(phone);
			if (got != want)
				Fail("segments of \"" + phone + "\": [" + Join(got) + "], expected [" + Join(want) + "]");

			phonetics::CFeatureTable::TFeatures features;
			const bool known = table->Lookup(phone, features);
			std::string vector;
			for (int8_t value : features)
				vector += value > 0 ? '+' : value < 0 ? '-' : '0';
			if (entry["vector"].is_null() ? known : (!known || vector != entry["vector"].get<std::string>()))
				Fail("vector of \"" + phone + "\": " + (known ? vector : "none"));
		}
		size_t distances = 0;
		for (const nlohmann::json& item : golden["distances"])
		{
			++distances;
			const std::string a = item[0].get<std::string>(), b = item[1].get<std::string>();
			const double want = item[2].get<double>();
			const double got = table->Distance(a, b);
			if (got != want)
				Fail("distance \"" + a + "\" \"" + b + "\": " + Fixed(got, 17) + ", expected " + Fixed(want, 17));
		}
		std::printf("features: %zu phones, %zu distances\n", phones, distances);
	}

	asr::TRecognizedPhones Recognized(const nlohmann::json& tokens, const nlohmann::json& confidences)
	{
		asr::TRecognizedPhones phones;
		for (size_t i = 0; i < tokens.size(); ++i)
		{
			asr::SRecognizedPhone phone;
			phone.ipa = tokens[i].get<std::string>();
			phone.confidence = float(confidences[i].get<double>());
			phones.push_back(phone);
		}
		return phones;
	}

	void Expect(bool ok, size_t index, const std::string& what)
	{
		if (!ok)
			Fail("case " + std::to_string(index) + ": " + what);
	}

	void ExpectNumber(double got, const nlohmann::json& want, size_t index, const char* name)
	{
		const double expected = want.get<double>();
		Expect(got == expected, index, std::string(name) + " " + Fixed(got, 17) + ", expected " + Fixed(expected, 17));
	}

	void CheckScoring(const nlohmann::json& golden)
	{
		scoring::IPronunciationScorerFactoryPtr factory = scoring::CreatePronunciationScorerFactory();
		phonetics::IPhoneInventoryPtr inventory = phonetics::CreatePanphonInventory();

		// One scorer per calibration variant: the calibration file updated with the override.
		std::map<std::string, scoring::IPronunciationScorerPtr> scorers;
		for (auto variant = golden["variants"].begin(); variant != golden["variants"].end(); ++variant)
		{
			nlohmann::json calibration = golden["calibration"];
			for (auto item = variant->begin(); item != variant->end(); ++item)
				calibration[item.key()] = item.value();
			scorers[variant.key()] = factory->CreateScorer(scoring::ParseCalibration(calibration.dump(), variant.key()), inventory);
		}

		// EnglishCalibration() must be the shipped file.
		{
			const scoring::SScoringCalibration file = scoring::ParseCalibration(golden["calibration"].dump(), "calibration");
			const scoring::SScoringCalibration builtIn = scoring::EnglishCalibration();
			const bool same = file.language == builtIn.language && file.phonemeGood == builtIn.phonemeGood
				&& file.bucketCutpoints == builtIn.bucketCutpoints && file.bucketPercent == builtIn.bucketPercent
				&& file.passBucket == builtIn.passBucket && file.weightPhoneme == builtIn.weightPhoneme
				&& file.recallMaxDistance == builtIn.recallMaxDistance && file.badShrinkPhones == builtIn.badShrinkPhones;
			if (!same)
				Fail("EnglishCalibration() differs from calibration_en.json");
		}

		size_t index = 0;
		double totalMs = 0.0;
		for (const nlohmann::json& item : golden["cases"])
		{
			const nlohmann::json& want = item["expected"];
			phonetics::TWordPhonemes words;
			for (const nlohmann::json& word : item["words"])
			{
				phonetics::SWordPhonemes group;
				group.word = word["word"].get<std::string>();
				group.phones = word["phones"].get<std::vector<std::string>>();
				words.push_back(group);
			}
			scoring::SScoreOptions options;
			if (!item["ceiling_tokens"].is_null())
				options.ceilingPhones = Recognized(item["ceiling_tokens"], item["ceiling_confidences"]);

			const auto started = std::chrono::steady_clock::now();
			const scoring::SPronunciationResult r = scorers.at(item["calibration"].get<std::string>())->Score(
				words, Recognized(item["tokens"], item["confidences"]), options);
			totalMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();

			ExpectNumber(r.score, want["score"], index, "score");
			ExpectNumber(r.phonemeScore, want["phoneme_score"], index, "phoneme_score");
			ExpectNumber(r.recall, want["recall"], index, "recall");
			ExpectNumber(r.perPhoneDistance, want["per_phone_distance"], index, "per_phone_distance");
			ExpectNumber(r.badBaseline, want["bad_baseline"], index, "bad_baseline");
			ExpectNumber(r.goodAnchor, want["good_anchor"], index, "good_anchor");
			ExpectNumber(r.displayPercent, want["user_percent"], index, "user_percent");
			ExpectNumber(r.gradeValue, want["grade_value"], index, "grade_value");
			Expect(r.bucket == want["bucket"].get<int32_t>(), index, "bucket " + std::to_string(r.bucket));
			Expect(r.gradeLabel == want["grade"].get<std::string>(), index, "grade " + r.gradeLabel);
			Expect(r.passed == want["passed"].get<bool>(), index, "passed");
			Expect(r.feedback == want["feedback"].get<std::string>(), index, "feedback \"" + r.feedback + "\"");
			Expect(r.wordsWithErrors == want["words_with_errors"].get<std::vector<std::string>>(), index,
				"words with errors [" + Join(r.wordsWithErrors, ", ") + "]");
			Expect(r.expectedPhones == want["expected_phonemes"].get<std::vector<std::string>>(), index, "expected phones");
			Expect(r.heardPhones == want["transcribed_phonemes"].get<std::vector<std::string>>(), index,
				"heard [" + Join(r.heardPhones) + "]");

			const nlohmann::json& tags = want["reference_words"];
			Expect(tags.size() == r.words.size(), index, "word count");
			for (size_t wi = 0; wi < tags.size() && wi < r.words.size(); ++wi)
			{
				Expect(r.words[wi].word == tags[wi]["word"].get<std::string>(), index, "word " + r.words[wi].word);
				Expect(scoring::WordLevelName(r.words[wi].level) == tags[wi]["level"].get<std::string>(), index,
					"level of " + r.words[wi].word + ": " + scoring::WordLevelName(r.words[wi].level));
			}
			size_t bad = 0;
			for (const scoring::SWordScore& word : r.words)
			{
				if (word.level != scoring::EWordLevel::Bad)
					continue;
				if (bad >= want["word_errors"].size())
				{
					Fail("case " + std::to_string(index) + ": extra word error");
					break;
				}
				const nlohmann::json& error = want["word_errors"][bad++];
				Expect(word.expected == error["expected"].get<std::vector<std::string>>(), index, "word error expected");
				Expect(word.heard == error["heard"].get<std::vector<std::string>>(), index,
					"heard of " + word.word + " [" + Join(word.heard) + "]");
				Expect(Fixed(word.distance, 4) == Fixed(error["distance"].get<double>(), 4), index,
					"distance of " + word.word + " " + Fixed(word.distance, 17));
			}
			Expect(bad == want["word_errors"].size(), index, "word error count");

			const nlohmann::json& units = want["recognized_units"];
			Expect(units.size() == r.recognizedUnits.size(), index, "recognized unit count");
			for (size_t i = 0; i < units.size() && i < r.recognizedUnits.size(); ++i)
			{
				Expect(r.recognizedUnits[i].phone == units[i]["unit"].get<std::string>()
					&& r.recognizedUnits[i].correct == units[i]["correct"].get<bool>(), index, "recognized unit " + r.recognizedUnits[i].phone);
			}

			const nlohmann::json& weak = want["weak_phonemes"];
			Expect(weak.size() == r.weakPhones.size(), index, "weak phone count");
			for (size_t i = 0; i < weak.size() && i < r.weakPhones.size(); ++i)
			{
				Expect(r.weakPhones[i].phone == weak[i]["phoneme"].get<std::string>()
					&& r.weakPhones[i].occurrences == weak[i]["count"].get<uint32_t>(), index, "weak phone " + r.weakPhones[i].phone);
				ExpectNumber(r.weakPhones[i].severity, weak[i]["severity"], index, "weak severity");
			}
			++index;
		}
		std::printf("scoring: %zu cases, %.2f ms per score\n", index, index != 0 ? totalMs / double(index) : 0.0);

		// An empty reference is an error, as in the reference.
		bool threw = false;
		try
		{
			phonetics::TWordPhonemes empty(1);
			empty[0].word = "?";
			scorers.begin()->second->Score(empty, asr::TRecognizedPhones(), scoring::SScoreOptions());
		}
		catch (const std::exception&)
		{
			threw = true;
		}
		if (!threw)
			Fail("an empty reference did not throw");
	}
}

int main(int argc, char* argv[])
{
	try
	{
		std::filesystem::path folder;
#ifdef _WIN32
		int count = 0;
		LPWSTR* wide = ::CommandLineToArgvW(::GetCommandLineW(), &count);
		if (wide != nullptr && count > 1)
			folder = std::filesystem::path(wide[1]);
		if (wide != nullptr)
			::LocalFree(wide);
#else
		if (argc > 1)
			folder = std::filesystem::u8path(argv[1]);
#endif
		(void)argc;
		if (folder.empty())
			folder = ExecutableDirectory(argv[0]);

		CheckFeatures(Load(folder / "golden_features.json"));
		CheckScoring(Load(folder / "golden_scoring.json"));
	}
	catch (const std::exception& exc)
	{
		std::fprintf(stderr, "error: %s\n", exc.what());
		return 2;
	}
	std::printf("%s (%zu failures)\n", g_failures == 0 ? "ALL MATCH" : "MISMATCHES", g_failures);
	return g_failures == 0 ? 0 : 1;
}
