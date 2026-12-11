#pragma once

// World-space geometry and state-derived styling for committed construction drawn flat in the committed pass:
// foundation fills, parts pending removal, unbuilt walls (walls-with-height 7.6), the openings on them, and the
// centrelines of wall graphs the band offsetter rejects or whose wall view cannot be built. Built walls and the
// openings on them are drawn with height by
// the wall views. Cached against ConstructionWorld::version() and the rendering config's revision, so refresh()
// tessellates only when either moves; build progress, the one per-frame input, is read by the renderer from the cached
// ECS entity handle.

#include <construction/ConstructionWorld.h>

#include <ecs/EntityID.h>
#include <graphics/Color.h>
#include <graphics/Rect.h>
#include <math/Types.h>
#include <polygon/Polygon.h>

#include <array>
#include <cstdint>
#include <set>
#include <span>
#include <vector>

namespace world_sim {

	struct FoundationGeom {
		std::vector<Foundation::Vec2> ring; // world meters, CCW (the outline)
		// Tessellation of `ring` (world meters; may add vertices). Merges and notches
		// make concave foundations the normal case, so a vertex fan won't do.
		std::vector<Foundation::Vec2> fillVertices;
		std::vector<uint16_t>		  fillIndices;
		Foundation::Rect			  aabb; // world meters
		Foundation::Color			  matColor;
		bool						  built = false;
		ecs::EntityID				  entity = ecs::kInvalidEntity; // per-frame progress source
	};

	/// The part a pending removal is taking off a built foundation, drawn over its floor.
	struct RemovalGeom {
		std::vector<Foundation::Vec2> ring; // world meters, CCW
		std::vector<Foundation::Vec2> fillVertices;
		std::vector<uint16_t>		  fillIndices;
		Foundation::Rect			  aabb;
	};

	/// An unbuilt wall drawn flat: its band cut at its openings and the junctions it owns, tessellated once, and its
	/// share of its flat region's outline, the seams where it meets a built wall included.
	struct FlatWallGeom {
		std::vector<Foundation::Vec2>				 fillVertices; // world meters
		std::vector<uint16_t>						 fillIndices;
		std::vector<std::array<Foundation::Vec2, 2>> outline;
		Foundation::Rect							 aabb; // world meters, fill and outline together
		Foundation::Color							 matColor;
		ecs::EntityID								 entity = ecs::kInvalidEntity;
	};

	/// An opening drawn flat: one on an unbuilt wall, or on a wall of a rejected graph.
	struct OpeningGeom {
		std::vector<Foundation::Vec2> footprint; // oriented rect, 4 world corners
		Foundation::Rect			  aabb;
		Foundation::Color			  matColor;
		bool						  window = false;
		bool						  built = false;
		ecs::EntityID				  entity = ecs::kInvalidEntity;
	};

	/// See file header. refresh() is a no-op while the world's version, the rendering revision, and the undrawable
	/// segments are unchanged.
	class CommittedGeometryCache {
	  public:
		/// `undrawable` (ascending): every segment of a graph whose wall view could not be built; such a graph draws as a
		/// rejected one.
		void refresh(const construction::ConstructionWorld& world, std::span<const construction::SegmentId> undrawable);

		[[nodiscard]] const std::vector<FoundationGeom>& foundations() const { return foundations_; }
		[[nodiscard]] const std::vector<RemovalGeom>&	 removals() const { return removals_; }
		[[nodiscard]] const std::vector<FlatWallGeom>&	 flatWalls() const { return flatWalls_; }
		[[nodiscard]] const std::vector<OpeningGeom>&	 openings() const { return openings_; }

		/// Centerlines of the wall graphs resolveWallBands rejected; the renderer
		/// draws these instead (reject-don't-repair, no garbage bands).
		[[nodiscard]] const std::vector<std::array<Foundation::Vec2, 2>>& fallbackCenterlines() const {
			return fallbackCenterlines_;
		}

	  private:
		void rebuild(const construction::ConstructionWorld& world, std::span<const construction::SegmentId> undrawable);

		std::vector<FoundationGeom>					 foundations_;
		std::vector<RemovalGeom>					 removals_;
		std::vector<FlatWallGeom>					 flatWalls_;
		std::vector<OpeningGeom>					 openings_;
		std::vector<std::array<Foundation::Vec2, 2>> fallbackCenterlines_;
		// Each rejected graph (its segment ids, endpoints, and half thicknesses)
		// as of the last rebuild, so its warning logs once until it changes.
		std::set<std::vector<std::int64_t>> loggedRejectedGraphs_;
		// Never matches a real version (they start at 0), so the first refresh builds.
		std::uint64_t builtVersion_ = ~0ULL;
		std::uint64_t builtRenderingRevision_ = ~0ULL;
		// The undrawable segments refresh last took, ascending.
		std::vector<construction::SegmentId> builtUndrawable_;
	};

} // namespace world_sim
