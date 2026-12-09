#include "SpeechToText.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <algorithm>
#include <mutex>
#include <thread>

#ifdef LANGUAGETRAINER_HAVE_WHISPER
#include <whisper.h>
#endif

namespace LanguageTrainer
{
	namespace core
	{
		namespace stt
		{
			std::string CleanTranscriptText(const std::string& text)
			{
				std::string clean;
				char closing = 0;      // inside [..], (..) or *..*: the character that ends it
				for (char c : text)
				{
					if (closing != 0)
					{
						if (c == closing)
							closing = 0;
						continue;
					}
					if (c == '[' || c == '(' || c == '*')
					{
						closing = c == '[' ? ']' : c == '(' ? ')' : '*';
						continue;
					}
					const bool space = c == ' ' || c == '\t' || c == '\n' || c == '\r';
					if (space)
					{
						if (!clean.empty() && clean.back() != ' ')
							clean += ' ';
					}
					else
						clean += c;
				}
				while (!clean.empty() && clean.back() == ' ')
					clean.pop_back();
				return clean;
			}

#ifdef LANGUAGETRAINER_HAVE_WHISPER
			namespace
			{
				void SilentLog(enum ggml_log_level, const char*, void*)
				{
				}

				class CWhisperSpeechToText final : public ISpeechToText
				{
				public:
					explicit CWhisperSpeechToText(const SSpeechToTextConfig& config)
						: m_threads(config.threads)
					{
						whisper_log_set(SilentLog, nullptr);   // it prints the model's details to stderr
						whisper_context_params params = whisper_context_default_params();
						// on the graphics card when asked; a ggml without a GPU backend runs on the CPU
						// anyway, and a card that fails leaves the CPU
						params.use_gpu = config.useGpu;
						m_context = whisper_init_from_file_with_params(config.modelFile.c_str(), params);
						if (m_context == nullptr && config.useGpu)
						{
							params.use_gpu = false;
							m_context = whisper_init_from_file_with_params(config.modelFile.c_str(), params);
						}
						if (m_context == nullptr)
							throw CommonLib::CExcBase("Speech to text: cannot load the model {0}", config.modelFile);
					}

					~CWhisperSpeechToText() override
					{
						whisper_free(m_context);
					}

					std::string GetBackendName() const override { return "whisper.cpp"; }

					STranscript Transcribe(const std::vector<float>& samples, const std::string& languageCode,
						common::IProgressListener* progress, const common::ICancelToken* cancel) override
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						STranscript transcript;
						if (samples.empty() || common::IsCancelled(cancel))
							return transcript;

						SCall call;
						call.progress = progress;
						call.cancel = cancel;

						whisper_full_params params = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
						unsigned threads = m_threads;
						if (threads == 0)
						{
							// one thread a physical core (about half of the logical ones), up to 16:
							// more does not make these models faster
							const unsigned logical = (std::max)(1u, std::thread::hardware_concurrency());
							threads = logical <= 4 ? logical : (std::min)(16u, logical / 2);
						}
						params.n_threads = int(threads);
						params.print_progress = false;
						params.print_realtime = false;
						params.print_timestamps = false;
						params.print_special = false;
						params.translate = false;
						params.no_context = true;          // a slip in one part does not colour the next
						params.suppress_blank = true;
						// an English-only model knows no other language; empty: detect
						const bool multilingual = whisper_is_multilingual(m_context) != 0;
						const std::string language = !multilingual ? "en" : languageCode.empty() ? "auto" : languageCode;
						params.language = language.c_str();
						params.progress_callback = &OnProgress;
						params.progress_callback_user_data = &call;
						params.abort_callback = &OnAbort;
						params.abort_callback_user_data = &call;

						const int result = whisper_full(m_context, params, samples.data(), int(samples.size()));
						if (common::IsCancelled(cancel))
							return STranscript();
						if (result != 0)
							throw CommonLib::CExcBase("Speech to text: the recording could not be transcribed (code {0})", result);

						const int count = whisper_full_n_segments(m_context);
						for (int i = 0; i < count; ++i)
						{
							const char* text = whisper_full_get_segment_text(m_context, i);
							STranscriptSegment segment;
							segment.text = CleanTranscriptText(text != nullptr ? text : "");
							if (segment.text.empty())
								continue;
							segment.startSeconds = double(whisper_full_get_segment_t0(m_context, i)) / 100.0;   // 10 ms units
							segment.endSeconds = double(whisper_full_get_segment_t1(m_context, i)) / 100.0;
							if (!transcript.text.empty())
								transcript.text += ' ';
							transcript.text += segment.text;
							transcript.segments.push_back(segment);
						}
						return transcript;
					}

				private:
					struct SCall
					{
						common::IProgressListener* progress = nullptr;
						const common::ICancelToken* cancel = nullptr;
					};

					static void OnProgress(whisper_context*, whisper_state*, int percent, void* userData)
					{
						const SCall* call = static_cast<const SCall*>(userData);
						if (call->progress != nullptr)
							call->progress->OnProgress("Speech to text", uint64_t((std::min)(100, (std::max)(0, percent))), 100);
					}

					static bool OnAbort(void* userData)
					{
						return common::IsCancelled(static_cast<const SCall*>(userData)->cancel);
					}

				private:
					whisper_context* m_context = nullptr;
					uint32_t m_threads = 0;
					std::mutex m_mutex;
				};

				class CWhisperFactory final : public ISpeechToTextFactory
				{
				public:
					ISpeechToTextPtr Create(const SSpeechToTextConfig& config) override
					{
						return std::make_shared<CWhisperSpeechToText>(config);
					}
				};
			}

			ISpeechToTextFactoryPtr CreateWhisperFactory()
			{
				return std::make_shared<CWhisperFactory>();
			}
#else
			ISpeechToTextFactoryPtr CreateWhisperFactory()
			{
				return nullptr;
			}
#endif
		}
	}
}
