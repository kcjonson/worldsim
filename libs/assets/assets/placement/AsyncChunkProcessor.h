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

#include <algorithm>
#include <cstdint>
#include <exception>
#include <limits>
#include <map>
#include <memory>
#include <optional>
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
		/// Then up to `most` placements that finished are published. They land in the order their ground did, whichever worker
		/// is done first, but those someone stands on or holds go before all that is only looked at, and wait for none of it.
		/// One that failed is not tried again until its ground is made again.
		/// @return Number of placements published this call
		size_t update(size_t most = kPublishedPerUpdate) {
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
			return publishFinished(most);
		}

		/// Waits for every pending job and publishes it.
		void waitAll() {
			for (const auto& [chunk, placing] : pending) {
				placing.job.wait();
			}
			publishFinished(pending.size());
		}

		/// What lands costs the frame it lands in, so a game that is being played takes a few at a time.
		static constexpr size_t kPublishedPerUpdate = 2;
		static constexpr size_t kAll = std::numeric_limits<size_t>::max();

		[[nodiscard]] size_t pendingCount() const { return pending.size(); }
		[[nodiscard]] bool	 hasPending() const { return !pending.empty(); }
		[[nodiscard]] bool	 isProcessing(world::ChunkCoordinate chunk) const { return pending.contains(chunk); }

	  private:
		struct Placing {
			world::ChunkJob<AsyncChunkPlacementResult> job;
			uint64_t								   version = 0; // of the ground it is placed on
			uint64_t								   turn = 0;	// in the order they were queued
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
			pending.emplace(
				chunk,
				Placing{
					.job = with.ground.jobs().submit<AsyncChunkPlacementResult>(
						world::ChunkJobPriority::View,
						[&placement = with.placement, context = std::move(context)] {
							AsyncChunkPlacementResult result = placement.computeChunkEntities(context);
							result.entities = {}; // the index has them all, and freeing them takes milliseconds
							return result;
						}
					),
					.version = with.ground.version(chunk),
					.turn = ++turns,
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
				freeOnWorker(with.placement.unloadChunk(chunk));
			}
		}

		[[nodiscard]] bool isSimulated(world::ChunkCoordinate chunk) const {
			return with.ground.ground(chunk, world::globe::GroundScope::Simulation) != nullptr;
		}

		// Whichever thread lets go of a chunk's things last frees them all, one by one.
		template <typename Things>
		void freeOnWorker(Things things) {
			static_cast<void>(with.ground.jobs().submit<bool>(
				world::ChunkJobPriority::Hold,
				[held = std::make_shared<std::optional<Things>>(std::move(things))] {
					held->reset();
					return true;
				}
			));
		}

		size_t publishFinished(size_t most) {
			std::erase_if(abandoned, [this](world::ChunkJob<AsyncChunkPlacementResult>& job) {
				if (!job.done()) {
					return false;
				}
				freeOnWorker(std::move(job));
				return true;
			});
			std::vector<std::pair<uint64_t, world::ChunkCoordinate>> simulated;
			std::vector<std::pair<uint64_t, world::ChunkCoordinate>> onlyViewed;
			for (const auto& [chunk, placing] : pending) {
				(isSimulated(chunk) ? simulated : onlyViewed).emplace_back(placing.turn, chunk);
			}
			size_t published = 0;
			for (auto* line : {&simulated, &onlyViewed}) {
				std::ranges::sort(*line);
				for (const auto& [turn, chunk] : *line) {
					const auto placing = pending.find(chunk);
					if (published == most || !placing->second.job.done()) {
						break;
					}
					try {
						with.placement.storeChunkResult(placing->second.job.take());
						with.ground.markPlaced(chunk, placing->second.version);
						++published;
					} catch (const std::exception& failure) {
						LOG_ERROR(Engine, "Placement of chunk %s failed: %s", world::chunkText(chunk).c_str(), failure.what());
					}
					pending.erase(placing);
				}
			}
			return published;
		}

		Args										 with;
		std::shared_ptr<const globe::PlantPlacement> plants;
		std::shared_ptr<world::globe::GroundChanges> changes;
		std::map<world::ChunkCoordinate, Placing>	 pending;
		uint64_t									 turns = 0;
		// Dropped after they started: waited for before the executor they read can go, never published
		std::vector<world::ChunkJob<AsyncChunkPlacementResult>> abandoned;
	};

} // namespace assets
