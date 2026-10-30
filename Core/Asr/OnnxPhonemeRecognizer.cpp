#include "OnnxPhonemeRecognizer.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include "nlohmann/json.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace LanguageTrainer
{
	namespace core
	{
		namespace asr
		{
			namespace
			{
				namespace fs = std::filesystem;

				fs::path FromUtf8(const std::string& path)
				{
					return fs::u8path(path);
				}

				std::string ToUtf8(const fs::path& path)
				{
					return path.u8string();
				}

				nlohmann::json ReadJson(const fs::path& path)
				{
					std::ifstream stream(path, std::ios::binary);
					if (!stream)
						throw CommonLib::CExcBase("PhonemeRecognizer: cannot open '{0}'", ToUtf8(path));
					try
					{
						return nlohmann::json::parse(stream);
					}
					catch (const nlohmann::json::exception& exc)
					{
						throw CommonLib::CExcBase("PhonemeRecognizer: '{0}' is not valid JSON: {1}", ToUtf8(path), std::string(exc.what()));
					}
				}

				onnx::EOnnxProvider ToOnnxProvider(EExecutionProvider provider)
				{
					switch (provider)
					{
					case EExecutionProvider::Cuda:
						return onnx::EOnnxProvider::Cuda;
					case EExecutionProvider::DirectML:
						return onnx::EOnnxProvider::DirectML;
					default:
						return onnx::EOnnxProvider::Cpu;
					}
				}
			}

			COnnxPhonemeRecognizer::COnnxPhonemeRecognizer(const SRecognizerConfig& config)
				: m_config(config)
			{
				// Locate the files: a directory from the export script, or model.onnx itself.
				fs::path modelFile = FromUtf8(config.modelPath);
				std::error_code error;
				if (fs::is_directory(modelFile, error))
					modelFile /= "model.onnx";
				const fs::path directory = modelFile.parent_path();
				if (!fs::is_regular_file(modelFile, error))
					throw CommonLib::CExcBase("PhonemeRecognizer: model file '{0}' does not exist", ToUtf8(modelFile));

				const fs::path vocabFile = config.vocabularyPath.empty() ? directory / "vocab.json" : FromUtf8(config.vocabularyPath);
				const fs::path infoFile = directory / "model.json";

				// model.json is optional (defaults above), vocab.json is not.
				nlohmann::json info;
				if (fs::is_regular_file(infoFile, error))
					info = ReadJson(infoFile);
				const nlohmann::json vocab = ReadJson(vocabFile);
				if (!vocab.is_object() || vocab.empty())
					throw CommonLib::CExcBase("PhonemeRecognizer: '{0}' has no tokens", ToUtf8(vocabFile));

				try
				{
					m_info.name = info.value("model", ToUtf8(modelFile.parent_path().filename()));
					m_info.sampleRate = info.value("sample_rate", m_info.sampleRate);
					m_info.frameStride = info.value("frame_stride", m_info.frameStride);
					m_info.doNormalize = info.value("do_normalize", m_info.doNormalize);
					m_info.inputName = info.value("input", m_info.inputName);
					m_info.outputName = info.value("output", m_info.outputName);

					// vocab.json is token -> id; the decoder wants id -> token.
					int maxId = -1;
					for (auto it = vocab.begin(); it != vocab.end(); ++it)
						maxId = (std::max)(maxId, it.value().get<int>());
					m_vocabulary.tokens.assign(size_t(maxId + 1), std::string());
					for (auto it = vocab.begin(); it != vocab.end(); ++it)
					{
						const int id = it.value().get<int>();
						if (id >= 0)
							m_vocabulary.tokens[size_t(id)] = it.key();
					}

					if (info.contains("blank_id") && info["blank_id"].is_number_integer())
						m_vocabulary.blankId = info["blank_id"].get<int>();
					else if (vocab.contains("<pad>"))
						m_vocabulary.blankId = vocab["<pad>"].get<int>();

					m_vocabulary.wordDelimiter = "|";
					if (info.contains("word_delimiter_token"))
					{
						const nlohmann::json& delimiter = info["word_delimiter_token"];
						m_vocabulary.wordDelimiter = delimiter.is_string() ? delimiter.get<std::string>() : std::string();
					}
				}
				catch (const nlohmann::json::exception& exc)
				{
					throw CommonLib::CExcBase("PhonemeRecognizer: unexpected content in '{0}': {1}", ToUtf8(directory), std::string(exc.what()));
				}

				if (m_info.sampleRate != IPhonemeRecognizer::SampleRate)
					throw CommonLib::CExcBase("PhonemeRecognizer: the model expects {0} Hz, the recorder delivers 16000 Hz", m_info.sampleRate);

				onnx::SOnnxSessionOptions options;
				options.provider = ToOnnxProvider(config.provider);
				options.intraOpThreads = config.threads;
				m_session = std::make_shared<onnx::COnnxSession>(ToUtf8(modelFile), options);

				bool hasInput = false, hasOutput = false;
				for (const onnx::STensorInfo& input : m_session->GetInputs())
					hasInput = hasInput || input.name == m_info.inputName;
				for (const onnx::STensorInfo& output : m_session->GetOutputs())
					hasOutput = hasOutput || output.name == m_info.outputName;
				if (!hasInput || !hasOutput)
					throw CommonLib::CExcBase("PhonemeRecognizer: '{0}' has no '{1}' input or '{2}' output", ToUtf8(modelFile), m_info.inputName, m_info.outputName);
			}

			std::string COnnxPhonemeRecognizer::GetModelName() const
			{
				return m_info.name;
			}

			SRecognitionResult COnnxPhonemeRecognizer::Recognize(const float* samples, size_t count, const common::ICancelToken* cancel)
			{
				SRecognitionResult result;
				result.frameSeconds = double(m_info.frameStride) / double(m_info.sampleRate);
				result.durationSeconds = double(count) / double(m_info.sampleRate);
				if (samples == nullptr || count < MinSamples || common::IsCancelled(cancel))
					return result;

				std::lock_guard<std::mutex> lock(m_runMutex);
				const auto started = std::chrono::steady_clock::now();

				const float* input = samples;
				if (m_info.doNormalize)
				{
					NormalizeWaveform(samples, count, m_normalized);
					input = m_normalized.data();
				}

				std::vector<int64_t> outShape;
				const std::vector<float> logits = m_session->Run(m_info.inputName, input, { 1, int64_t(count) }, m_info.outputName, outShape);
				if (outShape.size() != 3 || outShape[0] != 1 || outShape[2] <= 0)
					throw CommonLib::CExcBase("PhonemeRecognizer: unexpected logits shape (rank {0})", uint32_t(outShape.size()));

				const size_t frames = size_t(outShape[1]);
				const size_t vocabSize = size_t(outShape[2]);
				if (vocabSize < m_vocabulary.tokens.size())
					throw CommonLib::CExcBase("PhonemeRecognizer: the model has {0} outputs but the vocabulary {1} tokens", uint32_t(vocabSize), uint32_t(m_vocabulary.tokens.size()));

				if (common::IsCancelled(cancel))
					return result;

				TRecognizedPhones phones = DecodeGreedyCtc(logits.data(), frames, vocabSize, m_vocabulary);
				if (m_config.minConfidence > 0.0f)
				{
					TRecognizedPhones kept;
					for (SRecognizedPhone& phone : phones)
					{
						if (phone.confidence >= m_config.minConfidence)
							kept.push_back(std::move(phone));
					}
					phones.swap(kept);
				}
				result.phones = std::move(phones);
				result.processingSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
				return result;
			}

			void COnnxPhonemeRecognizer::WarmUp()
			{
				// One second of quiet noise: shapes like a real call, so ONNX Runtime sets up
				// its kernels and buffers now rather than on the user's first phrase.
				std::vector<float> noise(m_info.sampleRate);
				uint32_t state = 12345;
				for (float& value : noise)
				{
					state = state * 1664525u + 1013904223u;
					value = (float(state >> 8) / float(1u << 24) - 0.5f) * 0.01f;
				}
				Recognize(noise.data(), noise.size(), nullptr);
			}
		}
	}
}
