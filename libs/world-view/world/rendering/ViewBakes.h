#pragma once

// ViewBakes - What drawing a placed chunk holds follows the camera's view (docs/technical/world-coordinates.md section 9).
// It follows the ground keeper's changes: a placed chunk's short statics are baked as a chunk job once a view holds it and
// it is in view, again when it is placed again, and what its drawing holds goes when no view holds it any more. A chunk no
// camera draws is never baked. A bake that throws is tried again as ground is (ChunkLoader::kAttempts), then given up on.

#include "assets/placement/BakedEntityMesh.h"
#include "assets/placement/PlacementExecutor.h"
#include "world/rendering/StandingFlora.h"
#include "world/chunk/ChunkCoordinate.h"
#include "world/chunk/ChunkJobs.h"
#include "world/globe/GroundKeeper.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace worldview {

	/// A chunk's baked short statics, with the edit counts of the index they were baked from
	/// (PlacementExecutor::staticEdits), so an edit made while the bake ran is baked again.
	struct ViewBake {
		world::ChunkCoordinate					   coordinate;
		ChunkFlora								   flora;
		assets::PlacementExecutor::SubRegionCounts edits{};
	};

	/// What changed in the chunks drawn since the last update, in the order to apply it.
	struct ViewDrawingChanges {
		/// Chunks whose drawing goes: no view holds them, or what they were placed with went.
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
		ViewBakes(world::globe::GroundKeeper& ground, const assets::PlacementExecutor& executor, assets::TemplateLookup templates = registryTemplates());

		ViewBakes(const ViewBakes&) = delete;
		ViewBakes& operator=(const ViewBakes&) = delete;
		ViewBakes(ViewBakes&&) = delete;
		ViewBakes& operator=(ViewBakes&&) = delete;
		/// Cancels the bakes still queued and waits for the running ones, which read the templates.
		~ViewBakes();

		/// Follows the keeper's changes since the last call, asks for bakes of those in view that need one, the first first,
		/// then hands out the bakes that finished.
		[[nodiscard]] ViewDrawingChanges update(std::span<const world::ChunkCoordinate> inView);

		/// Blocks until every bake queued is done; its results go out with the next update. A bake waiting to be tried again
		/// is not queued yet.
		void waitAll() const;

		/// Whether a view holds the chunk, so its drawing is kept.
		[[nodiscard]] bool drawn(world::ChunkCoordinate coordinate) const { return drawnChunks.contains(coordinate); }

		/// Bakes queued or running, and those waiting to be tried again.
		[[nodiscard]] size_t jobCount() const;

		/// Every bake queued since this began, a chunk counted again each time it is baked again.
		[[nodiscard]] uint64_t bakesQueued() const { return queuedTotal; }

		/// Whether every placed chunk in view has had its bake handed out, or been given up on.
		[[nodiscard]] bool viewBaked(std::span<const world::ChunkCoordinate> inView) const;

	  private:
		/// Where a held chunk's bake stands since a view first held it or was last placed.
		enum class BakeState : uint8_t { Unbaked, Queued, Baked };

		void followChanges(ViewDrawingChanges& out);
		/// Queues the bake of each unbaked chunk that is placed and in view, past any wait for a retry.
		void queueWaiting(std::span<const world::ChunkCoordinate> inView);
		void queueBake(world::ChunkCoordinate coordinate);
		void markUnbaked(world::ChunkCoordinate coordinate);
		void cancelBake(world::ChunkCoordinate coordinate);
		void bakeFailed(world::ChunkCoordinate coordinate, const char* reason);
		void followRetries();
		/// Whether a bake takes the static: tall occluders draw live, and groundcover is instanced.
		[[nodiscard]] bool bakesStatic(const assets::PlacedEntity& entity);

		world::globe::GroundKeeper&				 ground;
		const assets::PlacementExecutor&	 executor;
		assets::TemplateLookup				 templates;
		std::shared_ptr<world::globe::GroundChanges> changes;

		/// Every chunk a view holds, with its bake's state.
		std::unordered_map<world::ChunkCoordinate, BakeState> drawnChunks;
		/// The chunks of drawnChunks still Unbaked: not placed yet, out of view, or waiting
		/// for a retry. Usually empty, so the frame walks nothing; otherwise the view is walked.
		std::unordered_set<world::ChunkCoordinate> unbaked;

		/// In the order queued.
		std::vector<std::pair<world::ChunkCoordinate, world::ChunkJob<ViewBake>>> pending;
		uint64_t																 queuedTotal = 0;

		/// A bake that threw, waiting to be tried again: the attempts made so far, and the frames left to wait.
		struct BakeRetry {
			int32_t attempts = 0;
			int32_t framesLeft = 0;
		};
		/// Chunks whose bake threw, waiting (frames left) or queued again (none left); an entry goes when the bake is handed
		/// out, given up on, or the chunk dropped.
		std::unordered_map<world::ChunkCoordinate, BakeRetry> retries;

		/// A snapshot walks the chunk's whole index on the main thread, about 4 ms for a grassland chunk, so a frame takes
		/// one and the rest of the view waits its turn in view order.
		static constexpr int32_t kSnapshotsPerFrame = 1;

		/// Whether each template id is groundcover's, as the asset registry's generation had them.
		enum class TemplateKind : uint8_t { Unknown, Baked, Groundcover };
		std::vector<TemplateKind> templateKinds;
		uint64_t				  templateGeneration = 0;

		world::LetGoJobs<ViewBake> letGo; // last: they read the templates
	};

} // namespace worldview
