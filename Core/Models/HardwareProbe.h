#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace models
		{
			struct SGpuInfo
			{
				std::string name;
				uint64_t memoryBytes = 0;
				bool cuda = false;       // usable through CUDA (ONNX Runtime, llama.cpp)
				bool directMl = false;   // usable through DirectML (Windows)
				bool vulkan = false;     // usable through Vulkan (llama.cpp)
				bool metal = false;      // Apple
			};

			// What the machine offers, to choose execution providers and model sizes
			// (reference detect_hardware.py). The question is not "is there a card" but
			// "can the installed runtime use it".
			struct SHardwareInfo
			{
				std::string os;            // "Windows 11 23H2"
				std::string cpu;
				uint32_t cpuCores = 0;
				uint64_t memoryBytes = 0;
				std::vector<SGpuInfo> gpus;
			};

			class IHardwareProbe
			{
			public:
				virtual ~IHardwareProbe() = default;

				// Takes a moment (driver queries); cache the result.
				virtual SHardwareInfo Probe() = 0;
			};

			typedef std::shared_ptr<IHardwareProbe> IHardwareProbePtr;
		}
	}
}
