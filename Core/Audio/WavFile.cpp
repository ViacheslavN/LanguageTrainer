#include "WavFile.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <cstring>
#include <filesystem>
#include <fstream>

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			namespace
			{
				void Put16(std::vector<char>& out, uint16_t value)
				{
					out.push_back(char(value & 0xFF));
					out.push_back(char(value >> 8));
				}

				void Put32(std::vector<char>& out, uint32_t value)
				{
					for (int shift = 0; shift < 32; shift += 8)
						out.push_back(char((value >> shift) & 0xFF));
				}

				void PutTag(std::vector<char>& out, const char* tag)
				{
					out.insert(out.end(), tag, tag + 4);
				}
			}

			void WriteWavFile(const std::string& path, const float* samples, size_t sampleCount, const SAudioFormat& format)
			{
				if (!format.IsValid())
					throw CommonLib::CExcBase("WriteWavFile: invalid format for '{0}'", path);

				const uint64_t dataBytes = uint64_t(sampleCount) * sizeof(float);
				if (dataBytes > 0xFFFFFFFFull - 64)
					throw CommonLib::CExcBase("WriteWavFile: '{0}' is too long for a WAV file", path);

				// RIFF header, "fmt " (WAVE_FORMAT_IEEE_FLOAT, 18-byte form), "fact", "data"
				const uint16_t blockAlign = uint16_t(format.channels * sizeof(float));
				std::vector<char> header;
				PutTag(header, "RIFF");
				Put32(header, uint32_t(4 + (8 + 18) + (8 + 4) + 8 + dataBytes));
				PutTag(header, "WAVE");
				PutTag(header, "fmt ");
				Put32(header, 18);
				Put16(header, 3);                                   // WAVE_FORMAT_IEEE_FLOAT
				Put16(header, format.channels);
				Put32(header, format.sampleRate);
				Put32(header, format.sampleRate * blockAlign);      // bytes per second
				Put16(header, blockAlign);
				Put16(header, 32);                                  // bits per sample
				Put16(header, 0);                                   // cbSize
				PutTag(header, "fact");
				Put32(header, 4);
				Put32(header, uint32_t(format.FramesFromSamples(sampleCount)));
				PutTag(header, "data");
				Put32(header, uint32_t(dataBytes));

				std::ofstream stream(std::filesystem::u8path(path), std::ios::binary | std::ios::trunc);
				if (!stream)
					throw CommonLib::CExcBase("WriteWavFile: cannot create '{0}'", path);
				stream.write(header.data(), std::streamsize(header.size()));

				// WAV is little-endian, as are all the platforms this runs on.
				if (sampleCount > 0)
					stream.write(reinterpret_cast<const char*>(samples), std::streamsize(dataBytes));
				if (!stream)
					throw CommonLib::CExcBase("WriteWavFile: cannot write '{0}'", path);
			}
		}
	}
}
