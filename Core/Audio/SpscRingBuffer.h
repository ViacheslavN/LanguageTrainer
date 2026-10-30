#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			// Lock-free single-producer / single-consumer ring of trivially copyable values.
			// The producer is the real-time audio thread (Write), the consumer a worker
			// (Read). Neither side blocks or allocates; Reset() and the constructor are the
			// only calls that must not run while the other side is active.
			template<class T>
			class TSpscRingBuffer
			{
			public:
				explicit TSpscRingBuffer(size_t capacity = 0) { Reset(capacity); }

				TSpscRingBuffer(const TSpscRingBuffer&) = delete;
				TSpscRingBuffer& operator=(const TSpscRingBuffer&) = delete;

				// Not thread-safe: call before the producer starts.
				void Reset(size_t capacity)
				{
					size_t size = 1;
					while (size < capacity + 1)
						size <<= 1;             // power of two, one slot always free
					m_buffer.assign(size, T());
					m_mask = size - 1;
					m_head.store(0, std::memory_order_relaxed);
					m_tail.store(0, std::memory_order_relaxed);
				}

				size_t Capacity() const { return m_mask; }

				// Producer. Returns how many values were written (fewer when the ring is full).
				size_t Write(const T* data, size_t count) noexcept
				{
					const size_t head = m_head.load(std::memory_order_relaxed);
					const size_t tail = m_tail.load(std::memory_order_acquire);
					const size_t space = m_mask - ((head - tail) & m_mask);
					const size_t n = (std::min)(count, space);

					const size_t first = (std::min)(n, m_buffer.size() - (head & m_mask));
					if (first > 0)
						std::memcpy(&m_buffer[head & m_mask], data, first * sizeof(T));
					if (n > first)
						std::memcpy(&m_buffer[0], data + first, (n - first) * sizeof(T));

					m_head.store(head + n, std::memory_order_release);
					return n;
				}

				// Consumer. Returns how many values were read.
				size_t Read(T* data, size_t count) noexcept
				{
					const size_t tail = m_tail.load(std::memory_order_relaxed);
					const size_t head = m_head.load(std::memory_order_acquire);
					const size_t available = (head - tail) & m_mask;
					const size_t n = (std::min)(count, available);

					const size_t first = (std::min)(n, m_buffer.size() - (tail & m_mask));
					if (first > 0)
						std::memcpy(data, &m_buffer[tail & m_mask], first * sizeof(T));
					if (n > first)
						std::memcpy(data + first, &m_buffer[0], (n - first) * sizeof(T));

					m_tail.store(tail + n, std::memory_order_release);
					return n;
				}

				size_t Available() const noexcept
				{
					return (m_head.load(std::memory_order_acquire) - m_tail.load(std::memory_order_acquire)) & m_mask;
				}

				// Producer side: how many values Write() can take now.
				size_t Free() const noexcept
				{
					return m_mask - Available();
				}

			private:
				std::vector<T> m_buffer;
				size_t m_mask = 0;
				std::atomic<size_t> m_head{ 0 };   // written by the producer
				std::atomic<size_t> m_tail{ 0 };   // written by the consumer
			};
		}
	}
}
