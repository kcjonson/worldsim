#pragma once

// The stroke helpers placed items and walls draw their outlines with (walls-with-height 7.2): bands built in the plane
// they are given, never skewed afterwards. A wall's are feathered (walls-with-height 7.9): each of the band's two edges
// is a ramp of alpha baked into the mesh, since an instanced mesh is drawn with no coverage of its own.

#include <cedar/graphics/Color.h>
#include <cedar/vector/Types.h>

#include <glm/vec2.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace assets {

	/// Appends a closed stroke of `width` centred on `ring` to `out`, bevelled at its joins.
	void appendClosedStroke(std::span<const glm::vec2> ring, cedar::Color color, float width, cedar::TessellatedMesh& out);

	/// One line along a feathered band: how far it lies from the line the band is measured from, and how much of the
	/// band covers a point on it, 0 to 1.
	struct FeatherLine {
		float offset = 0.0F;
		float coverage = 0.0F;
	};

	/// A feathered band's lines in order of offset, two to four of them; coverage is linear between neighbours and 0
	/// outside the first and the last.
	struct FeatherProfile {
		std::array<FeatherLine, 4> lines;
		std::size_t				   count = 0;
	};

	/// The profile of the band from `nearOffset` to `farOffset` with each edge a ramp `feather` wide centred on it: the
	/// band's coverage of a window `feather` wide, so a transect across it sums to the band's width whatever the
	/// feather. A band at least a feather wide is full between its ramps; a narrower one peaks at its width over the
	/// feather. With `featherNear` false the near edge is hard (it lies on an edge something else draws) and the profile
	/// starts on it, whole there, or for a band under half a feather wide as far down as keeps that sum. No feather
	/// gives the hard band.
	[[nodiscard]] FeatherProfile featherProfile(float nearOffset, float farOffset, float feather, bool featherNear = true);

	/// How far a feathered stroke's mitred point may lie from its ring point, in offsets: salal's feather ring's limit.
	inline constexpr float kFeatherMitreLimit = 4.0F;

	/// Appends a closed stroke of `width` centred on `ring` to `out` with both its edges feathered (featherProfile): a
	/// line of vertices along the ring for each line of the profile, every one shared by the two segments that meet at
	/// its ring point and mitred there, so nothing is drawn twice at a join. A corner whose mitre would be longer than
	/// kFeatherMitreLimit offsets (under 29 degrees) is cut square across its bisector instead: each outer line runs an
	/// offset past the ring point, the ramp along the cut as along the edges, with a vertex for each segment there; the
	/// inner lines keep one, held at the limit. A corner at the end of an edge too short for the cut (its far end turns
	/// the other way and draws the line back further) is held at the limit whole. Each vertex takes `color` with its
	/// alpha times the line's coverage; `out` is given a colour a vertex. A ring of fewer than three distinct points
	/// draws nothing.
	///
	/// An edge shorter than its two mitres reach along it would turn a line back on itself. Where the edge's two
	/// neighbours' lines meet instead, the line's two ends go there. Where they do not (the ring's two sides run
	/// against each other, a ring narrower than the stroke reaches), a whole line's ends go where the mitres meet, so
	/// the band's whole part is drawn once however narrow the ring; a ramp's line is left to the neighbours, whose
	/// ramps cross and are blended one over the other, and the short edge's own ramp is a triangle to where the mitres
	/// meet. Two ramps of coverage a and b blended so give the stroke's alpha times (a + b - a * b * alpha) where its
	/// alpha times (a + b) was meant: short by at most a quarter of the alpha squared, on the line where each is half
	/// (0.64 for 0.8 at an alpha of 0.8), over less than a feather's width. A ring that doubles straight back on
	/// itself at an end of the short edge (a turn of 180 degrees) leaves the two mitres no meeting point on the line's
	/// side, and the line stays as it fell, turned back. Two long sides nearer each other than the stroke reaches with
	/// no short edge where they close (a needle's) are not a turned-back line: their bands are drawn one over the
	/// other.
	///
	/// In any ring, no vertex lies further from the ring than kFeatherMitreLimit times its line's offset. A meeting
	/// point further off than that is not used, and its line falls to the next way or stays as it fell too; with
	/// every turn under 180 degrees none is.
	///
	/// With `edgeOfTriangle`, each triangle appended also appends the ring edge it runs along, by the index in `ring`
	/// of the edge's first point: what a wall view sorts a silhouette's triangles by (walls-with-height 8.2). A square
	/// cut's triangles take the edge that arrives at the corner.
	void appendFeatheredClosedStroke(
		std::span<const glm::vec2> ring,
		cedar::Color		   color,
		float					   width,
		float					   feather,
		cedar::TessellatedMesh& out,
		std::vector<std::uint32_t>* edgeOfTriangle = nullptr
	);

	/// Appends the straight band `width` wide centred on the line from `start` to `end` with its two long edges
	/// feathered and its ends cut square, as appendFeatheredClosedStroke colours it.
	void appendFeatheredLine(
		glm::vec2				   start,
		glm::vec2				   end,
		cedar::Color		   color,
		float					   width,
		float					   feather,
		cedar::TessellatedMesh& out
	);

	/// Appends the open stroke `width` wide centred on the line through `points`, its two long edges feathered and
	/// its two ends cut square (butt-ended), as appendFeatheredClosedStroke colours it. A point between two segments
	/// is mitred, every vertex there shared by both, no further out than kFeatherMitreLimit offsets. Repeated points
	/// are one; fewer than two distinct points draw nothing. Two points give appendFeatheredLine's band.
	void appendOpenStroke(std::span<const glm::vec2> points, cedar::Color color, float width, float feather, cedar::TessellatedMesh& out);

	/// Appends the band from `corner` along `along`, as wide as `across` is long (at right angles): cut hard on the
	/// line it starts from and square at its two ends, its far edge feathered. For a part lying against edges something
	/// else draws.
	void appendFeatheredSideBand(
		glm::vec2				   corner,
		glm::vec2				   along,
		glm::vec2				   across,
		cedar::Color		   color,
		float					   feather,
		cedar::TessellatedMesh& out
	);

	/// Appends the filled rectangle from `corner` along `along` and `across` (at right angles) with all four edges
	/// feathered: a vertex where each line of the one side's profile crosses each line of the other's, its coverage the
	/// product of the two.
	void appendFeatheredRectangle(
		glm::vec2				   corner,
		glm::vec2				   along,
		glm::vec2				   across,
		cedar::Color		   color,
		float					   feather,
		cedar::TessellatedMesh& out
	);

} // namespace assets
