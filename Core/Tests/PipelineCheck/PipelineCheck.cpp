// The whole C++ pipeline on recorded WAV files, through IPronunciationEngine: audio ->
// ONNX recognizer, phrase -> espeak-ng, optional TTS take -> ceiling anchor, scorer.
// Prints the results as JSON in the shape pipeline_check.py (next to this file) produces
// with the reference Python pipeline, which compares the two.
//
//   PipelineCheck --model <export folder> [--espeak <folder>] [--voice en-us]
//                 [--calibration-dir <folder>] --request <in.json> --out <out.json>
//   PipelineCheck --model <export folder> <file.wav> ["phrase"]       (one file, JSON to stdout)
//   PipelineCheck                       (from the IDE: <source>/models/wav2vec2-phoneme and every
//                                        recordings/*.wav with a .txt phrase; a readable summary)
//
// in.json: [{"wav": "<path>", "text": "<phrase>", "reference_wav": "<TTS take>"}, ...]. Without a
// phrase, <file>.txt beside the WAV is read (the test app writes it). With a reference WAV
// (any rate) the anchor is the ceiling one, without it the calibrated "good" anchor.

#include "Core/Asr/OnnxPhonemeRecognizerFactory.h"
#include "Core/Audio/ResamplerFactory.h"
#include "Core/Phonetics/EspeakPhonemizer.h"
#include "Core/Phonetics/PhoneInventory.h"
#include "Core/Scoring/PronunciationEngine.h"

#include "CommonLib/CommonLib.h"

#include "nlohmann/json.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

namespace fs = std::filesystem;
using namespace LanguageTrainer::core;

namespace
{
	struct SWav
	{
		uint32_t sampleRate = 0;
		uint16_t channels = 0;
		std::vector<float> samples;   // mono (channels averaged)
	};

	uint32_t Get32(const unsigned char* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
	uint16_t Get16(const unsigned char* p) { return uint16_t(p[0] | p[1] << 8); }

	// 32-bit float (what the test app writes) or 16-bit PCM.
	SWav ReadWav(const fs::path& path)
	{
		std::ifstream stream(path, std::ios::binary);
		if (!stream)
			throw std::runtime_error("cannot open " + path.u8string());
		const std::vector<unsigned char> data((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
		if (data.size() < 12 || std::memcmp(data.data(), "RIFF", 4) != 0 || std::memcmp(data.data() + 8, "WAVE", 4) != 0)
			throw std::runtime_error(path.u8string() + " is not a WAV file");

		SWav wav;
		uint16_t format = 0, bits = 0;
		size_t pos = 12;
		while (pos + 8 <= data.size())
		{
			const uint32_t size = Get32(&data[pos + 4]);
			const unsigned char* body = &data[pos + 8];
			if (pos + 8 + size > data.size())
				break;
			if (std::memcmp(&data[pos], "fmt ", 4) == 0 && size >= 16)
			{
				format = Get16(body);
				wav.channels = Get16(body + 2);
				wav.sampleRate = Get32(body + 4);
				bits = Get16(body + 14);
				if (format == 0xFFFE && size >= 26)   // WAVE_FORMAT_EXTENSIBLE: the subformat's tag
					format = Get16(body + 24);
			}
			else if (std::memcmp(&data[pos], "data", 4) == 0 && wav.channels != 0)
			{
				const size_t frames = size / (wav.channels * (bits / 8u));
				wav.samples.resize(frames);
				for (size_t f = 0; f < frames; ++f)
				{
					float sum = 0.0f;
					for (uint16_t c = 0; c < wav.channels; ++c)
					{
						const size_t index = f * wav.channels + c;
						if (format == 3 && bits == 32)
						{
							float value;
							std::memcpy(&value, body + index * 4, 4);
							sum += value;
						}
						else if (format == 1 && bits == 16)
							sum += float(int16_t(Get16(body + index * 2))) / 32768.0f;
						else
							throw std::runtime_error(path.u8string() + ": only 32-bit float or 16-bit PCM WAV");
					}
					wav.samples[f] = wav.channels == 1 ? sum : sum / float(wav.channels);
				}
			}
			pos += 8 + size + (size & 1);
		}
		if (wav.sampleRate == 0)
			throw std::runtime_error(path.u8string() + ": no audio");
		return wav;
	}

	std::string ReadText(const fs::path& path)
	{
		std::ifstream stream(path, std::ios::binary);
		std::string text((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
		while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
			text.pop_back();
		if (text.size() >= 3 && text.compare(0, 3, "\xEF\xBB\xBF") == 0)   // UTF-8 BOM
			text.erase(0, 3);
		return text;
	}

	nlohmann::json ResultJson(const scoring::SPronunciationResult& r)
	{
		nlohmann::json words = nlohmann::json::array();
		nlohmann::json errors = nlohmann::json::array();
		for (const scoring::SWordScore& word : r.words)
		{
			words.push_back({ { "word", word.word }, { "level", scoring::WordLevelName(word.level) },
				{ "correct", word.level != scoring::EWordLevel::Bad } });
			if (word.level == scoring::EWordLevel::Bad)
			{
				char distance[32];
				std::snprintf(distance, sizeof(distance), "%.4f", word.distance);
				errors.push_back({ { "word", word.word }, { "expected", word.expected }, { "heard", word.heard },
					{ "level", "bad" }, { "distance", std::strtod(distance, nullptr) } });
			}
		}
		nlohmann::json units = nlohmann::json::array();
		for (const scoring::SRecognizedUnit& unit : r.recognizedUnits)
			units.push_back({ { "unit", unit.phone }, { "correct", unit.correct } });
		nlohmann::json weak = nlohmann::json::array();
		for (const scoring::SWeakPhone& phone : r.weakPhones)
			weak.push_back({ { "phoneme", phone.phone }, { "severity", phone.severity }, { "count", phone.occurrences } });
		return {
			{ "score", r.score }, { "phoneme_score", r.phonemeScore }, { "recall", r.recall },
			{ "per_phone_distance", r.perPhoneDistance }, { "bad_baseline", r.badBaseline }, { "good_anchor", r.goodAnchor },
			{ "bucket", r.bucket }, { "user_percent", r.displayPercent }, { "grade", r.gradeLabel }, { "grade_value", r.gradeValue },
			{ "passed", r.passed }, { "feedback", r.feedback }, { "words_with_errors", r.wordsWithErrors },
			{ "expected_phonemes", r.expectedPhones }, { "transcribed_phonemes", r.heardPhones },
			{ "reference_words", words }, { "word_errors", errors }, { "recognized_units", units }, { "weak_phonemes", weak }
		};
	}

	// Keeps the phones of every Recognize() call (the engine returns only normalized ones).
	class CRecordingRecognizer : public asr::IPhonemeRecognizer
	{
	public:
		explicit CRecordingRecognizer(asr::IPhonemeRecognizerPtr inner) : m_inner(std::move(inner)) {}

		std::string GetModelName() const override { return m_inner->GetModelName(); }
		void WarmUp() override { m_inner->WarmUp(); }
		asr::SRecognitionResult Recognize(const float* samples, size_t count, const common::ICancelToken* cancel) override
		{
			asr::SRecognitionResult result = m_inner->Recognize(samples, count, cancel);
			std::lock_guard<std::mutex> lock(m_mutex);
			m_calls.push_back(result);
			return result;
		}
		std::vector<asr::SRecognitionResult> TakeCalls()
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			std::vector<asr::SRecognitionResult> calls;
			calls.swap(m_calls);
			return calls;
		}

	private:
		asr::IPhonemeRecognizerPtr m_inner;
		std::mutex m_mutex;
		std::vector<asr::SRecognitionResult> m_calls;
	};

	class CRecordingRecognizerFactory : public asr::IPhonemeRecognizerFactory
	{
	public:
		std::shared_ptr<CRecordingRecognizer> recognizer;
		double loadSeconds = 0.0;

		std::vector<asr::EExecutionProvider> GetAvailableProviders() const override { return m_inner->GetAvailableProviders(); }
		asr::IPhonemeRecognizerPtr CreateRecognizer(const asr::SRecognizerConfig& config) override
		{
			const auto started = std::chrono::steady_clock::now();
			recognizer = std::make_shared<CRecordingRecognizer>(m_inner->CreateRecognizer(config));
			loadSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
			return recognizer;
		}

	private:
		asr::IPhonemeRecognizerFactoryPtr m_inner = asr::CreateOnnxPhonemeRecognizerFactory();
	};

	nlohmann::json Tokens(const asr::TRecognizedPhones& phones)
	{
		nlohmann::json tokens = nlohmann::json::array();
		for (const asr::SRecognizedPhone& phone : phones)
			tokens.push_back(phone.ipa);
		return tokens;
	}

	std::vector<std::string> Arguments(int argc, char* argv[])
	{
		std::vector<std::string> args;
#ifdef _WIN32
		(void)argc;
		(void)argv;
		int count = 0;
		LPWSTR* wide = ::CommandLineToArgvW(::GetCommandLineW(), &count);
		for (int i = 0; wide != nullptr && i < count; ++i)
			args.push_back(fs::path(wide[i]).u8string());
		if (wide != nullptr)
			::LocalFree(wide);
#else
		args.assign(argv, argv + argc);
#endif
		return args;
	}
}

int main(int argc, char* argv[])
{
#ifdef _WIN32
	::SetConsoleOutputCP(CP_UTF8);   // the IPA is printed as UTF-8
#endif
	try
	{
		const std::vector<std::string> args = Arguments(argc, argv);
		std::string modelDir, voice = "en-us", calibrationDir, requestPath, outPath;
		phonetics::SEspeakConfig espeak;
		std::vector<std::string> positional;
		for (size_t i = 1; i < args.size(); ++i)
		{
			const std::string& arg = args[i];
			const bool hasValue = i + 1 < args.size();
			if (arg == "--model" && hasValue)
				modelDir = args[++i];
			else if (arg == "--voice" && hasValue)
				voice = args[++i];
			else if (arg == "--calibration-dir" && hasValue)
				calibrationDir = args[++i];
			else if (arg == "--request" && hasValue)
				requestPath = args[++i];
			else if (arg == "--out" && hasValue)
				outPath = args[++i];
			else if (arg == "--espeak" && hasValue)
			{
				const fs::path dir = fs::u8path(args[++i]);
#ifdef _WIN32
				espeak.libraryPath = (dir / "espeak-ng.dll").u8string();
#else
				espeak.libraryPath = (dir / "libespeak-ng.so").u8string();
#endif
				espeak.dataDir = dir.u8string();
			}
			else
				positional.push_back(arg);
		}
		// No arguments (run from the IDE): the model folder of the source tree, all its recordings.
		const bool summary = args.size() == 1;
		if (modelDir.empty())
			modelDir = (fs::u8path(LANGUAGETRAINER_SOURCE_DIR) / "models" / "wav2vec2-phoneme").u8string();

		nlohmann::json request = nlohmann::json::array();
		if (!requestPath.empty())
		{
			std::ifstream stream(fs::u8path(requestPath), std::ios::binary);
			request = nlohmann::json::parse(stream);
		}
		else if (!positional.empty())
			request.push_back({ { "wav", positional[0] }, { "text", positional.size() > 1 ? positional[1] : std::string() } });
		else
		{
			std::error_code ec;
			std::vector<fs::path> wavs;
			for (const auto& entry : fs::directory_iterator(fs::u8path(modelDir) / "recordings", ec))
			{
				fs::path text = entry.path();
				text.replace_extension(".txt");
				if (entry.path().extension() == ".wav" && fs::exists(text))
					wavs.push_back(entry.path());
			}
			std::sort(wavs.begin(), wavs.end());
			for (const fs::path& wav : wavs)
				request.push_back({ { "wav", wav.u8string() }, { "text", "" } });
			if (request.empty())
			{
				std::fprintf(stderr, "usage: PipelineCheck --model <export folder> (--request <in.json> --out <out.json> | <file.wav> [\"phrase\"])\n"
					"no arguments: every %s/recordings/*.wav that has a .txt phrase beside it - none found\n"
					"(record phrases in the test app, Settings > Record a phrase)\n", modelDir.c_str());
				return 2;
			}
		}

		// the engine: ONNX recognizer (recorded), espeak-ng, the scorer
		const fs::path model = fs::u8path(modelDir);
		auto recognizers = std::make_shared<CRecordingRecognizerFactory>();
		scoring::SPronunciationEngineConfig config;
		config.recognizerFactory = recognizers;
		config.recognizer.modelPath = (model / "model.onnx").u8string();
		config.recognizer.vocabularyPath = (model / "vocab.json").u8string();
		config.phonemizerFactory = phonetics::CreateEspeakPhonemizerFactory(espeak);
		config.calibrationDir = calibrationDir;
		config.goodMode = scoring::EGoodMode::Ceiling;
		auto language = std::make_shared<common::SLanguageProfile>();
		language->id = "check";
		language->languageCode = voice.substr(0, voice.find('-'));
		language->espeakVoice = voice;
		language->calibrationFile = "calibration_" + language->languageCode + ".json";
		scoring::IPronunciationEnginePtr engine = scoring::CreatePronunciationEngineFactory(config)->CreateEngine(scoring::EEngineType::Phoneme, language);
		const auto loadStarted = std::chrono::steady_clock::now();
		engine->Load(nullptr, nullptr);
		const double engineLoadSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - loadStarted).count();
		recognizers->recognizer->TakeCalls();   // the warm-up
		const std::string espeakVersion = config.phonemizerFactory->CreatePhonemizer(voice)->GetVersion();

		nlohmann::json results = nlohmann::json::array();
		for (const nlohmann::json& item : request)
		{
			const fs::path wavPath = fs::u8path(item["wav"].get<std::string>());
			std::string text = item.value("text", std::string());
			if (text.empty())
			{
				fs::path textPath = wavPath;
				textPath.replace_extension(".txt");
				text = ReadText(textPath);
			}
			const std::string referenceWav = item.value("reference_wav", std::string());
			nlohmann::json out = { { "wav", wavPath.filename().u8string() }, { "text", text },
				{ "mode", referenceWav.empty() ? "global" : "ceiling" } };
			try
			{
				if (text.empty())
					throw std::runtime_error("no phrase (pass it, or put it in " + wavPath.stem().u8string() + ".txt)");
				const SWav wav = ReadWav(wavPath);
				scoring::SAnalysisRequest analysis;
				auto utterance = std::make_shared<audio::SUtterance>();
				utterance->samples = wav.samples;
				utterance->format = audio::SAudioFormat(wav.sampleRate, 1);
				analysis.utterance = utterance;
				analysis.referenceText = text;
				if (!referenceWav.empty())
				{
					const SWav reference = ReadWav(fs::u8path(referenceWav));
					analysis.referenceAudio = std::make_shared<audio::SAudioClip>(reference.samples, audio::SAudioFormat(reference.sampleRate, 1));
				}
				recognizers->recognizer->TakeCalls();
				const scoring::SPronunciationResult result = engine->Analyze(analysis, nullptr);
				const std::vector<asr::SRecognitionResult> calls = recognizers->recognizer->TakeCalls();

				out["seconds"] = result.audioSeconds;
				out["recognize_seconds"] = result.recognizeSeconds;
				out["analyze_seconds"] = result.analyzeSeconds;
				out["tokens"] = calls.empty() ? nlohmann::json::array() : Tokens(calls[0].phones);
				if (calls.size() > 1)
					out["ceiling_tokens"] = Tokens(calls[1].phones);
				out["ceiling_anchor"] = result.ceilingAnchor;
				out["result"] = ResultJson(result);
			}
			catch (const std::exception& exc)
			{
				out["error"] = exc.what();
			}
			results.push_back(out);
		}
		const double loadSeconds = recognizers->loadSeconds;
		(void)engineLoadSeconds;

		const nlohmann::json document = { { "pipeline", "C++" }, { "espeak", espeakVersion },
			{ "model", recognizers->recognizer->GetModelName() }, { "load_seconds", loadSeconds },
			{ "resampler", audio::GetResamplerName(audio::EResamplerQuality::High) }, { "results", results } };
		if (summary)
		{
			std::printf("model %s, espeak-ng %s, loaded in %.1f s\n", recognizers->recognizer->GetModelName().c_str(),
				espeakVersion.c_str(), loadSeconds);
			for (const nlohmann::json& item : results)
			{
				std::printf("\n%s: \"%s\"\n", item["wav"].get<std::string>().c_str(), item["text"].get<std::string>().c_str());
				if (item.contains("error"))
				{
					std::printf("  error: %s\n", item["error"].get<std::string>().c_str());
					continue;
				}
				const nlohmann::json& r = item["result"];
				std::string heard, levels;
				for (const nlohmann::json& phone : r["transcribed_phonemes"])
					heard += (heard.empty() ? "" : " ") + phone.get<std::string>();
				for (const nlohmann::json& word : r["reference_words"])
					levels += "  " + word["word"].get<std::string>() + ":" + word["level"].get<std::string>();
				std::printf("  heard: %s\n  score %.1f  grade %s (%.1f%%)  %s  recognized in %.2f s |%s\n", heard.c_str(),
					r["score"].get<double>(), r["grade"].get<std::string>().c_str(), r["user_percent"].get<double>(),
					r["passed"].get<bool>() ? "passed" : "try again", item["recognize_seconds"].get<double>(), levels.c_str());
			}
		}
		else if (outPath.empty())
			std::cout << document.dump(1) << std::endl;
		else
		{
			std::ofstream stream(fs::u8path(outPath), std::ios::binary);
			stream << document.dump(1) << "\n";
		}
		return 0;
	}
	catch (const std::exception& exc)
	{
		std::fprintf(stderr, "error: %s\n", exc.what());
		return 1;
	}
}
