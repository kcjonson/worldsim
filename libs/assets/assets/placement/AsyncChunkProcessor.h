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
#include <array>
#include <chrono>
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
		using Clock = std::chrono::steady_clock;
		using Duration = Clock::duration;

		struct Args {
			world::globe::GroundKeeper&				   ground;
			std::shared_ptr<const world::PlanetGround> planet;
			PlacementExecutor&						   placement;
			uint64_t								   worldSeed = 0;
			world::SurfaceFieldParams				   field; // as the ground was painted
		};
		/// The jobs run on the keeper's workers, and the processor follows the keeper's changes from the chunks it holds now
		/// on, leaving those already placed as they are. A chunk is laid out the same whichever scene, and whichever load,
		/// places it.
		explicit AsyncChunkProcessor(Args args)
			: with(std::move(args)),
			  plants(
				  std::make_shared<const globe::PlantPlacement>(globe::PlantPlacement::Args{
					  .registry = AssetRegistry::Get(),
					  .spawnOrder = with.placement.getSpawnOrder(),
					  .chunks = *with.planet->chunks(),
					  .worldSeed = with.worldSeed
				  })
			  ),
			  changes(with.ground.subscribe(world::globe::GroundScope::All)),
			  letGo(with.ground.jobs()) {}

		AsyncChunkProcessor(const AsyncChunkProcessor&) = delete;
		AsyncChunkProcessor& operator=(const AsyncChunkProcessor&) = delete;
		AsyncChunkProcessor(AsyncChunkProcessor&&) = delete;
		AsyncChunkProcessor& operator=(AsyncChunkProcessor&&) = delete;

		/// Cancels the queued jobs and waits for the running ones, which read the executor; publishes none of them.
		~AsyncChunkProcessor() {
			for (auto& [chunk, placing] : pending) {
				letGo.add(std::move(placing.job));
			}
		}

		/// Follows the ground since the last call, after the keeper's update: a chunk that was dropped has its placement
		/// cancelled and its things dropped, one whose ground is made is queued unless it is placed already, and one with other
		/// ground is placed afresh.
		/// Then placements that finished are published until that has taken `most`, those a view holds first. Whatever it took,
		/// one of those lands and one of the rest, and none waits for one still being placed: nothing in the simulation goes by
		/// the order, which was up to the workers that made the ground already.
		/// One that failed is not tried again until its ground is made again.
		/// @return Number of placements published this call
		size_t update(Duration most = kPublishingTime) {
			for (const world::globe::GroundChange& change : changes->take()) {
				switch (change.kind) {
					case world::globe::GroundChangeKind::Dropped:
						drop(change.name);
						break;
					case world::globe::GroundChangeKind::Ready:
						// The loading scene's processor placed it for the game's.
						if (isPlaced(change.name)) {
							break;
						}
						[[fallthrough]];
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
			publishFinished(kAll);
		}

		/// What lands costs the frame it lands in.
		static constexpr Duration kPublishingTime = std::chrono::milliseconds(2);
		static constexpr Duration kNone = Duration::zero();
		static constexpr Duration kAll = Duration::max();

		[[nodiscard]] bool hasPending() const { return !pending.empty(); }
		[[nodiscard]] bool isProcessing(world::ChunkCoordinate chunk) const { return pending.contains(chunk); }

	  private:
		struct Placing {
			world::ChunkJob<AsyncChunkPlacementResult> job;
			uint64_t								   version = 0; // of the ground it is placed on
			uint64_t								   turn = 0;	// in the order they were queued
		};

		// Whether its things stand on the ground it has now.
		[[nodiscard]] bool isPlaced(world::ChunkCoordinate chunk) const {
			return with.ground.isPlaced(chunk, world::globe::GroundScope::All) && with.placement.getChunkIndex(chunk) != nullptr;
		}

		void place(world::ChunkCoordinate chunk) {
			using world::globe::GroundScope;
			ChunkPlacementContext context{
				.coord = chunk,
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
				letGo.add(std::move(placing->second.job));
				pending.erase(placing);
			}
			if (with.placement.getChunkIndex(chunk) != nullptr) {
				spend(with.placement.unloadChunk(chunk));
			}
		}

		template <typename Things>
		void spend(Things things) {
			with.ground.jobs().freeLater(std::make_shared<Things>(std::move(things)));
		}

		size_t publishFinished(Duration most) {
			letGo.freeDone();
			if (most == kNone) {
				return 0;
			}
			std::array<std::vector<std::pair<uint64_t, world::ChunkCoordinate>>, 2> lines; // in view, and the rest
			for (const auto& [chunk, placing] : pending) {
				if (placing.job.done()) {
					lines[with.ground.loader().isHeldBy(chunk, world::HoldKind::View) ? 0 : 1].emplace_back(placing.turn, chunk);
				}
			}
			const Clock::time_point began = Clock::now();
			size_t					published = 0;
			for (auto& line : lines) {
				std::ranges::sort(line);
				for (size_t i = 0; i < line.size() && (i == 0 || Clock::now() - began < most); ++i) {
					const world::ChunkCoordinate chunk = line[i].second;
					const auto					 placing = pending.find(chunk);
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
		world::LetGoJobs<AsyncChunkPlacementResult>	 letGo; // last: they read the executor
	};

} // namespace assets
