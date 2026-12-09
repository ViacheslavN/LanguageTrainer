#pragma once

#include "LanguageModel.h"

#include <string>

namespace LanguageTrainer
{
	namespace core
	{
		namespace llm
		{
			struct SLanguageModelConfig
			{
				std::string modelFile;          // the GGUF model (UTF-8 path)
				uint32_t threads = 0;           // 0: automatic
				uint32_t contextTokens = 4096;  // the prompt and the answer together
				bool useGpu = false;            // on the graphics card, when the engine can (else, and on a failure, the CPU)
			};

			class ILanguageModelFactory
			{
			public:
				virtual ~ILanguageModelFactory() = default;

				// Loads the model into memory (seconds; gigabytes). Throws CommonLib::CExcBase.
				virtual ILanguageModelPtr Create(const SLanguageModelConfig& config) = 0;
			};

			typedef std::shared_ptr<ILanguageModelFactory> ILanguageModelFactoryPtr;

			// llama.cpp in-process, on the CPU; null when the build has no llama.cpp.
			// One completion at a time per model (later calls wait).
			ILanguageModelFactoryPtr CreateLlamaFactory();

			// The graphics card llama.cpp can run on ("NVIDIA GeForce RTX 4070"); empty when it
			// cannot use one: the build has no llama.cpp, its ggml has no GPU backend (vcpkg:
			// ggml[vulkan]), or the computer has no suitable card.
			std::string GetGpuName();

			// The answer without a thinking model's reasoning: "<think> ... </think>" blocks are
			// removed (an unfinished one to the end of the text), and the ends trimmed.
			std::string StripThinking(const std::string& text);
		}
	}
}
