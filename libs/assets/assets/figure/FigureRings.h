#pragma once

// Rings on the screen, in view metres: how a figure's outlines and cloth are clipped, grown, and filled.

#include "assets/ConvexFill.h"
#include "assets/ViewConfig.h"
#include "assets/figure/FigureCloth.h"

#include <cedar/graphics/Color.h>

#include <glm/vec2.hpp>

#include <limits>
#include <span>
#include <vector>

namespace assets {

	using Ring = std::vector<glm::vec2>;

	/// The part of `ring` on the side of the line through `from` and `to` that `keepSign` names (positive: its left),
	/// into `out`.
	void clipToLine(const Ring& ring, glm::vec2 from, glm::vec2 to, float keepSign, Ring& out);
	[[nodiscard]] Ring clipToLine(const Ring& ring, glm::vec2 from, glm::vec2 to, float keepSign);

	/// Leaves of the convex `subject` its part inside the convex `clip`, which turns the way `sign` says; `spare` is
	/// room to work in.
	void clipConvex(Ring& subject, const Ring& clip, float sign, Ring& spare);

	/// 1 for a ring that turns from x toward y, -1 for one that turns the other way.
	[[nodiscard]] float turnOf(const Ring& ring);

	/// The part of the convex `subject` inside the convex `clip`.
	[[nodiscard]] Ring clipConvex(Ring subject, const Ring& clip);

	struct Box {
		glm::vec2 low{std::numeric_limits<float>::max()};
		glm::vec2 high{std::numeric_limits<float>::lowest()};

		[[nodiscard]] bool apartFrom(const Box& other) const {
			return low.x > other.high.x || high.x < other.low.x || low.y > other.high.y || high.y < other.low.y;
		}
	};

	[[nodiscard]] Box boxOf(std::span<const glm::vec2> ring);

	/// The convex `subject` less the convex `hole`, as convex pieces that do not overlap: all of it for a hole
	/// that is no polygon.
	[[nodiscard]] std::vector<Ring> convexDifference(Ring subject, const Ring& hole);

	/// The convex `pieces` less every one of the convex `holes`.
	[[nodiscard]] std::vector<Ring> convexDifference(std::vector<Ring> pieces, const std::vector<Ring>& holes);

	/// A convex ring grown outward by `distance`, its corners mitred and its sharp ones rounded.
	[[nodiscard]] Ring grown(const Ring& ring, float distance);

	/// A shape that is star-shaped about the mean of its points, as a fan from there.
	void appendStarFill(std::span<const glm::vec2> ring, cedar::Color color, TriangleWork& out);

	/// The line along cloth's own drawn edges, at a level that draws one. Its inner half goes under the cloth. With `within`,
	/// only what is in that convex ring.
	void appendClothEdges(const ClothFace& face, const ViewConfig& view, float pixelsPerMeter, const Ring* within, TriangleWork& out);

} // namespace assets
