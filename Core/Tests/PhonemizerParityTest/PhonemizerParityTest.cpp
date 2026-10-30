// Checks that CEspeakPhonemizer produces exactly the reference phones the scoring was
// calibrated with (the phonemizer package 3.3.2 + espeak-ng 1.52.0), word by word, and
// that NormalizeRecognized folds recognizer tokens the same way.
//
//   PhonemizerParityTest [golden.json ...] [--espeak <folder with the library and espeak-ng-data>]
//
// Without files it checks every golden_*.json next to the executable. They were made by
// make_golden.py (in this folder) from sentences_en.txt (en-us), stress_en.txt (en-us,
// random punctuation, quotes, unusual spaces, numbers), sentences_es.txt and sentences_de.txt:
//   python make_golden.py sentences_en.txt en-us > golden_en-us.json

#include "Core/Phonetics/EspeakPhonemizer.h"
#include "Core/Phonetics/IpaText.h"

#include "CommonLib/CommonLib.h"

#include "nlohmann/json.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

using namespace LanguageTrainer::core::phonetics;

namespace
{
	std::string Join(const std::vector<std::string>& tokens)
	{
		std::string text;
		for (const std::string& token : tokens)
			text += (text.empty() ? "" : " ") + token;
		return text;
	}
}

static int CheckFile(const std::string& goldenPath, const SEspeakConfig& config);

// The arguments as UTF-8 (on Windows argv is in the ANSI code page and loses characters).
static std::vector<std::string> Arguments(int argc, char* argv[])
{
	std::vector<std::string> args;
#ifdef _WIN32
	(void)argv;
	int count = 0;
	LPWSTR* wide = ::CommandLineToArgvW(::GetCommandLineW(), &count);
	for (int i = 0; wide != nullptr && i < count; ++i)
		args.push_back(std::filesystem::path(wide[i]).u8string());
	if (wide != nullptr)
		::LocalFree(wide);
	(void)argc;
#else
	args.assign(argv, argv + argc);
#endif
	return args;
}

int main(int argc, char* argv[])
{
	const std::vector<std::string> args = Arguments(argc, argv);
	std::vector<std::string> goldenPaths;
	SEspeakConfig config;
	for (size_t i = 1; i < args.size(); ++i)
	{
		const std::string& arg = args[i];
		if (arg == "--espeak" && i + 1 < args.size())
		{
			const std::filesystem::path dir = std::filesystem::u8path(args[++i]);
#ifdef _WIN32
			config.libraryPath = (dir / "espeak-ng.dll").u8string();
#else
			config.libraryPath = (dir / "libespeak-ng.so").u8string();
#endif
			config.dataDir = dir.u8string();
		}
		else
			goldenPaths.push_back(arg);
	}
	if (goldenPaths.empty())
	{
		std::error_code ec;
		for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::u8path(GetExecutableDirectory()), ec))
		{
			const std::string name = entry.path().filename().u8string();
			if (name.rfind("golden_", 0) == 0 && entry.path().extension() == ".json")
				goldenPaths.push_back(entry.path().u8string());
		}
		std::sort(goldenPaths.begin(), goldenPaths.end());
	}
	if (goldenPaths.empty())
	{
		std::fprintf(stderr, "no golden_*.json files\n");
		return 2;
	}

	int result = 0;
	for (const std::string& goldenPath : goldenPaths)
	{
		std::printf("== %s\n", std::filesystem::u8path(goldenPath).filename().u8string().c_str());
		if (CheckFile(goldenPath, config) != 0)
			result = 1;
	}
	std::printf("%s\n", result == 0 ? "ALL FILES MATCH" : "MISMATCHES");
	return result;
}

static int CheckFile(const std::string& goldenPath, const SEspeakConfig& config)
{
	try
	{
		std::ifstream stream(std::filesystem::u8path(goldenPath), std::ios::binary);
		if (!stream)
		{
			std::fprintf(stderr, "cannot open %s\n", goldenPath.c_str());
			return 2;
		}
		const nlohmann::json golden = nlohmann::json::parse(stream);

		IPhonemizerPtr phonemizer = CreateEspeakPhonemizerFactory(config)->CreatePhonemizer(golden["voice"].get<std::string>());
		std::printf("espeak-ng %s (golden: espeak-ng %s, phonemizer %s), voice %s\n", phonemizer->GetVersion().c_str(),
			golden["espeak"].get<std::string>().c_str(), golden["phonemizer"].get<std::string>().c_str(), phonemizer->GetVoice().c_str());

		size_t words = 0, failures = 0;
		const auto started = std::chrono::steady_clock::now();
		for (const nlohmann::json& sentence : golden["sentences"])
		{
			const std::string text = sentence["text"].get<std::string>();
			const TWordPhonemes result = phonemizer->Phonemize(text);
			const nlohmann::json& expected = sentence["words"];
			if (result.size() != expected.size())
			{
				std::printf("FAIL \"%s\": %zu words, expected %zu\n", text.c_str(), result.size(), expected.size());
				++failures;
				continue;
			}
			for (size_t i = 0; i < result.size(); ++i)
			{
				++words;
				const std::string wantIpa = expected[i]["ipa"].get<std::string>();
				const std::vector<std::string> wantPhones = expected[i]["phones"].get<std::vector<std::string>>();
				if (result[i].word != expected[i]["word"].get<std::string>() || result[i].ipa != wantIpa || result[i].phones != wantPhones)
				{
					std::printf("FAIL %-16s ipa \"%s\" expected \"%s\"; phones [%s] expected [%s]\n", result[i].word.c_str(),
						result[i].ipa.c_str(), wantIpa.c_str(), Join(result[i].phones).c_str(), Join(wantPhones).c_str());
					++failures;
				}
			}
		}
		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
		std::printf("phonemizer: %zu words, %zu failures, %.1f ms (%.2f ms per sentence)\n", words, failures, ms,
			ms / double(golden["sentences"].size()));

		size_t recognizedFailures = 0;
		for (const nlohmann::json& item : golden["recognized"])
		{
			const std::vector<std::string> tokens = item["tokens"].get<std::vector<std::string>>();
			const std::vector<std::string> want = item["normalized"].get<std::vector<std::string>>();
			const std::vector<std::string> got = NormalizeRecognized(tokens);
			if (got != want)
			{
				std::printf("FAIL recognized [%s] -> [%s], expected [%s]\n", Join(tokens).c_str(), Join(got).c_str(), Join(want).c_str());
				++recognizedFailures;
			}
		}
		std::printf("recognizer normalization: %zu cases, %zu failures\n", golden["recognized"].size(), recognizedFailures);

		if (phonemizer->GetVersion() != CalibratedEspeakVersion)
			std::printf("WARNING: espeak-ng %s is not the calibrated %s\n", phonemizer->GetVersion().c_str(), CalibratedEspeakVersion);
		return failures == 0 && recognizedFailures == 0 ? 0 : 1;
	}
	catch (const std::exception& exc)
	{
		std::fprintf(stderr, "error: %s\n", exc.what());
		return 1;
	}
}
