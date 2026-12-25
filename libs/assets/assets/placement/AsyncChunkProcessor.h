#pragma once

// AsyncChunkProcessor - Places a generated chunk's entities as a chunk job (world::ChunkJobs)
// Shared between GameLoadingScene (bulk initial loading) and GameScene (runtime streaming)
//
// A job only places: baking a chunk's meshes for drawing is a job of its own, queued when the chunk
// enters the camera's view (worldview::ViewBakes), so a chunk nothing draws is never baked.

#include "PlacementExecutor.h"
#include "globe/PlantPlacement.h"

#include "assets/AssetRegistry.h"

#include <cedar/utils/Log.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/chunk/ChunkJobs.h>
#include <world/chunk/SurfaceFieldParams.h>
#include <world/globe/GroundKeeper.h>
#include <world/planet/PlanetGround.h>

#include <cstdint>
#include <exception>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace assets {

	/// Queues a placement job for each chunk whose ground is made, hands the results to the executor on the game thread, and
	/// marks each chunk placed with the keeper as it does.
	class AsyncChunkProcessor {
	  public:
		struct Args {
			world::globe::GroundKeeper&				   ground;
			std::shared_ptr<const world::PlanetGround> planet;
			PlacementExecutor&						   placement;
			uint64_t								   worldSeed = 0;
			world::SurfaceFieldParams				   field; // as the ground was painted
		};
		/// The jobs run on the keeper's workers, and the processor follows the keeper's changes from the chunks it holds now
		/// on. A chunk is laid out the same whichever scene, and whichever load, places it.
		explicit AsyncChunkProcessor(Args args)
			: with(std::move(args)),
			  plants(std::make_shared<const globe::PlantPlacement>(globe::PlantPlacement::Args{
				  .registry = AssetRegistry::Get(), .spawnOrder = with.placement.getSpawnOrder(), .chunks = *with.planet->chunks(), .worldSeed = with.worldSeed
			  })),
			  changes(with.ground.subscribe(world::globe::GroundScope::All)) {}

		AsyncChunkProcessor(const AsyncChunkProcessor&) = delete;
		AsyncChunkProcessor& operator=(const AsyncChunkProcessor&) = delete;
		AsyncChunkProcessor(AsyncChunkProcessor&&) = delete;
		AsyncChunkProcessor& operator=(AsyncChunkProcessor&&) = delete;

		/// Cancels the queued jobs and waits for the running ones, which read the executor; publishes none of them.
		~AsyncChunkProcessor() {
			for (auto& [chunk, placing] : pending) {
				if (!with.ground.jobs().cancel(placing.job)) {
					placing.job.wait();
				}
			}
			for (auto& job : abandoned) {
				job.wait();
			}
		}

		/// Follows the ground since the last call, after the keeper's update: a chunk that was dropped has its placement
		/// cancelled and its things dropped, one whose ground is made is queued, and one with other ground is placed afresh.
		/// Then the placements that finished are published. One that failed is not tried again until its ground is made again.
		/// @return Number of placements published this call
		size_t update() {
			for (const world::globe::GroundChange& change : changes->take()) {
				switch (change.kind) {
					case world::globe::GroundChangeKind::Dropped:
						drop(change.name);
						break;
					case world::globe::GroundChangeKind::Ready:
					case world::globe::GroundChangeKind::Remade:
						drop(change.name);
						place(change.name);
						break;
					case world::globe::GroundChangeKind::Placed:
						break;
				}
			}
			return publishFinished();
		}

		/// Waits for every pending job and publishes it.
		void waitAll() {
			for (const auto& [chunk, placing] : pending) {
				placing.job.wait();
			}
			publishFinished();
		}

		[[nodiscard]] size_t pendingCount() const { return pending.size(); }
		[[nodiscard]] bool	 hasPending() const { return !pending.empty(); }
		[[nodiscard]] bool	 isProcessing(world::ChunkCoordinate chunk) const { return pending.contains(chunk); }

	  private:
		struct Placing {
			world::ChunkJob<AsyncChunkPlacementResult> job;
			uint64_t								   version = 0; // of the ground it is placed on
		};

		void place(world::ChunkCoordinate chunk) {
			using world::globe::GroundScope;
			ChunkPlacementContext context{
				.coord = chunk,
				.worldSeed = with.worldSeed,
				.planet = with.planet,
				.ground = with.ground.ground(chunk, GroundScope::All),
				.field = with.field,
				.plants = plants,
			};
			if (context.ground == nullptr) {
				return;
			}
			const bool isViewed = with.ground.ground(chunk, GroundScope::View) != nullptr;
			pending.emplace(
				chunk,
				Placing{
					.job = with.ground.jobs().submit<AsyncChunkPlacementResult>(
						isViewed ? world::ChunkJobPriority::View : world::ChunkJobPriority::Hold,
						[&placement = with.placement, context = std::move(context)] { return placement.computeChunkEntities(context); }
					),
					.version = with.ground.version(chunk),
				}
			);
		}

		// A queued job never runs, and a running one finishes unpublished.
		void drop(world::ChunkCoordinate chunk) {
			if (const auto placing = pending.find(chunk); placing != pending.end()) {
				if (!with.ground.jobs().cancel(placing->second.job)) {
					abandoned.push_back(std::move(placing->second.job));
				}
				pending.erase(placing);
			}
			if (with.placement.getChunkIndex(chunk) != nullptr) {
				with.placement.unloadChunk(chunk);
			}
		}

		size_t publishFinished() {
			std::erase_if(abandoned, [](const world::ChunkJob<AsyncChunkPlacementResult>& job) { return job.done(); });
			size_t published = 0;
			for (auto placing = pending.begin(); placing != pending.end();) {
				if (!placing->second.job.done()) {
					++placing;
					continue;
				}
				try {
					with.placement.storeChunkResult(placing->second.job.take());
					with.ground.markPlaced(placing->first, placing->second.version);
					++published;
				} catch (const std::exception& failure) {
					LOG_ERROR(Engine, "Placement of chunk %s failed: %s", world::chunkText(placing->first).c_str(), failure.what());
				}
				placing = pending.erase(placing);
			}
			return published;
		}

		Args										 with;
		std::shared_ptr<const globe::PlantPlacement> plants;
		std::shared_ptr<world::globe::GroundChanges> changes;
		std::map<world::ChunkCoordinate, Placing>	 pending;
		// Dropped after they started: waited for before the executor they read can go, never published
		std::vector<world::ChunkJob<AsyncChunkPlacementResult>> abandoned;
	};

} // namespace assets
