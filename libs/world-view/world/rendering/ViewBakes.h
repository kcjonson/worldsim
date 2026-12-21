#pragma once

// ViewBakes - What drawing a placed chunk holds follows the camera's view (docs/technical/world-coordinates.md section 9).
// A placed chunk's short statics are baked as a chunk job when it enters the view, or when it is placed again while in
// view, and what its drawing holds goes when it leaves the trail. A chunk no camera draws is never baked. A bake that
// throws is tried again, as a chunk's generation is: 30 frames later, then 60, and given up after the third failure.

#include "assets/placement/BakedEntityMesh.h"
#include "assets/placement/PlacementExecutor.h"
#include "world/chunk/ChunkChanges.h"
#include "world/chunk/ChunkCoordinate.h"
#include "world/chunk/ChunkJobs.h"
#include "world/chunk/ChunkManager.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace worldview {

	/// A chunk's baked short statics, with the edit counts of the index they were baked from
	/// (PlacementExecutor::staticEdits), so an edit made while the bake ran is baked again.
	struct ViewBake {
		world::ChunkCoordinate					   coordinate;
		assets::BakedChunkCPUData				   mesh;
		assets::PlacementExecutor::SubRegionCounts edits{};
	};

	/// What changed in the chunks drawn since the last update, in the order to apply it.
	struct ViewDrawingChanges {
		/// Chunks whose drawing goes: they left the trail, or what they were placed with went.
		std::vector<world::ChunkCoordinate> dropped;
		/// Bakes that finished, for upload, in the order they were queued.
		std::vector<ViewBake> baked;
	};

	/// The template a static bakes from, from the asset registry; null for groundcover, which is instanced (the sub-region
	/// rebake reads the whole index, so the lookup keeps that rule). Safe on a chunk worker.
	[[nodiscard]] assets::TemplateLookup registryTemplates();

	class ViewBakes {
	  public:
		/// `templates` must be safe to call on a chunk worker.
		ViewBakes(world::ChunkManager& chunks, const assets::PlacementExecutor& executor, assets::TemplateLookup templates = registryTemplates());

		ViewBakes(const ViewBakes&) = delete;
		ViewBakes& operator=(const ViewBakes&) = delete;
		ViewBakes(ViewBakes&&) = delete;
		ViewBakes& operator=(ViewBakes&&) = delete;
		/// A bake job reads only what it was given, so one left queued or running needs nothing kept for it.
		~ViewBakes() = default;

		/// Follows the chunk manager's changes and its view since the last call, then hands out the bakes that finished.
		/// Costs the changes and the jobs in flight, and the trail when the view moved; never the placed chunks.
		[[nodiscard]] ViewDrawingChanges update();

		/// Blocks until every bake queued is done; its results go out with the next update. A bake waiting to be tried again
		/// is not queued yet.
		void waitAll() const;

		/// Whether the chunk entered the view and has not left its trail since, so its drawing is kept.
		[[nodiscard]] bool drawn(world::ChunkCoordinate coordinate) const { return drawnChunks.contains(coordinate); }

		/// Bakes queued or running, and those waiting to be tried again.
		[[nodiscard]] size_t jobCount() const;

		/// Every bake queued since this began, a chunk counted again each time it is baked again.
		[[nodiscard]] uint64_t bakesQueued() const { return queuedTotal; }

		/// Whether every placed chunk in view has had its bake handed out, or been given up on.
		[[nodiscard]] bool viewBaked() const;

	  private:
		/// The view as the chunk manager last laid it, row by row: its square moves with the camera's chunk, zoom and window,
		/// and a chunk only joins it inside a square that stays, so its ends and its size change whenever it does.
		struct ViewShape {
			world::ChunkCoordinate first;
			world::ChunkCoordinate last;
			size_t				   chunkCount = 0;
			int32_t				   loadRadius = 0;
			int32_t				   unloadRadius = 0;

			bool operator==(const ViewShape&) const = default;
		};

		void followChanges(ViewDrawingChanges& out);
		void followView(ViewDrawingChanges& out);
		void queueBake(world::ChunkCoordinate coordinate);
		void cancelBake(world::ChunkCoordinate coordinate);
		void bakeFailed(world::ChunkCoordinate coordinate, const char* reason);
		void followRetries();
		[[nodiscard]] bool inView(world::ChunkCoordinate coordinate) const;
		/// Whether a bake takes the static: tall occluders draw live, and groundcover is instanced.
		[[nodiscard]] bool baked(const assets::PlacedEntity& entity);

		world::ChunkManager&				 chunks;
		const assets::PlacementExecutor&	 executor;
		assets::TemplateLookup				 templates;
		std::shared_ptr<world::ChunkChanges> changes;
		std::optional<ViewShape>			 lastView;

		/// The chunks drawn, each with whether its bake has been handed out since it entered or was last placed.
		std::unordered_map<world::ChunkCoordinate, bool> drawnChunks;

		/// In the order queued.
		std::vector<std::pair<world::ChunkCoordinate, world::ChunkJob<ViewBake>>> pending;
		uint64_t																 queuedTotal = 0;

		/// A bake that threw, waiting to be tried again: the attempts made so far, and the frames left to wait.
		struct BakeRetry {
			int32_t attempts = 0;
			int32_t framesLeft = 0;
		};
		/// How many times a chunk's bake is tried before it is given up on.
		static constexpr int32_t kBakeAttempts = 3;
		/// Chunks whose bake threw, waiting (frames left) or queued again (none left); an entry goes when the bake is handed
		/// out, given up on, or the chunk dropped.
		std::unordered_map<world::ChunkCoordinate, BakeRetry> retries;

		/// Whether each template id is groundcover's, as the asset registry's generation had them.
		enum class TemplateKind : uint8_t { Unknown, Baked, Groundcover };
		std::vector<TemplateKind> templateKinds;
		uint64_t				  templateGeneration = 0;
	};

} // namespace worldview
