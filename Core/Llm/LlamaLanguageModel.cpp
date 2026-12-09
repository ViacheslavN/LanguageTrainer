#include "LlamaLanguageModel.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <algorithm>
#include <mutex>
#include <thread>

#ifdef LANGUAGETRAINER_HAVE_LLAMA
#include <llama.h>
#endif

namespace LanguageTrainer
{
	namespace core
	{
		namespace llm
		{
			std::string StripThinking(const std::string& text)
			{
				static const char* const Open = "<think>";
				static const char* const Close = "</think>";
				std::string answer;
				size_t pos = 0;
				for (;;)
				{
					const size_t open = text.find(Open, pos);
					if (open == std::string::npos)
					{
						answer += text.substr(pos);
						break;
					}
					answer += text.substr(pos, open - pos);
					const size_t close = text.find(Close, open);
					if (close == std::string::npos)
						break;   // the reasoning never ended: nothing after it is an answer
					pos = close + std::char_traits<char>::length(Close);
				}
				const char* const spaces = " \t\r\n";
				const size_t first = answer.find_first_not_of(spaces);
				if (first == std::string::npos)
					return std::string();
				return answer.substr(first, answer.find_last_not_of(spaces) - first + 1);
			}

#ifdef LANGUAGETRAINER_HAVE_LLAMA
			namespace
			{
				void SilentLog(enum ggml_log_level, const char*, void*)
				{
				}

				const char* RoleName(EChatRole role)
				{
					switch (role)
					{
					case EChatRole::System: return "system";
					case EChatRole::Assistant: return "assistant";
					default: return "user";
					}
				}

				void InitBackend()
				{
					static std::once_flag backend;
					std::call_once(backend, []()
					{
						llama_log_set(SilentLog, nullptr);   // it prints the model's details to stderr
						llama_backend_init();
					});
				}

				class CLlamaLanguageModel final : public ILanguageModel
				{
				public:
					explicit CLlamaLanguageModel(const SLanguageModelConfig& config)
					{
						InitBackend();
						// On the graphics card when asked and possible; a card that cannot take the
						// model (too little memory, a driver that fails) leaves the CPU.
						if (config.useGpu && llama_supports_gpu_offload() && Load(config, true))
						{
							m_onGpu = true;
							return;
						}
						if (!Load(config, false))
							throw CommonLib::CExcBase(m_contextFailed ? "Language model: not enough memory for the model {0}"
								: "Language model: cannot load the model {0}", config.modelFile);
					}

					~CLlamaLanguageModel() override
					{
						Free();
					}

					std::string GetName() const override { return m_onGpu ? m_name + " (GPU)" : m_name; }
					bool IsReady() override { return true; }

				private:
					void Free()
					{
						if (m_context != nullptr)
							llama_free(m_context);
						if (m_model != nullptr)
							llama_model_free(m_model);
						m_context = nullptr;
						m_model = nullptr;
					}

					// Loads the model and makes its context; false (and nothing kept) when it fails.
					bool Load(const SLanguageModelConfig& config, bool gpu)
					{
						llama_model_params modelParams = llama_model_default_params();
						modelParams.n_gpu_layers = gpu ? 999 : 0;   // all the layers, or none
						m_model = llama_model_load_from_file(config.modelFile.c_str(), modelParams);
						if (m_model == nullptr)
							return false;

						unsigned threads = config.threads;
						if (threads == 0)
						{
							// one thread a physical core (about half of the logical ones), up to 16:
							// more does not make these models faster
							const unsigned logical = (std::max)(1u, std::thread::hardware_concurrency());
							threads = logical <= 4 ? logical : (std::min)(16u, logical / 2);
						}
						llama_context_params contextParams = llama_context_default_params();
						contextParams.n_ctx = config.contextTokens;
						contextParams.n_batch = (std::min)(config.contextTokens, uint32_t(BatchTokens));
						contextParams.n_threads = int32_t(threads);
						contextParams.n_threads_batch = int32_t(threads);
						if (!gpu)
						{
							contextParams.offload_kqv = false;   // nothing of it on a card
							contextParams.op_offload = false;
						}
						m_context = llama_init_from_model(m_model, contextParams);
						if (m_context == nullptr)
						{
							llama_model_free(m_model);
							m_model = nullptr;
							m_contextFailed = true;
							return false;
						}
						const size_t slash = config.modelFile.find_last_of("/\\");
						m_name = slash == std::string::npos ? config.modelFile : config.modelFile.substr(slash + 1);
						return true;
					}

				public:

					std::string Complete(const std::vector<SChatMessage>& messages, const SGenerationParams& params,
						const common::ICancelToken* cancel) override
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (common::IsCancelled(cancel))
							return std::string();
						const llama_vocab* vocab = llama_model_get_vocab(m_model);

						// -- the prompt, in the model's own chat format --
						std::vector<std::string> contents;
						for (size_t i = 0; i < messages.size(); ++i)
						{
							std::string content = messages[i].content;
							// Qwen's switch: without it a thinking model reasons first and spends the answer on it
							if (params.disableThinking && i + 1 == messages.size() && messages[i].role == EChatRole::User)
								content += " /no_think";
							contents.push_back(content);
						}
						std::vector<llama_chat_message> chat;
						for (size_t i = 0; i < messages.size(); ++i)
							chat.push_back({ RoleName(messages[i].role), contents[i].c_str() });
						const char* chatTemplate = llama_model_chat_template(m_model, nullptr);
						std::vector<char> formatted(4096);
						int32_t length = llama_chat_apply_template(chatTemplate, chat.data(), chat.size(), true, formatted.data(), int32_t(formatted.size()));
						if (length > int32_t(formatted.size()))
						{
							formatted.resize(size_t(length));
							length = llama_chat_apply_template(chatTemplate, chat.data(), chat.size(), true, formatted.data(), int32_t(formatted.size()));
						}
						std::string prompt;
						if (length >= 0)
							prompt.assign(formatted.data(), size_t(length));
						else
						{
							// a template this llama.cpp does not know: ChatML, the commonest
							for (size_t i = 0; i < messages.size(); ++i)
								prompt += std::string("<|im_start|>") + RoleName(messages[i].role) + "\n" + contents[i] + "<|im_end|>\n";
							prompt += "<|im_start|>assistant\n";
						}

						const int32_t count = -llama_tokenize(vocab, prompt.c_str(), int32_t(prompt.size()), nullptr, 0, true, true);
						if (count <= 0)
							throw CommonLib::CExcBase("Language model: the prompt could not be read");
						std::vector<llama_token> tokens(size_t(count), 0);
						if (llama_tokenize(vocab, prompt.c_str(), int32_t(prompt.size()), tokens.data(), count, true, true) < 0)
							throw CommonLib::CExcBase("Language model: the prompt could not be read");
						const uint32_t room = llama_n_ctx(m_context);
						if (uint32_t(count) + params.maxTokens > room)
							throw CommonLib::CExcBase("The text is too long for the language model ({0} tokens of {1})", count, room);

						// -- a fresh context, the prompt, then token by token --
						llama_memory_clear(llama_get_memory(m_context), true);
						SCall call;
						call.cancel = cancel;
						llama_set_abort_callback(m_context, &OnAbort, &call);

						llama_sampler* sampler = llama_sampler_chain_init(llama_sampler_chain_default_params());
						if (params.temperature <= 0.0f)
							llama_sampler_chain_add(sampler, llama_sampler_init_greedy());
						else
						{
							llama_sampler_chain_add(sampler, llama_sampler_init_top_p(params.topP, 1));
							llama_sampler_chain_add(sampler, llama_sampler_init_temp(params.temperature));
							llama_sampler_chain_add(sampler, llama_sampler_init_dist(LLAMA_DEFAULT_SEED));
						}

						std::string answer;
						std::string failure;
						bool cancelled = false;
						const uint32_t most = uint32_t(count) + params.maxTokens;
						auto report = [&](uint32_t done)
						{
							if (params.progress)
								params.progress(done, most);
						};
						report(0);
						const int32_t batchSize = int32_t(llama_n_batch(m_context));
						for (int32_t at = 0; at < count && failure.empty() && !cancelled; at += batchSize)
						{
							const int32_t part = (std::min)(batchSize, count - at);
							const int32_t result = llama_decode(m_context, llama_batch_get_one(tokens.data() + at, part));
							if (common::IsCancelled(cancel))
								cancelled = true;
							else if (result != 0)
								failure = "Language model: the prompt could not be processed";
							else
								report(uint32_t(at + part));
						}
						for (uint32_t made = 0; made < params.maxTokens && failure.empty() && !cancelled; ++made)
						{
							llama_token token = llama_sampler_sample(sampler, m_context, -1);
							if (llama_vocab_is_eog(vocab, token))
								break;
							char piece[256];
							const int32_t size = llama_token_to_piece(vocab, token, piece, int32_t(sizeof(piece)), 0, false);
							if (size > 0)
								answer.append(piece, size_t(size));
							const int32_t result = llama_decode(m_context, llama_batch_get_one(&token, 1));
							if (common::IsCancelled(cancel))
								cancelled = true;
							else if (result != 0)
								failure = "Language model: the answer could not be continued";
							else
								report(uint32_t(count) + made + 1);
						}
						llama_sampler_free(sampler);
						llama_set_abort_callback(m_context, nullptr, nullptr);

						if (cancelled)
							return std::string();
						if (!failure.empty())
							throw CommonLib::CExcBase(failure);
						return StripThinking(answer);
					}

				private:
					enum { BatchTokens = 512 };

					struct SCall
					{
						const common::ICancelToken* cancel = nullptr;
					};

					static bool OnAbort(void* userData)
					{
						return common::IsCancelled(static_cast<const SCall*>(userData)->cancel);
					}

				private:
					llama_model* m_model = nullptr;
					llama_context* m_context = nullptr;
					bool m_contextFailed = false;   // the model loaded, its context could not be made
					bool m_onGpu = false;
					std::string m_name;
					std::mutex m_mutex;
				};

				class CLlamaFactory final : public ILanguageModelFactory
				{
				public:
					ILanguageModelPtr Create(const SLanguageModelConfig& config) override
					{
						return std::make_shared<CLlamaLanguageModel>(config);
					}
				};
			}

			ILanguageModelFactoryPtr CreateLlamaFactory()
			{
				return std::make_shared<CLlamaFactory>();
			}

			std::string GetGpuName()
			{
				InitBackend();
				if (!llama_supports_gpu_offload())
					return std::string();
				std::string integrated;
				for (size_t i = 0; i < ggml_backend_dev_count(); ++i)
				{
					const ggml_backend_dev_t device = ggml_backend_dev_get(i);
					const enum ggml_backend_dev_type type = ggml_backend_dev_type(device);
					const char* description = ggml_backend_dev_description(device);
					const std::string name = description != nullptr && description[0] != '\0' ? description : "graphics card";
					if (type == GGML_BACKEND_DEVICE_TYPE_GPU)
						return name;
					if (type == GGML_BACKEND_DEVICE_TYPE_IGPU && integrated.empty())
						integrated = name;
				}
				return integrated;
			}
#else
			std::string GetGpuName()
			{
				return std::string();
			}

			ILanguageModelFactoryPtr CreateLlamaFactory()
			{
				return nullptr;
			}
#endif
		}
	}
}
