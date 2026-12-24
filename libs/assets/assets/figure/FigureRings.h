#pragma once

// Rings on the screen, in view metres: how a figure's outlines and cloth are clipped, grown, and filled. They are cut in
// a build's scratch memory, so all of this is for use inside a FigureScratch::Use.

#include "assets/ConvexFill.h"
#include "assets/ViewConfig.h"
#include "assets/figure/FigureCloth.h"
#include "assets/figure/FigureScratch.h"

#include <cedar/graphics/Color.h>

#include <glm/common.hpp>
#include <glm/vec2.hpp>

#include <limits>
#include <optional>
#include <span>
#include <utility>

namespace assets {

	using Ring = ScratchVector<glm::vec2>;

	/// Which way a ring turns, as insideConvex takes it.
	[[nodiscard]] inline float turnOf(std::span<const glm::vec2> ring) {
		return signedArea(ring) >= 0.0F ? 1.0F : -1.0F;
	}

	struct Box {
		glm::vec2 low{std::numeric_limits<float>::max()};
		glm::vec2 high{std::numeric_limits<float>::lowest()};

		[[nodiscard]] bool apartFrom(const Box& other) const {
			return low.x > other.high.x || high.x < other.low.x || low.y > other.high.y || high.y < other.low.y;
		}
	};

	[[nodiscard]] inline Box boxOf(std::span<const glm::vec2> ring) {
		Box box;
		for (const glm::vec2 point : ring) {
			box.low = glm::min(box.low, point);
			box.high = glm::max(box.high, point);
		}
		return box;
	}

	/// The part of the convex `whole` inside the convex `clip`.
	[[nodiscard]] Ring clipConvex(std::span<const glm::vec2> whole, std::span<const glm::vec2> clip);

	/// The convex `whole` less the convex `hole`, as convex pieces that do not overlap: all of it for a hole that is
	/// no polygon.
	[[nodiscard]] ScratchVector<Ring> convexDifference(std::span<const glm::vec2> whole, std::span<const glm::vec2> hole);

	/// The convex `pieces` less every one of the convex `holes`.
	[[nodiscard]] ScratchVector<Ring> convexDifference(ScratchVector<Ring> pieces, const ScratchVector<Ring>& holes);

	/// The area of a convex `piece` less every one of the convex `holes`.
	[[nodiscard]] float areaLess(std::span<const glm::vec2> piece, std::span<const Ring> holes);

	/// The convex hull of `points`.
	[[nodiscard]] Ring hullOf(Ring points);

	/// The same into `hull`, for a caller that asks many times and keeps both. It sorts `points`.
	void hullOf(Ring& points, Ring& hull);

	/// A convex ring grown outward by `distance`, its corners mitred and its sharp ones rounded.
	[[nodiscard]] Ring grown(std::span<const glm::vec2> ring, float distance);

	/// A convex ring less the strip within `distance` of its edge.
	[[nodiscard]] Ring shrunk(std::span<const glm::vec2> ring, float distance);

	/// The stretch of the line `from` `to` that is inside the convex `ring`, as shares of the line.
	[[nodiscard]] std::optional<std::pair<float, float>> stretchInside(std::span<const glm::vec2> ring, glm::vec2 from, glm::vec2 to);

	/// A shape that is star-shaped about the mean of its points, as a fan from there.
	void appendStarFill(std::span<const glm::vec2> ring, cedar::Color color, TriangleWork& out);

	/// Whether a level draws cloth's edges only where they lie on skin.
	[[nodiscard]] bool drawsSkinEdgesAlone(float pixelsPerMeter);

	/// The faint line of such a level along the edges in `face`.
	void appendSkinEdges(const ClothFace& face, const ViewConfig& view, float pixelsPerMeter, TriangleWork& out);

	/// The line along cloth's own drawn edges, at a level that draws all of them. Its inner half goes under the cloth. With
	/// `within`, only what is in that convex ring.
	void appendClothEdges(const ClothFace& face, const ViewConfig& view, float pixelsPerMeter, const Ring* within, TriangleWork& out);

} // namespace assets
