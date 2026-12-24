#pragma once

// The memory a figure build's hundreds of small rings are cut in: a thread's own block handed out from its start, so
// they cost no heap calls and threads building at once don't wait on one another in the heap.

#include <memory/Arena.h>

#include <cassert>
#include <cstddef>
#include <memory_resource>
#include <vector>

namespace assets {

	class FigureScratch {
	  public:
		/// What a thread keeps between builds. A build that needs more has it from the heap and gives it back at its end.
		static constexpr size_t kKeptBytes = size_t{2} * 1024 * 1024;

		/// The span of one build, or of a step of one: what it takes on this thread is given back when it ends, so nothing
		/// taken may outlive it, and a vector from before it may not grow in it.
		class Use {
		  public:
			Use()
				: before(mine().kept.getUsed()) {
				++mine().uses;
			}
			~Use() {
				FigureScratch& scratch = mine();
				scratch.kept.restoreCheckpoint(before);
				if (--scratch.uses == 0) {
					scratch.beyond.release();
				}
			}
			Use(const Use&) = delete;
			Use& operator=(const Use&) = delete;

		  private:
			size_t before;
		};

		[[nodiscard]] static void* take(size_t bytes, size_t alignment) {
			FigureScratch& scratch = mine();
			assert(scratch.uses > 0);
			// The most the arena can lose to alignment, since it asserts rather than refuses.
			if (bytes + alignment > scratch.kept.getRemaining()) {
				return scratch.beyond.allocate(bytes, alignment);
			}
			return scratch.kept.allocate(bytes, alignment);
		}

	  private:
		static FigureScratch& mine() {
			thread_local FigureScratch scratch;
			return scratch;
		}

		foundation::Arena					kept{kKeptBytes};
		std::pmr::monotonic_buffer_resource beyond{std::pmr::new_delete_resource()};
		int									uses = 0;
	};

	template <typename Value>
	struct ScratchAllocator {
		using value_type = Value;

		ScratchAllocator() = default;
		template <typename Other>
		ScratchAllocator(const ScratchAllocator<Other>& /*other*/) {}

		[[nodiscard]] Value* allocate(size_t count) { return static_cast<Value*>(FigureScratch::take(count * sizeof(Value), alignof(Value))); }
		void				 deallocate(Value* /*at*/, size_t /*count*/) {}
		bool				 operator==(const ScratchAllocator&) const = default;
	};

	/// A vector for use inside a FigureScratch::Use. One that grows leaves its old memory behind until the build ends,
	/// so reserve what is known.
	template <typename Value>
	using ScratchVector = std::vector<Value, ScratchAllocator<Value>>;

} // namespace assets
