#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Ort
{
	struct Session;
}

namespace LanguageTrainer
{
	namespace core
	{
		namespace onnx
		{
			enum class EOnnxProvider
			{
				Cpu,
				DirectML,   // needs the DirectML build of ONNX Runtime
				Cuda        // needs the CUDA build and onnxruntime_providers_cuda.dll
			};

			struct SOnnxSessionOptions
			{
				EOnnxProvider provider = EOnnxProvider::Cpu;
				uint32_t intraOpThreads = 0;    // 0: ONNX Runtime default (one per physical core)
				uint32_t interOpThreads = 1;    // the graphs here are sequential
				bool fullOptimization = true;   // ORT_ENABLE_ALL
			};

			enum class ETensorType
			{
				Other,
				Float,
				Int64,
				Int32
			};

			struct STensorInfo
			{
				std::string name;
				std::vector<int64_t> shape;     // -1 for dynamic dimensions
				ETensorType type = ETensorType::Other;
			};

			// One input of Run(): the caller's buffer, not copied (float, int64_t or int32_t data).
			struct SInputTensor
			{
				std::string name;
				ETensorType type = ETensorType::Float;
				const void* data = nullptr;
				std::vector<int64_t> shape;
			};

			// One ONNX model, loaded once. Run() may be called from several threads, but
			// the callers here use one worker each. Errors throw CommonLib::CExcBase.
			// All sessions share one process-wide Ort::Env.
			class COnnxSession
			{
			public:
				COnnxSession(const std::string& modelPath, const SOnnxSessionOptions& options);
				~COnnxSession();

				COnnxSession(const COnnxSession&) = delete;
				COnnxSession& operator=(const COnnxSession&) = delete;

				const std::string& GetModelPath() const { return m_modelPath; }
				const std::vector<STensorInfo>& GetInputs() const { return m_inputs; }
				const std::vector<STensorInfo>& GetOutputs() const { return m_outputs; }

				// Empty when the requested provider was used; otherwise why the session
				// fell back to the CPU ("DirectML is not in this ONNX Runtime build").
				const std::string& GetProviderNote() const { return m_providerNote; }
				EOnnxProvider GetProvider() const { return m_provider; }

				// One float input, one float output. Returns the output; its shape goes to outShape.
				std::vector<float> Run(const std::string& inputName, const float* data, const std::vector<int64_t>& shape,
					const std::string& outputName, std::vector<int64_t>& outShape);

				// Several inputs of any supported type, one float output.
				std::vector<float> Run(const std::vector<SInputTensor>& inputs, const std::string& outputName, std::vector<int64_t>& outShape);

				const STensorInfo* FindInput(const std::string& name) const;   // nullptr if the model has none

				static std::string GetRuntimeVersion();
				static std::vector<std::string> GetAvailableProviders();   // as ONNX Runtime names them

			private:
				std::string m_modelPath;
				std::unique_ptr<Ort::Session> m_session;
				std::vector<STensorInfo> m_inputs;
				std::vector<STensorInfo> m_outputs;
				EOnnxProvider m_provider = EOnnxProvider::Cpu;
				std::string m_providerNote;
			};

			typedef std::shared_ptr<COnnxSession> COnnxSessionPtr;
		}
	}
}
