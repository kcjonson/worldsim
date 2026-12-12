#pragma once

// Everything walls draw with height (docs/technical/rendering/walls-with-height.md, section 9): each wall graph's
// shape, cached against ConstructionWorld::version() and the view config revision, and its view at the reference
// level, cached against its shape, region steps, lift, level, and both config revisions, resident on the GPU one mesh a
// chunk and drawn by index range through the base shader. Main thread only.

#include "world/rendering/WallView.h"

#include <assets/ViewConfig.h>
#include <construction/ConstructionWorld.h>
#include <construction/WallShape.h>
#include <cedar/primitives/InstanceData.h>
#include <world/camera/WorldCamera.h>

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace worldview {

	struct WallViewsSync {
		const construction::ConstructionWorld& world;
		const assets::ViewConfig&			   config;
		std::uint64_t						   viewRevision = 0;
		std::uint64_t						   renderingRevision = 0;
		WallLook							   look = WallLook::ShortWalls;
	};

	struct WallViewsDraw {
		const world::WorldCamera& camera;
		int						  viewportWidth = 0;
		int						  viewportHeight = 0;
		float					  pixelsPerMeter = 1.0F; // at zoom 1
	};

	/// One graph as `what=walls` reports it (section 10.3).
	struct WallGraphReport {
		std::size_t segments = 0;
		std::size_t chunks = 0;
		std::size_t strips = 0;
		std::size_t regions = 0;
		float		level = 0.0F;
		std::size_t viewsResident = 0;
	};

	struct WallViewsReport {
		WallLook					 look = WallLook::ShortWalls;
		float						 lift = 0.0F;
		std::vector<WallGraphReport> graphs;
		std::uint32_t				 stripsDrawn = 0;
		std::uint32_t				 chunksDrawn = 0;
		std::uint64_t				 viewBuilds = 0;
		/// View keys computed since the game started: still at rest, as viewBuilds is.
		std::uint64_t viewKeys = 0;
	};

	class WallViews {
	  public:
		WallViews() = default;
		/// Tests cut chunks under another budget and hold them to another limit (WallBuild::chunkVertexBudget,
		/// chunkVertexLimit). The limit is at most kWallChunkVertexLimit: a chunk's indices are 16-bit, and one past it
		/// would wrap.
		WallViews(std::uint32_t chunkVertexBudget, std::uint32_t chunkVertexLimit)
			: chunkVertexBudget(chunkVertexBudget),
			  chunkVertexLimit(chunkVertexLimit) {
			assert(chunkVertexLimit <= kWallChunkVertexLimit);
		}
		WallViews(const WallViews&) = delete;
		WallViews& operator=(const WallViews&) = delete;
		WallViews(WallViews&&) = delete;
		WallViews& operator=(WallViews&&) = delete;
		~WallViews() = default;

		/// Follows the world and the configs: shapes again when the world's version or the view config moved, a view
		/// again where its key moved. A graph that kept its shape keeps its view.
		void sync(const WallViewsSync& input);

		/// Uploads each view not yet resident, then draws each chunk of each graph whose box the camera sees.
		void draw(const WallViewsDraw& input);

		[[nodiscard]] WallViewsReport report() const;

		/// Each graph's view on the CPU, in shape order, for tests.
		[[nodiscard]] std::vector<const WallView*> views() const;

		/// Each graph's view key revisions, (view config, rendering), for tests.
		[[nodiscard]] std::vector<std::pair<std::uint64_t, std::uint64_t>> viewRevisions() const;

		/// Every segment of a graph whose view could not be built, ascending: the flat pass draws those graphs as
		/// rejected (sections 5.3, 7.6, 7.7).
		[[nodiscard]] const std::vector<construction::SegmentId>& undrawableSegments() const { return undrawable; }

	  private:
		struct Graph {
			construction::WallGraphShape		  shape;
			std::vector<std::uint16_t>		  steps; // per segment
			std::vector<construction::WallRegion> regions;
			std::uint64_t						  viewKey = 0;
			std::uint64_t						  viewRevision = 0;
			std::uint64_t						  renderingRevision = 0;
			WallView							  view;
			std::vector<cedar::InstancedMeshHandle> handles; // one a chunk once resident
			bool								  resident = false;
			/// The plan box of the footprint in world metres, grown by the stroke half width and up by the lift.
			float minX = 0.0F;
			float minY = 0.0F;
			float maxX = 0.0F;
			float maxY = 0.0F;
		};

		void buildView(Graph& graph, const WallViewsSync& input, std::uint64_t viewKey);

		std::vector<Graph> graphs;
		std::uint64_t	   shapesVersion = ~0ULL;
		std::uint64_t	   shapesViewRevision = ~0ULL;
		std::uint64_t	   builds = 0;
		std::uint64_t	   keyComputations = 0;
		std::uint64_t	   keysRenderingRevision = ~0ULL;
		float			   keysHeightMeters = 0.0F;
		std::vector<construction::SegmentId> undrawable;
		WallLook		   look = WallLook::ShortWalls;
		float			   lift = 0.0F;
		std::uint32_t	   chunksDrawn = 0;
		std::uint32_t	   chunkVertexBudget = kWallChunkVertexBudget;
		std::uint32_t	   chunkVertexLimit = kWallChunkVertexLimit;
	};

} // namespace worldview
