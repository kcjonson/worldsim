#pragma once

// Geometry and state-derived styling for committed construction drawn flat in the committed pass:
// unbuilt foundations with the lines of the step they will have when built (walls-with-height 17.9), parts pending
// removal, and the centrelines of wall graphs the band offsetter rejects or whose wall view cannot be built, with the
// openings on them (walls-with-height 7.6). Built foundations are drawn by the floor views, and every other wall and
// opening, built or blueprint, by the wall views. Cached against ConstructionWorld::version() and the rendering
// config's revision, so refresh() tessellates only when either moves; the step lines follow their own inputs as well.
// A foundation's build progress, the one per-frame input, is read by the renderer from the cached ECS entity handle.
// Each piece holds metres in its own frame (its structure's, or its ring's), and is drawn through that frame
// (world-coordinates.md section 7: cached data is held from an origin of its own).

#include <construction/ConstructionWorld.h>

#include <ecs/EntityID.h>
#include <cedar/graphics/Color.h>
#include <cedar/graphics/Rect.h>
#include <cedar/math/Types.h>
#include <polygon/Polygon.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/Frame.h>

#include <array>
#include <cstdint>
#include <set>
#include <span>
#include <vector>

namespace world_sim {

	/// An unbuilt foundation: the wireframe of its slab, with a fill over its floor.
	struct FoundationGeom {
		construction::FoundationId id = construction::kInvalidFoundation;
		world::Frame			   frame{world::ChunkCoordinate{}}; // what every metre below is measured in
		std::vector<cedar::Vec2> ring; // frame meters, CCW (the outline)
		// Tessellation of `ring` (frame meters; may add vertices). Merges and notches
		// make concave foundations the normal case, so a vertex fan won't do.
		std::vector<cedar::Vec2> fillVertices;
		std::vector<uint16_t>		  fillIndices;
		// The lines of its step below its south-facing edges, but for the part on `ring`: each face's lower edge and
		// the short lines at its ends, frame meters. Empty at a detail level that draws no faces.
		std::vector<std::array<cedar::Vec2, 2>> stepLines;
		cedar::Rect			  aabb; // frame meters, the ring's
		cedar::Color			  matColor; // the floor's
		ecs::EntityID				  entity = ecs::kInvalidEntity; // per-frame progress source
	};

	/// What an unbuilt foundation's step lines follow beside the world (walls-with-height 17.9).
	struct FoundationStepInputs {
		/// The level of `walls detailLevels` the camera's density picks.
		std::uint8_t  detailLevel = 0;
		std::uint64_t viewRevision = 0;
		float		  foundationHeightMeters = 0.0F;

		bool operator==(const FoundationStepInputs&) const = default;
	};

	/// The part a pending removal is taking off a built foundation, drawn over its floor.
	struct RemovalGeom {
		world::Frame			   frame{world::ChunkCoordinate{}};
		std::vector<cedar::Vec2> ring; // frame meters, CCW
		std::vector<cedar::Vec2> fillVertices;
		std::vector<uint16_t>		  fillIndices;
		cedar::Rect			  aabb;
	};

	/// An opening drawn flat: one on a wall of a graph that has no wall view.
	struct OpeningGeom {
		world::Frame			   frame{world::ChunkCoordinate{}};
		std::vector<cedar::Vec2> footprint; // oriented rect, 4 corners in frame meters
		cedar::Rect			  aabb;
		cedar::Color			  matColor;
		bool						  window = false;
		bool						  built = false;
	};

	/// A wall centreline drawn flat, in its structure's frame.
	struct CenterlineGeom {
		world::Frame frame{world::ChunkCoordinate{}};
		cedar::Vec2	 start;
		cedar::Vec2	 end;
	};

	/// See file header. refresh() is a no-op while the world's version, the rendering revision, the undrawable
	/// segments, and the step inputs are unchanged.
	class CommittedGeometryCache {
	  public:
		/// `undrawable` (ascending): every segment of a graph whose wall view could not be built; such a graph draws as a
		/// rejected one. The step lines alone are found again when `step` moves, so a zoom that crosses from one detail
		/// level to another rebuilds them once and a zoom within a level rebuilds nothing.
		void refresh(const construction::ConstructionWorld& world, std::span<const construction::SegmentId> undrawable, const FoundationStepInputs& step);

		/// How many times the step lines have been found, for tests.
		[[nodiscard]] std::uint64_t stepLineBuilds() const { return stepLineBuilds_; }

		[[nodiscard]] const std::vector<FoundationGeom>& foundations() const { return foundations_; }
		[[nodiscard]] const std::vector<RemovalGeom>&	 removals() const { return removals_; }
		[[nodiscard]] const std::vector<OpeningGeom>&	 openings() const { return openings_; }

		/// Centerlines of the wall graphs resolveWallBands rejected or whose wall view could not be built; the renderer
		/// draws these instead (reject-don't-repair, no garbage bands).
		[[nodiscard]] const std::vector<CenterlineGeom>& fallbackCenterlines() const {
			return fallbackCenterlines_;
		}

	  private:
		void rebuild(const construction::ConstructionWorld& world, std::span<const construction::SegmentId> undrawable);
		void rebuildStepLines(const construction::ConstructionWorld& world, const FoundationStepInputs& step);

		std::vector<FoundationGeom>					 foundations_;
		std::vector<RemovalGeom>					 removals_;
		std::vector<OpeningGeom>					 openings_;
		std::vector<CenterlineGeom>					 fallbackCenterlines_;
		// Each rejected graph (its segment ids, endpoints, and half thicknesses)
		// as of the last rebuild, so its warning logs once until it changes.
		std::set<std::vector<std::int64_t>> loggedRejectedGraphs_;
		// Never matches a real version (they start at 0), so the first refresh builds.
		std::uint64_t builtVersion_ = ~0ULL;
		std::uint64_t builtRenderingRevision_ = ~0ULL;
		// The undrawable segments refresh last took, ascending.
		std::vector<construction::SegmentId> builtUndrawable_;
		FoundationStepInputs				 builtStep_;
		bool								 stepLinesBuilt_ = false;
		std::uint64_t						 stepLineBuilds_ = 0;
	};

} // namespace world_sim
