#include "SoxrResampler.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <soxr.h>

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			CSoxrResampler::CSoxrResampler(uint32_t inputRate, uint32_t outputRate, uint16_t channels)
				: m_inFormat(inputRate, channels)
				, m_outFormat(outputRate, channels)
			{
				if (inputRate == 0 || outputRate == 0 || channels == 0)
					throw CommonLib::CExcBase("soxr: invalid format " + std::to_string(inputRate) + " -> " + std::to_string(outputRate)
						+ " Hz, " + std::to_string(channels) + " channels");

				const soxr_io_spec_t io = soxr_io_spec(SOXR_FLOAT32_I, SOXR_FLOAT32_I);
				const soxr_quality_spec_t quality = soxr_quality_spec(SOXR_HQ, 0);
				soxr_error_t error = nullptr;
				m_soxr = soxr_create(double(inputRate), double(outputRate), channels, &error, &io, &quality, nullptr);
				if (error != nullptr || m_soxr == nullptr)
					throw CommonLib::CExcBase("soxr: soxr_create failed: {0}", std::string(error != nullptr ? error : "unknown error"));
			}

			CSoxrResampler::~CSoxrResampler()
			{
				if (m_soxr != nullptr)
					soxr_delete(m_soxr);
			}

			SAudioFormat CSoxrResampler::GetInputFormat() const
			{
				return m_inFormat;
			}

			SAudioFormat CSoxrResampler::GetOutputFormat() const
			{
				return m_outFormat;
			}

			size_t CSoxrResampler::Process(const float* in, size_t inFrames, std::vector<float>& out)
			{
				if (in == nullptr || inFrames == 0)
					return 0;
				return Drain(in, inFrames, out);
			}

			size_t CSoxrResampler::Flush(std::vector<float>& out)
			{
				// Input nullptr tells soxr the stream ended: it emits the filter's tail.
				return Drain(nullptr, 0, out);
			}

			void CSoxrResampler::Reset()
			{
				soxr_clear(m_soxr);
			}

			size_t CSoxrResampler::Drain(const float* in, size_t inFrames, std::vector<float>& out)
			{
				const size_t channels = m_inFormat.channels;
				const double ratio = double(m_outFormat.sampleRate) / double(m_inFormat.sampleRate);
				const size_t chunkFrames = size_t(double(inFrames) * ratio) + 1024;

				size_t produced = 0;
				size_t consumed = 0;
				for (;;)
				{
					const size_t start = out.size();
					out.resize(start + chunkFrames * channels);

					size_t inDone = 0;
					size_t outDone = 0;
					const float* input = in != nullptr ? in + consumed * channels : nullptr;
					const size_t inputFrames = in != nullptr ? inFrames - consumed : 0;
					const soxr_error_t error = soxr_process(m_soxr, input, inputFrames, &inDone,
						&out[start], chunkFrames, &outDone);

					out.resize(start + outDone * channels);
					if (error != nullptr)
						throw CommonLib::CExcBase("soxr: soxr_process failed: {0}", std::string(error));

					consumed += inDone;
					produced += outDone;

					// Feeding: continue while input is left or the output chunk was full.
					// Flushing: continue until soxr has nothing more to give.
					const bool inputLeft = in != nullptr && consumed < inFrames;
					if (!inputLeft && outDone < chunkFrames)
						break;
					if (in == nullptr && outDone == 0)
						break;
				}
				return produced;
			}
		}
	}
}
