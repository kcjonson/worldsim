#pragma once

// A floor laid in boards (docs/technical/rendering/walls-with-height.md, section 17.5): the outline less its holes filled once in the
// floor's colour, and the joints between boards as thin feathered lines over it. No board has a fill or tone of its own. The
// rows lie on a lattice fixed to the structure frame's zero and turned to the foundation's stored direction, so floors
// of one structure that run one way have their rows on the same lines. A built floor's boards change only when it
// becomes one with an older floor, taking that floor's direction (mergeTouching in ConstructionWorld.h), or when its
// structure joins an older one, taking that frame's lattice. Pure functions, safe on any thread.

#include <assets/ConstructionRegistry.h>
#include <boolean/RingBoolean.h>
#include <construction/FloorShape.h>
#include <core/Vec2i64.h>

#include <cedar/graphics/Color.h>
#include <cedar/vector/Types.h>

#include <glm/vec2.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace worldview {

	/// Triangles with a colour a vertex and 32-bit indices, in metres from a floor group's origin, while a floor view
	/// is put together; chunks make them 16-bit at the end.
	struct FloorMesh {
		std::vector<glm::vec2>	   positions;
		std::vector<cedar::Color>  colors;
		std::vector<std::uint32_t> indices;
	};

	/// Appends rings filled together by the nonzero rule, plan millimetres drawn in metres from `origin`.
	void appendFloorFill(const std::vector<geometry::Ring>& rings, geometry::Vec2i64 origin, cedar::Color color, FloorMesh& out);

	/// Appends a mesh that carries its own colours (a stroke, a feathered line) to a floor mesh.
	void appendMesh(const cedar::TessellatedMesh& mesh, FloorMesh& out);

	/// One joint as it lies on a floor, in plan millimetres.
	struct FloorJoint {
		/// The row it belongs to: the row joint is the one between this row and the row before it.
		std::int64_t row = 0;
		/// Between two boards of the row, rather than between two rows.
		bool endJoint = false;
		/// The stretches of the joint's centre line on the floor, each from one end to the other: one for a joint
		/// neither the outline nor a hole cuts.
		std::vector<std::array<glm::dvec2, 2>> spans;
	};

	/// How far along its row, in millimetres from the lattice's origin and under one board's length, a row's end
	/// joints start: `L * frac(row * rowStaggerFraction + rowJitterFraction * h(seed, row))`, `h` in [0, 1) from
	/// SplitMix64 over the seed and the row.
	[[nodiscard]] double floorboardRowOffsetMm(const assets::FloorboardsLook& look, std::uint32_t seed, std::int64_t row);

	/// A member's joints `jointMeters` wide, row by row in ascending row, each row's joint and then its end joints
	/// in ascending order along the row: the order the construction visuals reveal. A joint is the stretch of its
	/// centre line inside the ring and outside its holes. An end joint runs between its row's two row joints, to where each is whole: their
	/// centre lines when a joint is no wider than `featherMeters`. A joint whose centre line runs along an edge of the
	/// ring or a hole (the edge within 2 mm of parallel over its length, and within half a joint of the line) is left out for as
	/// far as the edge runs: the outline draws there. Joints off the floor are not in the list. A member with more
	/// than kMaxFloorJoints has none: the list is empty.
	[[nodiscard]] std::vector<FloorJoint> floorboardJoints(
		const construction::FloorMember& member, const assets::FloorboardsLook& look, std::uint32_t seed, double jointMeters, double featherMeters
	);

	/// The most joints one member has at one level. The largest foundation the game takes, 2,500 m² of Wood's
	/// boards, has about 5,800; a pattern of very small boards on a very large floor passes this, and that member
	/// is then its flat colour at that level, as every floor is from far out. It bounds the joints a view's build
	/// tries and keeps. The mesh has at most 8 vertices for each stretch of a joint on the floor: one stretch a
	/// joint on a convex ring, and one more each time a concave outline or a hole cuts the joint's line.
	inline constexpr std::size_t kMaxFloorJoints = 16384;

	/// What appendFloorboards drew, by count of joints with a stretch on the floor.
	struct FloorboardCounts {
		std::uint32_t rowJoints = 0;
		std::uint32_t endJoints = 0;
	};

	/// Appends a member's floor in metres from `origin`: its ring less its holes filled in `color`, then, when the pattern is laid in
	/// boards and `jointMeters` is over 0, its joints in the pattern's joint colour, each a line with its two long
	/// edges feathered `featherMeters` wide and its ends cut square. An end is under what is drawn after it: the
	/// outline, a seam's stroke, a face, or the row joint an end joint stops in.
	FloorboardCounts appendFloorboards(
		const construction::FloorMember& member, const assets::PatternDef& pattern, cedar::Color color, double jointMeters, double featherMeters,
		geometry::Vec2i64 origin, FloorMesh& out
	);

} // namespace worldview
