#include "OnnxSession.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <onnxruntime_cxx_api.h>

#include <algorithm>

#ifdef _WIN32
#include "CommonLib/str/StringEncoding.h"
#endif

namespace LanguageTrainer
{
	namespace core
	{
		namespace onnx
		{
			namespace
			{
				// One environment for the process: ONNX Runtime keeps its thread pools and
				// logging there, and creating several is wasteful.
				Ort::Env& Environment()
				{
					static Ort::Env env(ORT_LOGGING_LEVEL_WARNING, "LanguageTrainer");
					return env;
				}

				std::basic_string<ORTCHAR_T> ToOrtPath(const std::string& utf8)
				{
#ifdef _WIN32
					return CommonLib::StringEncoding::str_utf82w_safe(utf8);
#else
					return utf8;
#endif
				}

				std::vector<STensorInfo> DescribeTensors(Ort::Session& session, bool inputs)
				{
					Ort::AllocatorWithDefaultOptions allocator;
					const size_t count = inputs ? session.GetInputCount() : session.GetOutputCount();
					std::vector<STensorInfo> result(count);
					for (size_t i = 0; i < count; ++i)
					{
						Ort::AllocatedStringPtr name = inputs ? session.GetInputNameAllocated(i, allocator)
							: session.GetOutputNameAllocated(i, allocator);
						result[i].name = name.get();
						Ort::TypeInfo type = inputs ? session.GetInputTypeInfo(i) : session.GetOutputTypeInfo(i);
						if (type.GetONNXType() == ONNX_TYPE_TENSOR)
						{
							auto info = type.GetTensorTypeAndShapeInfo();
							result[i].shape = info.GetShape();
							switch (info.GetElementType())
							{
							case ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT: result[i].type = ETensorType::Float; break;
							case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64: result[i].type = ETensorType::Int64; break;
							case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT32: result[i].type = ETensorType::Int32; break;
							default: result[i].type = ETensorType::Other; break;
							}
						}
					}
					return result;
				}

				const char* ProviderName(EOnnxProvider provider)
				{
					switch (provider)
					{
					case EOnnxProvider::Cpu:
						return "CPU";
					case EOnnxProvider::DirectML:
						return "DirectML";
					case EOnnxProvider::Cuda:
						return "CUDA";
					}
					return "unknown";
				}
			}

			COnnxSession::COnnxSession(const std::string& modelPath, const SOnnxSessionOptions& options)
				: m_modelPath(modelPath)
			{
				try
				{
					Ort::SessionOptions sessionOptions;
					if (options.intraOpThreads > 0)
						sessionOptions.SetIntraOpNumThreads(int(options.intraOpThreads));
					sessionOptions.SetInterOpNumThreads(int((std::max)(options.interOpThreads, 1u)));
					sessionOptions.SetExecutionMode(ExecutionMode::ORT_SEQUENTIAL);
					sessionOptions.SetGraphOptimizationLevel(options.fullOptimization
						? GraphOptimizationLevel::ORT_ENABLE_ALL : GraphOptimizationLevel::ORT_ENABLE_BASIC);

					m_provider = EOnnxProvider::Cpu;
					if (options.provider == EOnnxProvider::Cuda)
					{
						try
						{
							OrtCUDAProviderOptions cuda;
							sessionOptions.AppendExecutionProvider_CUDA(cuda);
							m_provider = EOnnxProvider::Cuda;
						}
						catch (const Ort::Exception& exc)
						{
							m_providerNote = std::string("CUDA is not available, using the CPU: ") + exc.what();
						}
					}
					else if (options.provider == EOnnxProvider::DirectML)
					{
						// The DirectML provider is a separate ONNX Runtime package; this build is the CPU one.
						m_providerNote = "DirectML is not in this ONNX Runtime build, using the CPU";
					}

					const std::basic_string<ORTCHAR_T> path = ToOrtPath(modelPath);
					m_session.reset(new Ort::Session(Environment(), path.c_str(), sessionOptions));
					m_inputs = DescribeTensors(*m_session, true);
					m_outputs = DescribeTensors(*m_session, false);
				}
				catch (const Ort::Exception& exc)
				{
					throw CommonLib::CExcBase("ONNX Runtime: failed to load '{0}' ({1}): {2}", modelPath,
						std::string(ProviderName(options.provider)), std::string(exc.what()));
				}
			}

			COnnxSession::~COnnxSession() = default;

			std::vector<float> COnnxSession::Run(const std::string& inputName, const float* data, const std::vector<int64_t>& shape,
				const std::string& outputName, std::vector<int64_t>& outShape)
			{
				try
				{
					size_t count = 1;
					for (int64_t dim : shape)
						count *= size_t(dim);

					Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
					// The tensor wraps the caller's buffer; ONNX Runtime does not modify inputs.
					Ort::Value input = Ort::Value::CreateTensor<float>(memory, const_cast<float*>(data), count, shape.data(), shape.size());

					const char* inputNames[] = { inputName.c_str() };
					const char* outputNames[] = { outputName.c_str() };
					std::vector<Ort::Value> outputs = m_session->Run(Ort::RunOptions{ nullptr }, inputNames, &input, 1, outputNames, 1);

					Ort::TensorTypeAndShapeInfo info = outputs[0].GetTensorTypeAndShapeInfo();
					outShape = info.GetShape();
					const float* begin = outputs[0].GetTensorData<float>();
					return std::vector<float>(begin, begin + info.GetElementCount());
				}
				catch (const Ort::Exception& exc)
				{
					throw CommonLib::CExcBase("ONNX Runtime: inference failed on '{0}': {1}", m_modelPath, std::string(exc.what()));
				}
			}

			std::vector<float> COnnxSession::Run(const std::vector<SInputTensor>& inputs, const std::string& outputName, std::vector<int64_t>& outShape)
			{
				try
				{
					Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
					std::vector<Ort::Value> values;
					std::vector<const char*> names;
					values.reserve(inputs.size());
					for (const SInputTensor& input : inputs)
					{
						size_t count = 1;
						for (int64_t dim : input.shape)
							count *= size_t(dim);
						// The tensors wrap the caller's buffers; ONNX Runtime does not modify inputs.
						switch (input.type)
						{
						case ETensorType::Float:
							values.push_back(Ort::Value::CreateTensor<float>(memory, static_cast<float*>(const_cast<void*>(input.data)),
								count, input.shape.data(), input.shape.size()));
							break;
						case ETensorType::Int64:
							values.push_back(Ort::Value::CreateTensor<int64_t>(memory, static_cast<int64_t*>(const_cast<void*>(input.data)),
								count, input.shape.data(), input.shape.size()));
							break;
						case ETensorType::Int32:
							values.push_back(Ort::Value::CreateTensor<int32_t>(memory, static_cast<int32_t*>(const_cast<void*>(input.data)),
								count, input.shape.data(), input.shape.size()));
							break;
						default:
							throw CommonLib::CExcBase("ONNX Runtime: unsupported input type for '{0}'", input.name);
						}
						names.push_back(input.name.c_str());
					}
					const char* outputNames[] = { outputName.c_str() };
					std::vector<Ort::Value> outputs = m_session->Run(Ort::RunOptions{ nullptr }, names.data(), values.data(), values.size(), outputNames, 1);

					Ort::TensorTypeAndShapeInfo info = outputs[0].GetTensorTypeAndShapeInfo();
					outShape = info.GetShape();
					const float* begin = outputs[0].GetTensorData<float>();
					return std::vector<float>(begin, begin + info.GetElementCount());
				}
				catch (const Ort::Exception& exc)
				{
					throw CommonLib::CExcBase("ONNX Runtime: inference failed on '{0}': {1}", m_modelPath, std::string(exc.what()));
				}
			}

			const STensorInfo* COnnxSession::FindInput(const std::string& name) const
			{
				for (const STensorInfo& input : m_inputs)
				{
					if (input.name == name)
						return &input;
				}
				return nullptr;
			}

			std::string COnnxSession::GetRuntimeVersion()
			{
				return Ort::GetVersionString();
			}

			std::vector<std::string> COnnxSession::GetAvailableProviders()
			{
				return Ort::GetAvailableProviders();
			}
		}
	}
}
