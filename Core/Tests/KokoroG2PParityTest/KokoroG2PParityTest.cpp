// Checks the C++ port of misaki's English G2P (Core/Tts/English) against misaki 0.7.4 itself:
// the phoneme string of every line and the chunks Kokoro would read, American and British.
//
//   KokoroG2PParityTest [golden.json ...] [--espeak <folder>] [--misaki <folder>]
//
// Without files: every golden_g2p*.json next to the executable, made by make_golden.py in this
// folder (see there for how misaki is run).
// Needs espeak-ng and misaki-data next to the executable (the build copies both).

#include "Core/Tts/English/KokoroText.h"

#include "CommonLib/CommonLib.h"

#include "nlohmann/json.hpp"

#include <chrono>
#include <algorithm>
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
	std::vector<std::string> Arguments(int argc, char* argv[])
	{
		std::vector<std::string> args;
#ifdef _WIN32
		(void)argc;
		(void)argv;
		int count = 0;
		LPWSTR* wide = ::CommandLineToArgvW(::GetCommandLineW(), &count);
		for (int i = 0; wide != nullptr && i < count; ++i)
			args.push_back(std::filesystem::path(wide[i]).u8string());
		if (wide != nullptr)
			::LocalFree(wide);
#else
		args.assign(argv, argv + argc);
#endif
		return args;
	}

	std::string Join(const std::vector<std::string>& items)
	{
		std::string out;
		for (const std::string& item : items)
			out += (out.empty() ? "" : " | ") + item;
		return out;
	}
}

int main(int argc, char* argv[])
{
#ifdef _WIN32
	::SetConsoleOutputCP(CP_UTF8);
#endif
	try
	{
		const std::vector<std::string> args = Arguments(argc, argv);
		std::vector<std::string> goldenPaths;
		std::string misakiDir;
		phonetics::SEspeakConfig espeak;
		for (size_t i = 1; i < args.size(); ++i)
		{
			if (args[i] == "--espeak" && i + 1 < args.size())
			{
				const std::filesystem::path dir = std::filesystem::u8path(args[++i]);
#ifdef _WIN32
				espeak.libraryPath = (dir / "espeak-ng.dll").u8string();
#else
				espeak.libraryPath = (dir / "libespeak-ng.so").u8string();
#endif
				espeak.dataDir = dir.u8string();
			}
			else if (args[i] == "--misaki" && i + 1 < args.size())
				misakiDir = args[++i];
			else
				goldenPaths.push_back(args[i]);
		}
		if (goldenPaths.empty())
		{
			std::error_code ec;
			for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::u8path(phonetics::GetExecutableDirectory()), ec))
			{
				const std::string name = entry.path().filename().u8string();
				if (name.rfind("golden_g2p", 0) == 0 && entry.path().extension() == ".json")
					goldenPaths.push_back(entry.path().u8string());
			}
			std::sort(goldenPaths.begin(), goldenPaths.end());
		}
		if (goldenPaths.empty())
		{
			std::fprintf(stderr, "no golden_g2p*.json files\n");
			return 2;
		}

		auto started = std::chrono::steady_clock::now();
		tts::english::CKokoroEnglishFrontEnd american(false, misakiDir, espeak);
		tts::english::CKokoroEnglishFrontEnd british(true, misakiDir, espeak);
		const double loadMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();

		size_t cases = 0, g2pFailures = 0, chunkFailures = 0, printed = 0;
		std::string misakiVersion;
		started = std::chrono::steady_clock::now();
		for (const std::string& goldenPath : goldenPaths)
		{
		std::ifstream stream(std::filesystem::u8path(goldenPath), std::ios::binary);
		if (!stream)
		{
			std::fprintf(stderr, "cannot open %s\n", goldenPath.c_str());
			return 2;
		}
		const nlohmann::json golden = nlohmann::json::parse(stream);
		misakiVersion = golden["misaki"].get<std::string>();
		std::printf("== %s: %zu cases\n", std::filesystem::u8path(goldenPath).filename().u8string().c_str(), golden["cases"].size());
		for (const nlohmann::json& item : golden["cases"])
		{
			++cases;
			const tts::english::CKokoroEnglishFrontEnd& frontEnd = item["british"].get<bool>() ? british : american;
			const std::string text = item["text"].get<std::string>();
			const std::string want = item["g2p"].get<std::string>();
			const std::string got = frontEnd.G2P(text);
			if (got != want)
			{
				++g2pFailures;
				if (++printed <= 30)
					std::printf("FAIL %s \"%s\"\n  got:  %s\n  want: %s\n", item["british"].get<bool>() ? "gb" : "us", text.c_str(), got.c_str(), want.c_str());
			}
			std::vector<std::string> chunks;
			for (const tts::english::SKokoroChunk& chunk : frontEnd.Phonemize(text))
				chunks.push_back(chunk.phonemes);
			const std::vector<std::string> wantChunks = item["chunks"].get<std::vector<std::string>>();
			if (chunks != wantChunks)
			{
				++chunkFailures;
				if (++printed <= 30)
					std::printf("FAIL chunks %s \"%s\"\n  got:  %s\n  want: %s\n", item["british"].get<bool>() ? "gb" : "us", text.c_str(),
						Join(chunks).c_str(), Join(wantChunks).c_str());
			}
		}
		}
		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
		std::printf("misaki %s: %zu cases, %zu G2P and %zu chunk differences (dictionaries loaded in %.0f ms, %.2f ms per line)\n",
			misakiVersion.c_str(), cases, g2pFailures, chunkFailures, loadMs, ms / double(cases ? cases : 1));
		std::printf("%s\n", g2pFailures == 0 && chunkFailures == 0 ? "ALL MATCH" : "MISMATCHES");
		return g2pFailures == 0 && chunkFailures == 0 ? 0 : 1;
	}
	catch (const std::exception& exc)
	{
		std::fprintf(stderr, "error: %s\n", exc.what());
		return 2;
	}
}
