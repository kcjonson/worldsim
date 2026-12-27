#pragma once

// A floor group's view (docs/technical/rendering/walls-with-height.md, section 17): the built foundations that
// touch, drawn at one detail level as each member's floor in its own colour with its floorboard joints, the step's
// faces below the south-facing edges, the top stroke on each seam between members, and the silhouette, built on the
// CPU as triangles with per-vertex colours in metres from the group's origin and cut into chunks under the 16-bit
// index limit. A pure function of its snapshot, safe on any thread.

#include "world/rendering/Floorboards.h"

#include <assets/ConstructionRegistry.h>
#include <assets/ViewConfig.h>
#include <boolean/RingBoolean.h>
#include <construction/FloorShape.h>
#include <core/Vec2i64.h>

#include <cedar/graphics/Color.h>
#include <cedar/vector/Types.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

namespace worldview {

	/// How far a foundation's step shows below a south edge on the screen, in micrometres, in both wall views (section
	/// 17.2): its height taken to the millimetre times heightRatio taken to the thousandth, two whole numbers
	/// multiplied, so the lift never hangs on how a decimal is held in binary. 0.15 m at 0.35 is 52,500.
	[[nodiscard]] std::int64_t floorLiftMicrometers(float foundationHeightMeters, const assets::ViewConfig& config);

	/// The lift a level of `pixelsPerMeter` draws the step's faces at, in whole plan millimetres (section 17.7): faces
	/// draw when the lift rounds to at least `walls faceMinimumPixels` there, at the greater of the lift and that many
	/// pixels (taken to the micrometre), rounded to the millimetre with a half going up; 0 when the level draws none.
	[[nodiscard]] std::int64_t floorFaceLiftMm(std::int64_t liftMicrometers, const assets::ViewConfig& config, float pixelsPerMeter);

	/// How wide a level draws a floor's joints: the look's width, held at `partOutline minimumPixels`; 0 when the
	/// level draws none, its rows nearer than `floors boardMinimumPixels`.
	[[nodiscard]] float floorJointMeters(const assets::FloorboardsLook& look, const assets::ViewConfig& config, float pixelsPerMeter);

	/// The deepest lift a face is drawn at over every level of `walls detailLevels`, in millimetres: how far below a
	/// floor another floor can cut its faces. It does not depend on the level the camera picks.
	[[nodiscard]] std::int64_t floorFaceReachMm(std::int64_t liftMicrometers, const assets::ViewConfig& config);

	/// The face below one edge of a floor.
	struct FloorFace {
		geometry::Vec2i64 from;
		geometry::Vec2i64 to;
		/// The loop's corners either side of the edge: the one before `from` and the one after `to`.
		geometry::Vec2i64 before;
		geometry::Vec2i64 after;
		/// The edge's unit normal away from the floor, in the plan (y down the screen).
		glm::dvec2 outward{0.0, 0.0};
		/// What shows of it, in plan millimetres on the ground: the edge dropped `liftMm` down the screen, less the
		/// floor and every floor of `covered`.
		std::vector<geometry::RegionPolygon> pieces;
	};

	/// The faces of a floor's step (section 17.6): for each loop of `floor`, its edges on one line joined (within
	/// 2 mm) and then cut at each of `cuts` that lies inside one, each edge whose outward normal points down the
	/// screen has the quad `from, to, to + (0, liftMm), from + (0, liftMm)` less the floor and `covered`. An edge with
	/// nothing left has no face. `cuts` are where an edge passes from one member's floor to another's of another
	/// colour, so each face is one member's.
	[[nodiscard]] std::vector<FloorFace> floorFaces(
		const std::vector<geometry::RegionPolygon>& floor, std::int64_t liftMm, const std::vector<geometry::RegionPolygon>& covered,
		const std::vector<geometry::Vec2i64>& cuts = {}
	);

	/// A chunk starts before a foundation would take it past this many vertices.
	inline constexpr std::uint32_t kFloorChunkVertexBudget = 49152;

	/// The most vertices a chunk may hold: its indices are 16-bit.
	inline constexpr std::uint32_t kFloorChunkVertexLimit = std::numeric_limits<std::uint16_t>::max();

	/// Everything a view build reads, as a snapshot.
	struct FloorBuild {
		/// Shared with whoever keeps the groups, and never written.
		std::shared_ptr<const construction::FloorGroup> group;
		/// Per member: its material's floor pattern, and its floor colour, the pattern's palette colour.
		std::vector<assets::PatternDef>			  patterns;
		std::vector<cedar::Color>				  colors;
		std::shared_ptr<const assets::ViewConfig> config;
		/// floorLiftMicrometers.
		std::int64_t floorLiftMicrometers = 0;
		/// The level's density, screen pixels a metre.
		float pixelsPerMeter = 24.0F;
		/// A chunk starts before a foundation would take it past this many vertices, and holds at most the limit
		/// (tests lower both).
		std::uint32_t chunkVertexBudget = kFloorChunkVertexBudget;
		std::uint32_t chunkVertexLimit = kFloorChunkVertexLimit;
	};

	struct FloorView {
		/// In drawing order: whole foundations in ascending x, the faces and strokes in the last.
		std::vector<cedar::TessellatedMesh> chunks;
		std::uint32_t						vertexCount = 0;
		/// Joints with a piece drawn, edges with a face, and seams stroked.
		std::uint32_t joints = 0;
		std::uint32_t faceEdges = 0;
		std::uint32_t seams = 0;
	};

	/// Builds the view, in this order: each member's flat fill and its joints, the faces, the seam strokes, the
	/// silhouette.
	[[nodiscard]] FloorView buildFloorView(const FloorBuild& build);

} // namespace worldview
