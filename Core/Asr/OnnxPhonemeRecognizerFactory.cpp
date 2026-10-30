#include "OnnxPhonemeRecognizerFactory.h"
#include "OnnxPhonemeRecognizer.h"

#include "Core/Onnx/OnnxSession.h"

#include <algorithm>

namespace LanguageTrainer
{
	namespace core
	{
		namespace asr
		{
			namespace
			{
				class COnnxPhonemeRecognizerFactory final : public IPhonemeRecognizerFactory
				{
				public:
					std::vector<EExecutionProvider> GetAvailableProviders() const override
					{
						std::vector<EExecutionProvider> result{ EExecutionProvider::Cpu };
						const std::vector<std::string> names = onnx::COnnxSession::GetAvailableProviders();
						auto has = [&names](const char* name) { return std::find(names.begin(), names.end(), name) != names.end(); };
						// DirectML and CoreML are listed by their builds, but COnnxSession only
						// attaches CUDA so far; report what will actually be used.
						if (has("CUDAExecutionProvider"))
							result.push_back(EExecutionProvider::Cuda);
						return result;
					}

					IPhonemeRecognizerPtr CreateRecognizer(const SRecognizerConfig& config) override
					{
						return std::make_shared<COnnxPhonemeRecognizer>(config);
					}
				};
			}

			IPhonemeRecognizerFactoryPtr CreateOnnxPhonemeRecognizerFactory()
			{
				return std::make_shared<COnnxPhonemeRecognizerFactory>();
			}
		}
	}
}
