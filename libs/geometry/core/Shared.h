#pragma once

#include <atomic>
#include <cstdint>
#include <utility>

namespace geometry {

	// Something its holders share until one of them changes it. A copy is another holder, for the price of a count, and
	// write() first takes a copy of the thing itself when anyone else holds it. So each holder sees what it would if every
	// copy had been a whole one.
	//
	// Holders may be read, copied, changed, and let go of on different threads at once, each by one thread at a time.
	template <typename Held>
	class Shared {
	  public:
		// Holds nothing.
		Shared() = default;
		Shared(const Shared& other)
			: block(other.block) {
			if (block != nullptr) {
				block->holders.fetch_add(1, std::memory_order_relaxed);
			}
		}
		Shared(Shared&& other) noexcept
			: block(std::exchange(other.block, nullptr)) {}
		Shared& operator=(Shared other) noexcept {
			std::swap(block, other.block);
			return *this;
		}
		~Shared() {
			if (block != nullptr && block->holders.fetch_sub(1, std::memory_order_acq_rel) == 1) {
				delete block;
			}
		}

		template <typename... Args>
		static Shared of(Args&&... args) {
			Shared made;
			made.block = new Block(std::forward<Args>(args)...);
			return made;
		}

		explicit	operator bool() const { return block != nullptr; }
		const Held& operator*() const { return block->held; }
		const Held* operator->() const { return &block->held; }

		// Good until the next copy is taken. What was read before may be another's alone from here on.
		Held& write() {
			// Acquires, so that all a last other holder read was read before this writes.
			if (block->holders.load(std::memory_order_acquire) != 1) {
				*this = of(std::as_const(block->held));
			}
			return block->held;
		}

	  private:
		struct Block {
			std::atomic<std::uint32_t> holders{1};
			Held					   held;

			template <typename... Args>
			explicit Block(Args&&... args)
				: held{std::forward<Args>(args)...} {}
		};

		Block* block = nullptr;
	};

} // namespace geometry
