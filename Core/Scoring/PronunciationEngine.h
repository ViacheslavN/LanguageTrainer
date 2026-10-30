#pragma once

#include "PronunciationScorer.h"
#include "ScoringTypes.h"
#include "Core/Asr/PhonemeRecognizer.h"
#include "Core/Audio/Player.h"
#include "Core/Audio/Recorder.h"
#include "Core/Common/Cancel.h"
#include "Core/Common/Language.h"
#include "Core/Common/Progress.h"
#include "Core/Phonetics/Phonemizer.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace scoring
		{
			// The reference implementation's three engines (settings "engine").
			enum class EEngineType
			{
				Phoneme,    // espeak reference vs wav2vec2 phone recognizer (default)
				Acoustic,   // wav2vec2 embeddings + cosine DTW against the TTS take; English only (not ported yet)
				None        // scoring off: every take accepted, no model loaded
			};

			const char* ToString(EEngineType type);   // "phoneme" / "acoustic" / "none"

			// Where the phoneme engine's "flawless" anchor comes from (reference good_mode).
			enum class EGoodMode
			{
				Ceiling,    // the TTS take's own per-phone distance, so reading as well as the TTS
				            // voice scores 100 (default); falls back to Global without a take
				Global      // the calibrated phonemeGood (how the 0..5 buckets were fitted)
			};

			// One attempt to analyse: what the user said and what they should have said.
			struct SAnalysisRequest
			{
				audio::SUtterancePtr utterance;      // the take (IRecorder: 16 kHz mono; others are converted)
				std::string referenceText;           // the phrase
				audio::SAudioClipPtr referenceAudio; // the TTS take, any rate; optional (ceiling anchor)
			};

			// The engine-agnostic entry point the session calls (reference engine.py):
			// recognizer + phonemizer + scorer behind one Analyze(). Only the selected
			// engine's models are loaded. Blocking; call from a worker thread. Calls are
			// serialized internally (the recognizer runs one input at a time).
			class IPronunciationEngine
			{
			public:
				virtual ~IPronunciationEngine() = default;

				virtual EEngineType GetType() const = 0;
				virtual common::SLanguageProfilePtr GetLanguage() const = 0;

				// Loads the models (seconds) and runs a warm-up pass. Returns with IsLoaded()
				// false when cancelled. Throws CommonLib::CExcBase.
				virtual void Load(common::IProgressListener* progress, const common::ICancelToken* cancel) = 0;
				virtual bool IsLoaded() const = 0;

				// The scoring constants in use (after Load). Default-constructed for the none engine.
				virtual SScoringCalibration GetCalibration() const = 0;

				// Returns a result with scored = false when cancelled (and for the none engine,
				// which accepts every take). Throws CommonLib::CExcBase when not loaded, when
				// the phrase has no phonemes, or when recognition fails.
				virtual SPronunciationResult Analyze(const SAnalysisRequest& request, const common::ICancelToken* cancel) = 0;
			};

			typedef std::shared_ptr<IPronunciationEngine> IPronunciationEnginePtr;

			class IPronunciationEngineFactory
			{
			public:
				virtual ~IPronunciationEngineFactory() = default;

				// Engines supported for this language (the acoustic one is English only and not
				// ported yet, so it is not listed).
				virtual std::vector<EEngineType> GetEngines(const common::SLanguageProfile& language) const = 0;

				// Created unloaded; call Load(). Throws if the engine does not support the language.
				virtual IPronunciationEnginePtr CreateEngine(EEngineType type, common::SLanguageProfilePtr language) = 0;
			};

			typedef std::shared_ptr<IPronunciationEngineFactory> IPronunciationEngineFactoryPtr;

			struct SPronunciationEngineConfig
			{
				// The phoneme engine's parts. The recognizer factory comes from the frontend
				// (asr::CreateOnnxPhonemeRecognizerFactory() when built with ONNX Runtime).
				asr::IPhonemeRecognizerFactoryPtr recognizerFactory;
				asr::SRecognizerConfig recognizer;            // model.onnx + vocab.json of the export folder
				phonetics::IPhonemizerFactoryPtr phonemizerFactory;   // espeak-ng
				phonetics::IPhoneInventoryPtr inventory;      // null: CreatePanphonInventory()

				// Folder of the calibration files named by SLanguageProfile::calibrationFile.
				// A language without one is scored with the English calibration, as in the
				// reference (scores are then experimental). Empty: built-in English only.
				std::string calibrationDir;
				EGoodMode goodMode = EGoodMode::Ceiling;
				uint32_t ceilingCacheSize = 8;                // recognized TTS takes kept (per engine)
			};

			// Phoneme and none engines. Throws CommonLib::CExcBase on an incomplete config
			// (CreateEngine(Phoneme) needs both factories).
			IPronunciationEngineFactoryPtr CreatePronunciationEngineFactory(const SPronunciationEngineConfig& config);

			// The reference prepare_waveform: mono (channel mean), resampled to 16 kHz with soxr HQ and
			// cut or padded to ceil(frames * 16000 / rate) like librosa.resample - the recognizer's input.
			std::vector<float> PrepareWaveform(const std::vector<float>& samples, const audio::SAudioFormat& format);

			// The calibration the phoneme engine uses for a language (see calibrationDir).
			// 'fallback' is set when the language has no calibration of its own.
			SScoringCalibration ResolveCalibration(const common::SLanguageProfile& language,
				const std::string& calibrationDir, bool* fallback = nullptr);
		}
	}
}
