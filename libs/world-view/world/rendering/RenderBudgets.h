#pragma once

// The budgets the world's renderers share (walls-with-height 9): how many vertices of built detail levels go to the GPU
// in one frame, over every renderer, and how long a level nothing draws stays there.

#include <assets/placement/RenderFrame.h>
#include <world/camera/GroundTurn.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>

namespace worldview {

	/// Vertices of non-reference detail levels uploaded a frame. A level 80 tree is about 20,000, its reference level
	/// about 5,000; a wall view of one building at the 160 level is a few hundred.
	inline constexpr std::uint32_t kUploadVertexBudget = 131072;

	/// A non-reference level not drawn for this many frames (about 30 s at 60 fps) is released.
	inline constexpr std::uint64_t kEvictAfterFrames = 1800;

	/// A frame's time for laying walls again that have turned past the redraw step, and the same for floors.
	inline constexpr std::chrono::microseconds kLayAgainTime{1000};

	/// How far past the view they are laid again, so most are ready before they are seen.
	inline constexpr float kLayAheadMeters = 32.0F;

	/// The turn to lay a new thing for: what stands at its place has there, where the view is near it, else square, as
	/// nearly everything that comes into view does.
	[[nodiscard]] inline double firstLaidTurn(const assets::RenderFrame* frame, world::WorldPoint place) {
		return frame != nullptr && frame->shows(place, kLayAheadMeters) ? frame->ground().laidFor(frame->ground().at(place)) : 0.0;
	}

	/// A view of another level than the reference, laid for a turn further off than this (the view has jumped), gives way to
	/// the reference level until its replacement lands.
	inline constexpr double kKeptTurnRadians = 2.0 * std::numbers::pi / 180.0;

	/// One frame's laying: the first thing always goes, so every frame lays something while anything waits.
	class LayingTime {
	  public:
		[[nodiscard]] bool left() {
			const auto now = std::chrono::steady_clock::now();
			if (!started) {
				started = now;
				return true;
			}
			return now - *started < kLayAgainTime;
		}

	  private:
		std::optional<std::chrono::steady_clock::time_point> started;
	};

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
