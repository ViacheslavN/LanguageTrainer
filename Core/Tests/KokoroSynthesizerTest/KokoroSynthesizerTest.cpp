// Tests CKokoroSynthesizer's plumbing with a stand-in model of Kokoro's interface
// (fake_kokoro/onnx/model.onnx, made by make_fake_model.py): waveform[i] = input_ids[i] * speed
// + sum(style). Voice files are written with row r summing to r, so every output sample tells
// which token, style row (phoneme count - 1) and speed the synthesizer used. Checks the token
// ids against the front end's chunks, chunk concatenation, voices, errors and cancellation.
// The real model is checked by listening (TestAppWTL) and by recognizing its speech.

#include "Core/Tts/English/KokoroText.h"
#include "Core/Tts/KokoroSynthesizer.h"

#include "CommonLib/CommonLib.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

using namespace LanguageTrainer::core;
namespace fs = std::filesystem;

namespace
{
	int g_failures = 0;
#define CHECK(condition) do { if (!(condition)) { ++g_failures; std::printf("FAIL line %d: %s\n", __LINE__, #condition); } } while (0)

	void WriteVoice(const fs::path& path)
	{
		std::vector<float> pack(510 * 256);
		for (size_t row = 0; row < 510; ++row)
			for (size_t i = 0; i < 256; ++i)
				pack[row * 256 + i] = float(row) / 256.0f;   // the row sums to its index, exactly
		fs::create_directories(path.parent_path());
		std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(pack.data()), std::streamsize(pack.size() * sizeof(float)));
	}

	common::SLanguageProfile English(bool british)
	{
		common::SLanguageProfile language;
		language.id = british ? "en-british" : "en-american";
		language.languageCode = "en";
		language.espeakVoice = british ? "en-gb" : "en-us";
		language.ttsBackend = "kokoro";
		language.ttsVoice = british ? "bf_emma" : "af_heart";
		return language;
	}

	// Checks one synthesis against the front end's chunks: per chunk [0, ids..., 0] * speed + row.
	void CheckClip(const audio::SAudioClipPtr& clip, const std::vector<tts::english::SKokoroChunk>& chunks, float speed)
	{
		CHECK(clip != nullptr);
		if (!clip)
			return;
		CHECK(clip->format.sampleRate == tts::KokoroSampleRate && clip->format.channels == 1);
		size_t pos = 0;
		for (const tts::english::SKokoroChunk& chunk : chunks)
		{
			const float row = float(chunk.phonemeCount - 1);
			// tokens: 0, then each phoneme Kokoro knows, then 0
			size_t tokens = 2;
			for (char32_t c : tts::english::FromUtf8(chunk.phonemes))
				tokens += c != U'❓' ? 1 : 0;   // (every phoneme misaki makes is in the vocabulary)
			CHECK(pos + tokens <= clip->samples.size());
			if (pos + tokens > clip->samples.size())
				return;
			CHECK(clip->samples[pos] == row);                 // the <bos> 0 token
			CHECK(clip->samples[pos + tokens - 1] == row);    // the <eos> 0 token
			for (size_t i = 1; i + 1 < tokens; ++i)
			{
				const float id = (clip->samples[pos + i] - row) / speed;
				CHECK(id >= 1.0f && id <= 177.0f && std::fabs(id - std::round(id)) < 1e-3f);
			}
			pos += tokens;
		}
		CHECK(pos == clip->samples.size());
	}
}

int main()
{
	try
	{
		const fs::path exeDir = fs::u8path(phonetics::GetExecutableDirectory());
		const fs::path modelDir = fs::temp_directory_path() / "kokoro-synthesizer-test";
		fs::remove_all(modelDir);
		fs::create_directories(modelDir / "onnx");
		fs::copy_file(exeDir / "fake_kokoro" / "onnx" / "model.onnx", modelDir / "onnx" / "model.onnx");
		WriteVoice(modelDir / "voices" / "af_heart.bin");
		WriteVoice(modelDir / "voices" / "am_adam.bin");
		WriteVoice(modelDir / "voices" / "bf_emma.bin");

		tts::SKokoroConfig config;
		config.modelDir = modelDir.u8string();
		tts::ISpeechSynthesizerFactoryPtr factory = tts::CreateKokoroSynthesizerFactory(config);

		struct SProgress : common::IProgressListener
		{
			int calls = 0;
			void OnProgress(const std::string&, uint64_t, uint64_t) override { ++calls; }
		} progress;
		tts::ISpeechSynthesizerPtr american = factory->CreateSynthesizer(English(false), &progress);
		CHECK(progress.calls == 4);
		const std::vector<tts::SVoice> voices = american->GetVoices();
		CHECK(voices.size() == 2 && voices[0].id == "af_heart" && voices[1].id == "am_adam");

		tts::english::CKokoroEnglishFrontEnd frontEnd(false, "", phonetics::SEspeakConfig());
		const std::string sentence = "Hello, world! It costs $5.99 - that's cheap.";
		tts::SSynthesisOptions options;
		CheckClip(american->Synthesize(sentence, options, nullptr), frontEnd.Phonemize(sentence), 1.0f);

		options.speed = 2.0f;
		options.voiceId = "am_adam";
		CheckClip(american->Synthesize(sentence, options, nullptr), frontEnd.Phonemize(sentence), 2.0f);

		// a text over 510 phonemes: several chunks, each with its own style row
		std::string longText;
		for (int i = 0; i < 24; ++i)
			longText += "It was the best of times, it was the worst of times, it was the age of wisdom. ";
		const std::vector<tts::english::SKokoroChunk> chunks = frontEnd.Phonemize(longText);
		CHECK(chunks.size() >= 3);
		options.speed = 1.0f;
		CheckClip(american->Synthesize(longText, options, nullptr), chunks, 1.0f);

		// nothing to say: an empty clip
		const audio::SAudioClipPtr empty = american->Synthesize("   ", options, nullptr);
		CHECK(empty != nullptr && empty->samples.empty());

		// errors and cancellation
		bool threw = false;
		options.voiceId = "af_bella";   // not installed
		try { american->Synthesize("Hi.", options, nullptr); } catch (const std::exception&) { threw = true; }
		CHECK(threw);
		common::CCancelFlag cancel;
		cancel.Cancel();
		options.voiceId.clear();
		CHECK(american->Synthesize("Hi there.", options, &cancel) == nullptr);

		// British: its own front end and voices
		tts::ISpeechSynthesizerPtr british = factory->CreateSynthesizer(English(true), nullptr);
		CHECK(british->GetVoices().size() == 1 && british->GetVoices()[0].id == "bf_emma");
		tts::english::CKokoroEnglishFrontEnd britishFrontEnd(true, "", phonetics::SEspeakConfig());
		CheckClip(british->Synthesize("Tomato, potato.", tts::SSynthesisOptions(), nullptr), britishFrontEnd.Phonemize("Tomato, potato."), 1.0f);

		threw = false;
		common::SLanguageProfile spanish = English(false);
		spanish.languageCode = "es";
		try { factory->CreateSynthesizer(spanish, nullptr); } catch (const std::exception&) { threw = true; }
		CHECK(threw);

		fs::remove_all(modelDir);
	}
	catch (const std::exception& exc)
	{
		std::printf("error: %s\n", exc.what());
		return 2;
	}
	std::printf("%s (%d failures)\n", g_failures == 0 ? "ALL OK" : "FAILURES", g_failures);
	return g_failures == 0 ? 0 : 1;
}
