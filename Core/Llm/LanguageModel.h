#pragma once

#include "Core/Common/Cancel.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace llm
		{
			enum class EChatRole
			{
				System,
				User,
				Assistant
			};

			struct SChatMessage
			{
				EChatRole role = EChatRole::User;
				std::string content;
			};

			struct SGenerationParams
			{
				float temperature = 0.7f;   // reference PHRASE_GEN_*: 0.7 / 0.9 for the small model
				float topP = 0.9f;
				uint32_t maxTokens = 64;
				bool disableThinking = true; // thinking models otherwise spend the budget on reasoning
				// Called from Complete() as it works: tokens processed (the prompt, then the
				// answer) of the most there can be (the prompt + maxTokens). An answer usually
				// ends before its limit, so 'done' stops short of 'total'.
				std::function<void(uint32_t done, uint32_t total)> progress;
			};

			// One chat completion against a local model (llama.cpp in-process, or an
			// OpenAI-compatible server: llama-server, LM Studio). Blocking; worker thread.
			class ILanguageModel
			{
			public:
				virtual ~ILanguageModel() = default;

				virtual std::string GetName() const = 0;
				virtual bool IsReady() = 0;   // the model or the server answers

				// Returns an empty string when cancelled. Throws CommonLib::CExcBase.
				virtual std::string Complete(const std::vector<SChatMessage>& messages, const SGenerationParams& params,
					const common::ICancelToken* cancel) = 0;
			};

			typedef std::shared_ptr<ILanguageModel> ILanguageModelPtr;

			// Lifecycle of a local llama-server process (reference llm_server_ctl.py). A server
			// already answering on the port is adopted and left running on exit.
			class ILlmServer
			{
			public:
				virtual ~ILlmServer() = default;

				// Starts the server with the GGUF model, or adopts a running one; blocks until
				// it answers. Throws CommonLib::CExcBase (port taken by something else, crash).
				virtual void Start(const std::string& modelPath) = 0;
				virtual void Stop() = 0;   // no-op for an adopted server

				virtual bool IsRunning() const = 0;
				virtual bool IsAdopted() const = 0;
				virtual std::string GetBaseUrl() const = 0;   // "http://127.0.0.1:8080/v1"
			};

			typedef std::shared_ptr<ILlmServer> ILlmServerPtr;
		}
	}
}
