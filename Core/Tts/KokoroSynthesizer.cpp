// Kokoro on ONNX Runtime: the reference KPipeline + KModel.forward around the exported graph.
//   phonemes -> input_ids = [0, vocab[p] for p in phonemes if p in vocab, 0]
//   style    = voice pack row len(phonemes) - 1
//   output   = 24 kHz waveform, the chunks concatenated

#include "KokoroSynthesizer.h"
#include "English/KokoroText.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <unordered_map>

namespace LanguageTrainer
{
	namespace core
	{
		namespace tts
		{
			namespace
			{
				const size_t StyleSize = 256;

				// Kokoro v1.0 config.json "vocab": phoneme -> token id
				const std::unordered_map<char32_t, int64_t>& Vocabulary()
				{
					static const std::unordered_map<char32_t, int64_t> vocab = {
						{0x003B,1}, {0x003A,2}, {0x002C,3}, {0x002E,4}, {0x0021,5}, {0x003F,6}, {0x2014,9}, {0x2026,10}, {0x0022,11},
						{0x0028,12}, {0x0029,13}, {0x201C,14}, {0x201D,15}, {0x0020,16}, {0x0303,17}, {0x02A3,18}, {0x02A5,19},
						{0x02A6,20}, {0x02A8,21}, {0x1D5D,22}, {0xAB67,23}, {0x0041,24}, {0x0049,25}, {0x004F,31}, {0x0051,33},
						{0x0053,35}, {0x0054,36}, {0x0057,39}, {0x0059,41}, {0x1D4A,42}, {0x0061,43}, {0x0062,44}, {0x0063,45},
						{0x0064,46}, {0x0065,47}, {0x0066,48}, {0x0068,50}, {0x0069,51}, {0x006A,52}, {0x006B,53}, {0x006C,54},
						{0x006D,55}, {0x006E,56}, {0x006F,57}, {0x0070,58}, {0x0071,59}, {0x0072,60}, {0x0073,61}, {0x0074,62},
						{0x0075,63}, {0x0076,64}, {0x0077,65}, {0x0078,66}, {0x0079,67}, {0x007A,68}, {0x0251,69}, {0x0250,70},
						{0x0252,71}, {0x00E6,72}, {0x03B2,75}, {0x0254,76}, {0x0255,77}, {0x00E7,78}, {0x0256,80}, {0x00F0,81},
						{0x02A4,82}, {0x0259,83}, {0x025A,85}, {0x025B,86}, {0x025C,87}, {0x025F,90}, {0x0261,92}, {0x0265,99},
						{0x0268,101}, {0x026A,102}, {0x029D,103}, {0x026F,110}, {0x0270,111}, {0x014B,112}, {0x0273,113},
						{0x0272,114}, {0x0274,115}, {0x00F8,116}, {0x0278,118}, {0x03B8,119}, {0x0153,120}, {0x0279,123},
						{0x027E,125}, {0x027B,126}, {0x0281,128}, {0x027D,129}, {0x0282,130}, {0x0283,131}, {0x0288,132},
						{0x02A7,133}, {0x028A,135}, {0x028B,136}, {0x028C,138}, {0x0263,139}, {0x0264,140}, {0x03C7,142},
						{0x028E,143}, {0x0292,147}, {0x0294,148}, {0x02C8,156}, {0x02CC,157}, {0x02D0,158}, {0x02B0,162},
						{0x02B2,164}, {0x2193,169}, {0x2192,171}, {0x2197,172}, {0x2198,173}, {0x1D7B,177} };
					return vocab;
				}

				struct SVoiceInfo
				{
					const char* id;
					const char* name;
					const char* accent;
				};

				const SVoiceInfo KnownVoices[] = {
					{ "af_heart", "Heart (US female)", "american" }, { "af_bella", "Bella (US female)", "american" },
					{ "af_nicole", "Nicole (US female)", "american" }, { "af_sarah", "Sarah (US female)", "american" },
					{ "af_sky", "Sky (US female)", "american" }, { "am_adam", "Adam (US male)", "american" },
					{ "am_michael", "Michael (US male)", "american" }, { "am_echo", "Echo (US male)", "american" },
					{ "am_eric", "Eric (US male)", "american" }, { "am_liam", "Liam (US male)", "american" },
					{ "bf_emma", "Emma (UK female)", "british" }, { "bf_alice", "Alice (UK female)", "british" },
					{ "bf_isabella", "Isabella (UK female)", "british" }, { "bf_lily", "Lily (UK female)", "british" },
					{ "bm_george", "George (UK male)", "british" }, { "bm_daniel", "Daniel (UK male)", "british" },
					{ "bm_fable", "Fable (UK male)", "british" }, { "bm_lewis", "Lewis (UK male)", "british" } };

				std::string FindModel(const std::string& modelDir)
				{
					const std::filesystem::path dir = std::filesystem::u8path(modelDir);
					for (const std::filesystem::path& candidate : { dir / "model.onnx", dir / "onnx" / "model.onnx" })
					{
						std::error_code ec;
						if (std::filesystem::exists(candidate, ec))
							return candidate.u8string();
					}
					throw CommonLib::CExcBase("Kokoro: no model.onnx in '{0}'", modelDir);
				}

				std::vector<float> LoadVoice(const std::string& modelDir, const std::string& voice)
				{
					const std::filesystem::path path = std::filesystem::u8path(modelDir) / "voices" / (voice + ".bin");
					std::ifstream stream(path, std::ios::binary | std::ios::ate);
					if (!stream)
						throw CommonLib::CExcBase("Kokoro: the voice '{0}' is not installed ({1})", voice, path.u8string());
					const std::streamsize bytes = stream.tellg();
					if (bytes <= 0 || bytes % std::streamsize(StyleSize * sizeof(float)) != 0)
						throw CommonLib::CExcBase("Kokoro: '{0}' is not a voice file ({1} bytes)", path.u8string(), uint64_t(bytes));
					std::vector<float> pack(size_t(bytes) / sizeof(float));
					stream.seekg(0);
					stream.read(reinterpret_cast<char*>(pack.data()), bytes);
					return pack;
				}

				// The ONNX session and the voice packs, shared by the synthesizers of one factory
				// (American and British use the same model; only the text front end differs).
				class CKokoroModel
				{
				public:
					explicit CKokoroModel(const SKokoroConfig& config)
						: m_modelDir(config.modelDir)
					{
						m_session.reset(new onnx::COnnxSession(FindModel(config.modelDir), config.onnx));
						const onnx::STensorInfo* ids = m_session->FindInput("input_ids");
						m_idsName = ids != nullptr ? "input_ids" : "tokens";   // older exports name it "tokens"
						if (m_session->FindInput(m_idsName) == nullptr || m_session->FindInput("style") == nullptr || m_session->FindInput("speed") == nullptr)
							throw CommonLib::CExcBase("Kokoro: '{0}' does not have the inputs input_ids/tokens, style and speed", m_session->GetModelPath());
						m_idsType = m_session->FindInput(m_idsName)->type;
						m_speedType = m_session->FindInput("speed")->type;
						if (m_session->GetOutputs().empty())
							throw CommonLib::CExcBase("Kokoro: '{0}' has no output", m_session->GetModelPath());
						m_outputName = m_session->GetOutputs()[0].name;
					}

					const std::string& GetModelDir() const { return m_modelDir; }

					// Loaded once; the vectors stay valid (entries are never removed).
					const std::vector<float>& Voice(const std::string& voice)
					{
						std::lock_guard<std::mutex> lock(m_voicesMutex);
						auto found = m_voices.find(voice);
						if (found == m_voices.end())
							found = m_voices.emplace(voice, LoadVoice(m_modelDir, voice)).first;
						return found->second;
					}

					// ONNX Runtime's Run may be called from several threads.
					std::vector<float> Run(const std::vector<int64_t>& ids, const float* style, float speed)
					{
						std::vector<onnx::SInputTensor> inputs(3);
						std::vector<int32_t> ids32;
						inputs[0].name = m_idsName;
						inputs[0].shape = { 1, int64_t(ids.size()) };
						if (m_idsType == onnx::ETensorType::Int32)
						{
							ids32.assign(ids.begin(), ids.end());
							inputs[0].type = onnx::ETensorType::Int32;
							inputs[0].data = ids32.data();
						}
						else
						{
							inputs[0].type = onnx::ETensorType::Int64;
							inputs[0].data = ids.data();
						}
						inputs[1].name = "style";
						inputs[1].type = onnx::ETensorType::Float;
						inputs[1].data = style;
						inputs[1].shape = { 1, int64_t(StyleSize) };

						// speed: float, or an integer in some exports (rounded, at least 1)
						const float speedFloat = speed;
						const int64_t speed64 = (std::max)(int64_t(1), int64_t(std::lround(speed)));
						const int32_t speed32 = int32_t(speed64);
						inputs[2].name = "speed";
						inputs[2].shape = { 1 };
						inputs[2].type = m_speedType == onnx::ETensorType::Other ? onnx::ETensorType::Float : m_speedType;
						inputs[2].data = inputs[2].type == onnx::ETensorType::Float ? static_cast<const void*>(&speedFloat)
							: inputs[2].type == onnx::ETensorType::Int64 ? static_cast<const void*>(&speed64) : static_cast<const void*>(&speed32);

						std::vector<int64_t> shape;
						return m_session->Run(inputs, m_outputName, shape);
					}

				private:
					std::string m_modelDir;
					std::unique_ptr<onnx::COnnxSession> m_session;
					std::string m_idsName;
					onnx::ETensorType m_idsType = onnx::ETensorType::Int64;
					onnx::ETensorType m_speedType = onnx::ETensorType::Float;
					std::string m_outputName;
					std::mutex m_voicesMutex;
					std::map<std::string, std::vector<float>> m_voices;
				};

				typedef std::shared_ptr<CKokoroModel> CKokoroModelPtr;

				class CKokoroSynthesizer : public ISpeechSynthesizer
				{
				public:
					CKokoroSynthesizer(const SKokoroConfig& config, CKokoroModelPtr model, const common::SLanguageProfile& language,
						bool british, common::IProgressListener* progress)
						: m_model(std::move(model))
						, m_british(british)
						, m_defaultVoice(!language.ttsVoice.empty() ? language.ttsVoice : (british ? "bf_emma" : "af_heart"))
					{
						if (progress != nullptr)
							progress->OnProgress("Kokoro text front end", 0, 2);
						m_frontEnd.reset(new english::CKokoroEnglishFrontEnd(british, config.misakiDataDir, config.espeak));

						if (progress != nullptr)
							progress->OnProgress("Kokoro warm-up", 1, 2);
						SSynthesisOptions warmUp;
						Synthesize("Hi.", warmUp, nullptr);   // the reference's tts_warmup
						if (progress != nullptr)
							progress->OnProgress("Kokoro ready", 2, 2);
					}

					std::string GetBackendName() const override { return "Kokoro-82M v1.0 (ONNX)"; }

					std::vector<SVoice> GetVoices() const override
					{
						std::vector<SVoice> voices;
						for (const SVoice& voice : GetKokoroVoices())
						{
							std::error_code ec;
							if ((voice.accent == "british") == m_british
								&& std::filesystem::exists(std::filesystem::u8path(m_model->GetModelDir()) / "voices" / (voice.id + ".bin"), ec))
								voices.push_back(voice);
						}
						return voices;
					}

					audio::SAudioClipPtr Synthesize(const std::string& text, const SSynthesisOptions& options, const common::ICancelToken* cancel) override
					{
						std::lock_guard<std::mutex> lock(m_mutex);   // the front end is not thread-safe
						const std::string voice = options.voiceId.empty() ? m_defaultVoice : options.voiceId;
						const std::vector<float>& pack = m_model->Voice(voice);
						const size_t rows = pack.size() / StyleSize;
						const std::unordered_map<char32_t, int64_t>& vocab = Vocabulary();

						std::vector<float> audio;
						for (const english::SKokoroChunk& chunk : m_frontEnd->Phonemize(text))
						{
							if (common::IsCancelled(cancel))
								return nullptr;
							std::vector<int64_t> ids = { 0 };
							for (char32_t c : english::FromUtf8(chunk.phonemes))
							{
								const auto found = vocab.find(c);
								if (found != vocab.end())
									ids.push_back(found->second);
							}
							ids.push_back(0);
							const size_t row = (std::min)(chunk.phonemeCount == 0 ? size_t(0) : chunk.phonemeCount - 1, rows - 1);
							std::vector<float> chunkAudio = m_model->Run(ids, &pack[row * StyleSize], options.speed);
							audio.insert(audio.end(), chunkAudio.begin(), chunkAudio.end());
						}
						if (common::IsCancelled(cancel))
							return nullptr;
						return std::make_shared<audio::SAudioClip>(std::move(audio), audio::SAudioFormat(KokoroSampleRate, 1));
					}

				private:
					CKokoroModelPtr m_model;
					bool m_british;
					std::string m_defaultVoice;
					std::unique_ptr<english::CKokoroEnglishFrontEnd> m_frontEnd;
					std::mutex m_mutex;
				};

				class CKokoroFactory : public ISpeechSynthesizerFactory
				{
				public:
					explicit CKokoroFactory(const SKokoroConfig& config) : m_config(config) {}

					ISpeechSynthesizerPtr CreateSynthesizer(const common::SLanguageProfile& language, common::IProgressListener* progress) override
					{
						if (language.languageCode != "en" || !(language.ttsBackend.empty() || language.ttsBackend == "kokoro"))
							throw CommonLib::CExcBase("Kokoro: language '{0}' ({1}, backend '{2}') is not supported", language.id,
								language.languageCode, language.ttsBackend);
						const bool british = language.espeakVoice == "en-gb";
						return std::make_shared<CKokoroSynthesizer>(m_config, Model(progress), language, british, progress);
					}

				private:
					// The model is loaded by the first synthesizer and shared while any of them lives.
					CKokoroModelPtr Model(common::IProgressListener* progress)
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						CKokoroModelPtr model = m_model.lock();
						if (!model)
						{
							if (progress != nullptr)
								progress->OnProgress("Kokoro model", 0, 1);
							model = std::make_shared<CKokoroModel>(m_config);
							m_model = model;
						}
						return model;
					}

				private:
					SKokoroConfig m_config;
					std::mutex m_mutex;
					std::weak_ptr<CKokoroModel> m_model;
				};
			}

			std::vector<SVoice> GetKokoroVoices()
			{
				std::vector<SVoice> voices;
				for (const SVoiceInfo& info : KnownVoices)
				{
					SVoice voice;
					voice.id = info.id;
					voice.name = info.name;
					voice.languageCode = "en";
					voice.accent = info.accent;
					voices.push_back(voice);
				}
				return voices;
			}

			ISpeechSynthesizerFactoryPtr CreateKokoroSynthesizerFactory(const SKokoroConfig& config)
			{
				return std::make_shared<CKokoroFactory>(config);
			}
		}
	}
}
