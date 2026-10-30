#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace LanguageTrainer
{
	namespace core
	{
		namespace downloader
		{
			// SHA-256 (FIPS 180-4), to verify downloads against the hashes Hugging Face
			// publishes. Portable, no dependency.
			class CSha256
			{
			public:
				CSha256();

				void Update(const void* data, size_t size);
				std::string FinalHex();        // lower-case hex; the object is reset afterwards

				static std::string OfString(const std::string& data);
				// Hashes a whole file (UTF-8 path). Throws CommonLib::CExcBase when it cannot be read.
				static std::string OfFile(const std::string& path);

			private:
				void Reset();
				void Transform(const uint8_t* block);

			private:
				uint32_t m_state[8];
				uint64_t m_length = 0;          // bytes hashed so far
				uint8_t m_buffer[64];
				size_t m_buffered = 0;
			};
		}
	}
}
