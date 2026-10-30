#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace LanguageTrainer
{
	namespace core
	{
		namespace common
		{
			// Progress of a long operation (model download, model loading).
			// Called on the worker thread doing the work; a UI marshals it itself.
			class IProgressListener
			{
			public:
				virtual ~IProgressListener() = default;

				// 'stage' names the current step ("Kokoro TTS", "wav2vec2"). 'total' is 0
				// when the size is unknown.
				virtual void OnProgress(const std::string& stage, uint64_t done, uint64_t total) = 0;
			};
		}
	}
}
