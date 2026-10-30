#include "LinearResampler.h"

#include <algorithm>

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			CLinearResampler::CLinearResampler(uint32_t inputRate, uint32_t outputRate, uint16_t channels)
				: m_inFormat(inputRate, channels)
				, m_outFormat(outputRate, channels)
			{
			}

			SAudioFormat CLinearResampler::GetInputFormat() const
			{
				return m_inFormat;
			}

			SAudioFormat CLinearResampler::GetOutputFormat() const
			{
				return m_outFormat;
			}

			size_t CLinearResampler::Process(const float* in, size_t inFrames, std::vector<float>& out)
			{
				const size_t channels = m_inFormat.channels;
				const uint64_t inRate = m_inFormat.sampleRate;
				const uint64_t outRate = m_outFormat.sampleRate;
				if (channels == 0 || inRate == 0 || outRate == 0)
					return 0;

				if (in != nullptr && inFrames > 0)
					m_pending.insert(m_pending.end(), in, in + inFrames * channels);

				const uint64_t pendingFrames = m_pending.size() / channels;
				size_t produced = 0;

				// Interpolate between input frames i and i + 1 while both are available.
				for (;;)
				{
					const uint64_t scaled = m_outIndex * inRate;
					const uint64_t i = scaled / outRate - m_inBase;   // index in m_pending
					if (i + 1 >= pendingFrames)
						break;

					const float t = float(scaled % outRate) / float(outRate);
					const float* a = &m_pending[size_t(i) * channels];
					const float* b = a + channels;
					for (size_t c = 0; c < channels; ++c)
						out.push_back(a[c] + (b[c] - a[c]) * t);

					++produced;
					++m_outIndex;
				}

				// Drop the frames before the next output's left neighbour.
				const uint64_t next = (m_outIndex * inRate) / outRate - m_inBase;
				const uint64_t drop = (std::min)(next, pendingFrames);
				if (drop > 0)
				{
					m_pending.erase(m_pending.begin(), m_pending.begin() + ptrdiff_t(drop * channels));
					m_inBase += drop;
				}
				return produced;
			}

			size_t CLinearResampler::Flush(std::vector<float>& out)
			{
				const size_t channels = m_inFormat.channels;
				const uint64_t inRate = m_inFormat.sampleRate;
				const uint64_t outRate = m_outFormat.sampleRate;
				if (channels == 0 || inRate == 0 || outRate == 0)
					return 0;

				// The last input frame has no successor: hold it for the remaining positions.
				const uint64_t pendingFrames = m_pending.size() / channels;
				size_t produced = 0;
				for (;;)
				{
					const uint64_t i = (m_outIndex * inRate) / outRate - m_inBase;
					if (i >= pendingFrames)
						break;

					const float* a = &m_pending[size_t(i) * channels];
					out.insert(out.end(), a, a + channels);
					++produced;
					++m_outIndex;
				}

				Reset();
				return produced;
			}

			void CLinearResampler::Reset()
			{
				m_pending.clear();
				m_outIndex = 0;
				m_inBase = 0;
			}
		}
	}
}
