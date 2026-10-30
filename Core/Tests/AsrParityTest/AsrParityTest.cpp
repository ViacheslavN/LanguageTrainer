// Checks that COnnxPhonemeRecognizer hears exactly what the Python reference hears.
//
//   AsrParityTest <export dir>
//
// <export dir> is the output of tools/export_wav2vec2.py run with --wav: model.onnx,
// vocab.json, model.json and golden/<name>.json + golden/<name>.f32 (the 16 kHz input
// and the phones PyTorch recognized from it). For every golden pair the C++ phones must
// match token for token and frame for frame, with confidences within a small tolerance.

#include "Core/Asr/OnnxPhonemeRecognizer.h"
#include "Core/Asr/OnnxPhonemeRecognizerFactory.h"
#include "Core/Onnx/OnnxSession.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include "nlohmann/json.hpp"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;
using namespace LanguageTrainer::core;

namespace
{
	const float ConfidenceTolerance = 2e-3f;

	std::vector<float> ReadF32(const fs::path& path)
	{
		std::ifstream stream(path, std::ios::binary | std::ios::ate);
		const std::streamsize bytes = stream.tellg();
		std::vector<float> samples(size_t(bytes) / sizeof(float));
		stream.seekg(0);
		stream.read(reinterpret_cast<char*>(samples.data()), std::streamsize(samples.size() * sizeof(float)));
		return samples;
	}

	std::string Join(const asr::TRecognizedPhones& phones)
	{
		std::string text;
		for (const asr::SRecognizedPhone& phone : phones)
			text += (text.empty() ? "" : " ") + phone.ipa;
		return text;
	}

	bool CheckOne(asr::IPhonemeRecognizer& recognizer, const fs::path& goldenJson)
	{
		std::ifstream stream(goldenJson, std::ios::binary);
		const nlohmann::json golden = nlohmann::json::parse(stream);
		fs::path f32 = goldenJson;
		f32.replace_extension(".f32");
		const std::vector<float> samples = ReadF32(f32);

		const asr::SRecognitionResult result = recognizer.Recognize(samples.data(), samples.size());
		const nlohmann::json& expected = golden["phones"];

		bool ok = expected.size() == result.phones.size();
		size_t firstMismatch = (std::min)(expected.size(), result.phones.size());
		float worstConfidence = 0.0f;
		for (size_t i = 0; i < (std::min)(expected.size(), result.phones.size()); ++i)
		{
			const asr::SRecognizedPhone& got = result.phones[i];
			const nlohmann::json& want = expected[i];
			const float delta = std::fabs(got.confidence - want["confidence"].get<float>());
			worstConfidence = (std::max)(worstConfidence, delta);
			if (got.ipa != want["ipa"].get<std::string>() || got.firstFrame != want["first_frame"].get<uint32_t>()
				|| got.lastFrame != want["last_frame"].get<uint32_t>() || delta > ConfidenceTolerance)
			{
				if (ok)
					firstMismatch = i;
				ok = false;
			}
		}

		std::printf("%s %s: %.2f s, %zu phones (expected %zu), max confidence delta %.1e, %.0f ms\n",
			ok ? "PASS" : "FAIL", goldenJson.filename().u8string().c_str(), result.durationSeconds,
			result.phones.size(), expected.size(), double(worstConfidence), result.processingSeconds * 1000.0);
		std::printf("     heard: %s\n", Join(result.phones).c_str());
		if (!ok)
		{
			std::string want;
			for (const nlohmann::json& phone : expected)
				want += (want.empty() ? "" : " ") + phone["ipa"].get<std::string>();
			std::printf("  expected: %s\n  first difference at phone %zu\n", want.c_str(), firstMismatch);
		}
		return ok;
	}
}

int main(int argc, char* argv[])
{
	if (argc < 2)
	{
		std::fprintf(stderr, "usage: AsrParityTest <export dir with model.onnx, vocab.json, golden/>\n");
		return 2;
	}

	try
	{
		const fs::path directory = fs::u8path(argv[1]);
		std::printf("ONNX Runtime %s\n", onnx::COnnxSession::GetRuntimeVersion().c_str());

		asr::SRecognizerConfig config;
		config.modelPath = directory.u8string();
		asr::IPhonemeRecognizerPtr recognizer = asr::CreateOnnxPhonemeRecognizerFactory()->CreateRecognizer(config);
		std::printf("model %s\n", recognizer->GetModelName().c_str());
		recognizer->WarmUp();

		// Edge cases: too short to produce a frame, and silence (all zeros normalizes to zeros).
		const std::vector<float> tiny(100, 0.1f);
		if (!recognizer->Recognize(tiny.data(), tiny.size()).phones.empty())
		{
			std::printf("FAIL: 100 samples should give no phones\n");
			return 1;
		}
		const std::vector<float> silence(16000, 0.0f);
		recognizer->Recognize(silence.data(), silence.size());
		LanguageTrainer::core::common::CCancelFlag cancel;
		cancel.Cancel();
		if (!recognizer->Recognize(silence.data(), silence.size(), &cancel).phones.empty())
		{
			std::printf("FAIL: a cancelled call should return no phones\n");
			return 1;
		}

		size_t total = 0, passed = 0;
		const fs::path goldenDir = directory / "golden";
		if (fs::is_directory(goldenDir))
		{
			for (const fs::directory_entry& entry : fs::directory_iterator(goldenDir))
			{
				if (entry.path().extension() != ".json")
					continue;
				++total;
				passed += CheckOne(*recognizer, entry.path()) ? 1 : 0;
			}
		}
		if (total == 0)
		{
			std::printf("no golden files in %s (run export_wav2vec2.py with --wav)\n", goldenDir.u8string().c_str());
			return 1;
		}
		std::printf("%zu of %zu golden recordings match\n", passed, total);
		return passed == total ? 0 : 1;
	}
	catch (const std::exception& exc)
	{
		std::fprintf(stderr, "error: %s\n", exc.what());
		return 1;
	}
}
