#pragma once

#include "SpeechSynthesizer.h"

#include "Core/Onnx/OnnxSession.h"
#include "Core/Phonetics/EspeakPhonemizer.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace tts
		{
			// Kokoro-82M v1.0 (Apache-2.0, hexgrad) exported to ONNX (onnx-community/Kokoro-82M-v1.0-ONNX),
			// 24 kHz mono. English only here: the text goes through the misaki port (English/).
			//   <modelDir>/model.onnx           (or onnx/model.onnx, as in the Hugging Face repository)
			//   <modelDir>/voices/<voice>.bin   float32 [rows][1][256] style vectors, row = phoneme count - 1
			struct SKokoroConfig
			{
				std::string modelDir;
				std::string misakiDataDir;              // empty: <exe dir>/misaki-data
				phonetics::SEspeakConfig espeak;        // the G2P fallback (empty: next to the exe)
				onnx::SOnnxSessionOptions onnx;
			};

			const uint32_t KokoroSampleRate = 24000;

			// The English voices the reference offers, per accent ("american", "british").
			std::vector<SVoice> GetKokoroVoices();

			// languageCode "en" with ttsBackend "kokoro" (or empty); espeakVoice "en-gb" selects the
			// British front end (misaki's gb dictionaries) and voices, anything else American.
			// Synthesizers of one factory share the loaded model, so both accents cost one model.
			// Throws CommonLib::CExcBase when the model, a voice or the dictionaries are missing.
			ISpeechSynthesizerFactoryPtr CreateKokoroSynthesizerFactory(const SKokoroConfig& config);
		}
	}
}
