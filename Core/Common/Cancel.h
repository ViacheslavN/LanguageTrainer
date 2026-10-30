#pragma once

#include <atomic>
#include <memory>

namespace LanguageTrainer
{
	namespace core
	{
		namespace common
		{
			// Cooperative cancellation for long blocking calls (LLM generation, synthesis,
			// recognition, downloads). The worker checks IsCancelled() between steps and
			// stops early; each method documents what it returns when cancelled.
			class ICancelToken
			{
			public:
				virtual ~ICancelToken() = default;
				virtual bool IsCancelled() const = 0;
			};

			typedef std::shared_ptr<ICancelToken> ICancelTokenPtr;

			// The usual implementation: a flag the owner sets from any thread.
			class CCancelFlag final : public ICancelToken
			{
			public:
				void Cancel() { m_cancelled.store(true, std::memory_order_release); }
				void Reset() { m_cancelled.store(false, std::memory_order_release); }
				bool IsCancelled() const override { return m_cancelled.load(std::memory_order_acquire); }

			private:
				std::atomic<bool> m_cancelled{ false };
			};

			inline bool IsCancelled(const ICancelToken* token)
			{
				return token != nullptr && token->IsCancelled();
			}
		}
	}
}
