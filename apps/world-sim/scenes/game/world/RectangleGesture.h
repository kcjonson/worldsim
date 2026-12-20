#pragma once

// The Rectangle gesture (drawing-system.md, Rectangle): a left press on the world, then its release, which ends a drag
// when it lands more than the click distance (snapping.xml's doubleClickDistancePx, 4 logical px) from the press and
// is a click otherwise. The drawing tools' Rectangle and the order tools both take it; neither snaps here, the drawing
// tool snaps the corners it places on its own. Points are in the window's logical px.

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <optional>

namespace world_sim {

	enum class GestureEnd {
		Click,
		Drag,
	};

	struct GestureRelease {
		glm::vec2  press{};
		GestureEnd end = GestureEnd::Click;
	};

	class RectangleGesture {
	  public:
		void press(glm::vec2 at) { pressedAt = at; }

		/// The press will never be released on the world (the release landed on the interface, or the button came up
		/// without the window's focus): it is forgotten.
		void cancel() { pressedAt.reset(); }

		[[nodiscard]] bool					   pending() const { return pressedAt.has_value(); }
		[[nodiscard]] std::optional<glm::vec2> pressPoint() const { return pressedAt; }

		/// Whether a release at `at` would end a drag.
		[[nodiscard]] bool dragging(glm::vec2 at, float clickDistancePx) const {
			return pressedAt.has_value() && glm::distance(at, *pressedAt) > clickDistancePx;
		}

		/// The press's release at `at`, which forgets the press; none when no press waits.
		[[nodiscard]] std::optional<GestureRelease> release(glm::vec2 at, float clickDistancePx) {
			if (!pressedAt.has_value()) {
				return std::nullopt;
			}
			const GestureRelease released{.press = *pressedAt, .end = dragging(at, clickDistancePx) ? GestureEnd::Drag : GestureEnd::Click};
			pressedAt.reset();
			return released;
		}

	  private:
		std::optional<glm::vec2> pressedAt;
	};

} // namespace world_sim
