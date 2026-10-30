#include "Sha256.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace downloader
		{
			namespace
			{
				const uint32_t K[64] = {
					0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
					0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
					0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
					0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
					0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
					0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
					0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
					0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
				};

				inline uint32_t Rotr(uint32_t x, int n)
				{
					return (x >> n) | (x << (32 - n));
				}
			}

			CSha256::CSha256()
			{
				Reset();
			}

			void CSha256::Reset()
			{
				const uint32_t initial[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
				std::memcpy(m_state, initial, sizeof(m_state));
				m_length = 0;
				m_buffered = 0;
			}

			void CSha256::Transform(const uint8_t* block)
			{
				uint32_t w[64];
				for (int i = 0; i < 16; ++i)
					w[i] = (uint32_t(block[i * 4]) << 24) | (uint32_t(block[i * 4 + 1]) << 16) | (uint32_t(block[i * 4 + 2]) << 8) | uint32_t(block[i * 4 + 3]);
				for (int i = 16; i < 64; ++i)
				{
					const uint32_t s0 = Rotr(w[i - 15], 7) ^ Rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
					const uint32_t s1 = Rotr(w[i - 2], 17) ^ Rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
					w[i] = w[i - 16] + s0 + w[i - 7] + s1;
				}

				uint32_t a = m_state[0], b = m_state[1], c = m_state[2], d = m_state[3];
				uint32_t e = m_state[4], f = m_state[5], g = m_state[6], h = m_state[7];
				for (int i = 0; i < 64; ++i)
				{
					const uint32_t S1 = Rotr(e, 6) ^ Rotr(e, 11) ^ Rotr(e, 25);
					const uint32_t ch = (e & f) ^ (~e & g);
					const uint32_t t1 = h + S1 + ch + K[i] + w[i];
					const uint32_t S0 = Rotr(a, 2) ^ Rotr(a, 13) ^ Rotr(a, 22);
					const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
					const uint32_t t2 = S0 + maj;
					h = g; g = f; f = e; e = d + t1;
					d = c; c = b; b = a; a = t1 + t2;
				}
				m_state[0] += a; m_state[1] += b; m_state[2] += c; m_state[3] += d;
				m_state[4] += e; m_state[5] += f; m_state[6] += g; m_state[7] += h;
			}

			void CSha256::Update(const void* data, size_t size)
			{
				const uint8_t* bytes = static_cast<const uint8_t*>(data);
				m_length += size;
				if (m_buffered > 0)
				{
					const size_t take = (std::min)(size, sizeof(m_buffer) - m_buffered);
					std::memcpy(m_buffer + m_buffered, bytes, take);
					m_buffered += take;
					bytes += take;
					size -= take;
					if (m_buffered < sizeof(m_buffer))
						return;
					Transform(m_buffer);
					m_buffered = 0;
				}
				while (size >= 64)
				{
					Transform(bytes);
					bytes += 64;
					size -= 64;
				}
				if (size > 0)
				{
					std::memcpy(m_buffer, bytes, size);
					m_buffered = size;
				}
			}

			std::string CSha256::FinalHex()
			{
				const uint64_t bits = m_length * 8;
				const uint8_t pad = 0x80;
				Update(&pad, 1);
				const uint8_t zero = 0;
				while (m_buffered != 56)
					Update(&zero, 1);
				uint8_t lengthBytes[8];
				for (int i = 0; i < 8; ++i)
					lengthBytes[i] = uint8_t(bits >> (56 - 8 * i));
				Update(lengthBytes, 8);

				static const char digits[] = "0123456789abcdef";
				std::string hex;
				hex.reserve(64);
				for (uint32_t word : m_state)
				{
					for (int shift = 28; shift >= 0; shift -= 4)
						hex.push_back(digits[(word >> shift) & 0xF]);
				}
				Reset();
				return hex;
			}

			std::string CSha256::OfString(const std::string& data)
			{
				CSha256 sha;
				sha.Update(data.data(), data.size());
				return sha.FinalHex();
			}

			std::string CSha256::OfFile(const std::string& path)
			{
				std::ifstream stream(std::filesystem::u8path(path), std::ios::binary);
				if (!stream)
					throw CommonLib::CExcBase("SHA-256: cannot open '{0}'", path);

				CSha256 sha;
				std::vector<char> buffer(1 << 20);
				while (stream)
				{
					stream.read(buffer.data(), std::streamsize(buffer.size()));
					const std::streamsize got = stream.gcount();
					if (got > 0)
						sha.Update(buffer.data(), size_t(got));
				}
				if (stream.bad())
					throw CommonLib::CExcBase("SHA-256: cannot read '{0}'", path);
				return sha.FinalHex();
			}
		}
	}
}
