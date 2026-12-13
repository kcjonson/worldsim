#pragma once

// The budgets the world's renderers share (walls-with-height 9): how many vertices of built detail levels go to the GPU
// in one frame, over every renderer, and how long a level nothing draws stays there.

#include <cstddef>
#include <cstdint>

namespace worldview {

	/// Vertices of non-reference detail levels uploaded a frame. A level 80 tree is about 20,000, its reference level
	/// about 5,000; a wall view of one building at the 160 level is a few hundred.
	inline constexpr std::uint32_t kUploadVertexBudget = 131072;

	/// A non-reference level not drawn for this many frames (about 30 s at 60 fps) is released.
	inline constexpr std::uint64_t kEvictAfterFrames = 1800;

	/// One frame's uploads of built levels, spent by each renderer in its own queue order. The first mesh asked for in
	/// a frame always goes, however large, so every frame uploads something while anything waits.
	class UploadBudget {
	  public:
		/// Whether a mesh of `vertices` goes this frame; one that does is counted.
		[[nodiscard]] bool take(std::size_t vertices) {
			if (spent > 0 && spent + vertices > kUploadVertexBudget) {
				return false;
			}
			spent += vertices;
			return true;
		}

		[[nodiscard]] std::size_t spentVertices() const { return spent; }

	  private:
		std::size_t spent = 0;
	};

} // namespace worldview
