#include "ChunkManager.h"

#include "world/coordinates/WorldGrid.h"

#include <cedar/utils/Log.h>
#include <worldgen/sampling/LandingSite.h>

#include <algorithm>
#include <cassert>
#include <chrono>
#include <exception>
#include <iterator>
#include <utility>

namespace world {

	// No landing anchor lies in the last worldgen::kJoinLineMarginRows rows before a join line
	// (docs/technical/world-coordinates.md 2.4), so nothing a landing loads reaches past it. The drop is at most
	// kSpawnSearchRadiusMeters from the anchor; from it the camera loads kLandingLoadRadius chunks round the drop's and
	// each colonist holds out to kMoverFarFloorMeters round itself (above a default sight's), so both must stay inside
	// the margin from an anchor at its row's north edge.
	static_assert(
		worldgen::kSpawnSearchRadiusMeters + static_cast<double>(ChunkManager::kLandingLoadRadius * kChunkSize) <=
			worldgen::kJoinLineMarginRows * kChunkSize,
		"the camera's load round the drop stays clear of the join line"
	);
	static_assert(
		worldgen::kSpawnSearchRadiusMeters + static_cast<double>(kMoverFarFloorMeters) <= worldgen::kJoinLineMarginRows * kChunkSize,
		"a colonist's hold round the drop stays clear of the join line"
	);

	namespace {

		bool coordLess(const ChunkCoordinate& a, const ChunkCoordinate& b) {
			if (a.sheet() != b.sheet()) {
				return a.sheet() < b.sheet();
			}
			return a.row() != b.row() ? a.row() < b.row() : a.column() < b.column();
		}

	} // namespace

	ChunkManager::ChunkManager(std::unique_ptr<IWorldSampler> worldSampler, grove::CanopyCover canopyCover, size_t workerCount)
		: sampler(std::move(worldSampler)),
		  canopyCover(canopyCover),
		  jobQueue(std::make_unique<ChunkJobs>(workerCount)) {}

	void ChunkManager::update(WorldPoint cameraCenter) {
		pollGeneratedChunks();
		moveViewHold(cameraCenter.chunk());
		pollViewBuilds();
	}

	void ChunkManager::moveViewHold(ChunkCoordinate center) {
		const WorldGrid& grid = WorldGrid::active();
		bool			 viewChanged = false;
		if (viewSquareStale || center != cameraChunk) {
			viewSquareStale = false;
			cameraChunk = center;
			viewSquare.clear();
			appendSpan(grid, {center, -cameraLoadRadius, -cameraLoadRadius, cameraLoadRadius, cameraLoadRadius}, viewSquare);
			std::vector<ChunkCoordinate> trailing;
			std::erase_if(viewHeld, [&](const ChunkCoordinate& coordinate) {
				if (grid.chebyshevDistance(coordinate, center) <= cameraUnloadRadius) {
					return false;
				}
				trailing.push_back(coordinate);
				return true;
			});
			reportInOrder(trailing, ChunkChangeKind::ViewLeft);
			for (const ChunkCoordinate& coordinate : trailing) {
				dropView(coordinate);
			}
			releaseChunks(HoldKind::View, trailing);
			viewWaiting.clear();
			std::copy_if(viewSquare.begin(), viewSquare.end(), std::back_inserter(viewWaiting), [this](const ChunkCoordinate& coordinate) {
				return !heldBy(coordinate, HoldKind::View);
			});
			viewChanged = true;
		}
		// A chunk of the square that can't show yet is asked again each frame: seen ground only grows.
		std::vector<ChunkCoordinate> arriving;
		std::erase_if(viewWaiting, [&](const ChunkCoordinate& coordinate) {
			if (cameraLoads && !cameraLoads(coordinate)) {
				return false;
			}
			arriving.push_back(coordinate);
			return true;
		});
		if (!arriving.empty()) {
			holdChunks(HoldKind::View, arriving);
			reportInOrder(arriving, ChunkChangeKind::ViewEntered);
			for (const ChunkCoordinate& coordinate : arriving) {
				buildView(coordinate);
			}
			viewHeld.insert(viewHeld.end(), arriving.begin(), arriving.end());
			viewChanged = true;
		}
		if (viewChanged) {
			inView.clear();
			std::copy_if(viewSquare.begin(), viewSquare.end(), std::back_inserter(inView), [this](const ChunkCoordinate& coordinate) {
				return heldBy(coordinate, HoldKind::View);
			});
		}
	}

	void ChunkManager::hold(HoldKind kind, std::span<const ChunkCoordinate> coordinates) {
		assert(kind != HoldKind::View && "the View hold is the camera's own");
		holdChunks(kind, coordinates);
	}

	void ChunkManager::release(HoldKind kind, std::span<const ChunkCoordinate> coordinates) {
		assert(kind != HoldKind::View && "the View hold is the camera's own");
		releaseChunks(kind, coordinates);
	}

	void ChunkManager::holdChunks(HoldKind kind, std::span<const ChunkCoordinate> coordinates) {
		const auto slot = static_cast<size_t>(kind);
		for (const ChunkCoordinate& coordinate : coordinates) {
			HoldRecord& record = holdRecords[coordinate];
			++record.counts[slot];
			if (record.total++ == 0 && !isLoaded(coordinate)) {
				loadChunk(coordinate, kind == HoldKind::View ? ChunkJobPriority::View : priorityOf(coordinate));
			}
		}
	}

	void ChunkManager::releaseChunks(HoldKind kind, std::span<const ChunkCoordinate> coordinates) {
		const auto					 slot = static_cast<size_t>(kind);
		std::vector<ChunkCoordinate> unloaded;
		for (const ChunkCoordinate& coordinate : coordinates) {
			const auto found = holdRecords.find(coordinate);
			assert(found != holdRecords.end() && found->second.counts[slot] > 0 && "a hold given back that was never taken");
			if (found == holdRecords.end() || found->second.counts[slot] == 0) {
				continue;
			}
			--found->second.counts[slot];
			if (--found->second.total == 0) {
				holdRecords.erase(found);
				unload(coordinate, unloaded);
			}
		}
		reportInOrder(unloaded, ChunkChangeKind::Unloaded);
	}

	uint32_t ChunkManager::holdCount(ChunkCoordinate coordinate, HoldKind kind) const {
		const auto found = holdRecords.find(coordinate);
		return found != holdRecords.end() ? found->second.counts[static_cast<size_t>(kind)] : 0;
	}

	void ChunkManager::unload(ChunkCoordinate coordinate, std::vector<ChunkCoordinate>& unloaded) {
		if (chunks.erase(coordinate) > 0) {
			LOG_DEBUG(Engine, "Unloaded chunk (%d, %d)", coordinate.column(), coordinate.row());
			placedChunkSet.erase(coordinate);
			unloaded.push_back(coordinate);
			return;
		}
		// A job not started never runs; one running finishes into a chunk nobody keeps.
		if (const auto found = generating.find(coordinate); found != generating.end()) {
			jobQueue->cancel(found->second.job);
			generating.erase(found);
		}
	}

	const Chunk* ChunkManager::getChunk(ChunkCoordinate coord) const {
		const auto found = chunks.find(coord);
		return found != chunks.end() ? found->second.get() : nullptr;
	}

	std::shared_ptr<const Chunk> ChunkManager::sharedChunk(ChunkCoordinate coord) const {
		const auto found = chunks.find(coord);
		return found != chunks.end() ? found->second : nullptr;
	}

	void ChunkManager::markPlaced(ChunkCoordinate coord) {
		if (groundReady(coord) && placedChunkSet.insert(coord).second) {
			report(coord, ChunkChangeKind::Placed);
		}
	}

	void ChunkManager::rebuildGround(ChunkCoordinate coord) {
		const auto found = chunks.find(coord);
		if (found == chunks.end()) {
			return;
		}
		auto rebuilt = std::make_shared<Chunk>(coord, sampler->sampleChunk(coord), sampler->getWorldSeed(), sampler->grid(), canopyCover);
		rebuilt->continueVersions(*found->second);
		rebuilt->generate();
		found->second = std::move(rebuilt);
		placedChunkSet.erase(coord);
		report(coord, ChunkChangeKind::GroundRebuilt);
		if (heldBy(coord, HoldKind::View)) {
			buildView(coord);
		}
	}

	std::shared_ptr<ChunkChanges> ChunkManager::subscribe() {
		auto reader = std::make_shared<ChunkChanges>();
		std::vector<ChunkCoordinate> generated;
		generated.reserve(chunks.size());
		for (const auto& [coord, chunk] : chunks) {
			generated.push_back(coord);
		}
		std::vector<ChunkCoordinate> handedOver(placedChunkSet.begin(), placedChunkSet.end());
		std::vector<ChunkCoordinate> viewed(viewHeld);
		std::sort(generated.begin(), generated.end(), coordLess);
		std::sort(handedOver.begin(), handedOver.end(), coordLess);
		std::sort(viewed.begin(), viewed.end(), coordLess);
		for (const ChunkCoordinate& coord : generated) {
			reader->changes.push_back({coord, ChunkChangeKind::GroundReady});
		}
		for (const ChunkCoordinate& coord : handedOver) {
			reader->changes.push_back({coord, ChunkChangeKind::Placed});
		}
		for (const ChunkCoordinate& coord : viewed) {
			reader->changes.push_back({coord, ChunkChangeKind::ViewEntered});
		}
		std::erase_if(readers, [](const std::weak_ptr<ChunkChanges>& earlier) { return earlier.expired(); });
		readers.push_back(reader);
		return reader;
	}

	void ChunkManager::reportInOrder(std::vector<ChunkCoordinate>& coords, ChunkChangeKind kind) {
		std::sort(coords.begin(), coords.end(), coordLess);
		for (const ChunkCoordinate& coord : coords) {
			report(coord, kind);
		}
	}

	void ChunkManager::report(ChunkCoordinate coord, ChunkChangeKind kind) {
		std::erase_if(readers, [coord, kind](const std::weak_ptr<ChunkChanges>& reader) {
			const std::shared_ptr<ChunkChanges> list = reader.lock();
			if (list == nullptr) {
				return true;
			}
			list->changes.push_back({coord, kind});
			return false;
		});
	}

	std::vector<const Chunk*> ChunkManager::getLoadedChunks() const {
		std::vector<const Chunk*> result;
		result.reserve(chunks.size());
		for (const auto& [coord, chunk] : chunks) {
			result.push_back(chunk.get());
		}
		std::sort(result.begin(), result.end(), [](const Chunk* a, const Chunk* b) { return coordLess(a->coordinate(), b->coordinate()); });
		return result;
	}

	std::vector<const Chunk*> ChunkManager::getVisibleChunks(WorldPoint low, glm::dvec2 sizeMeters) const {
		std::vector<const Chunk*> result;
		for (const ChunkCoordinate& coord : WorldGrid::active().chunksCovering(low, sizeMeters)) {
			if (const Chunk* chunk = getChunk(coord); chunk != nullptr) {
				result.push_back(chunk);
			}
		}
		return result;
	}

	ChunkJobPriority ChunkManager::priorityOf(ChunkCoordinate coord) const {
		return WorldGrid::active().chebyshevDistance(coord, cameraChunk) <= cameraLoadRadius ? ChunkJobPriority::View : ChunkJobPriority::Hold;
	}

	void ChunkManager::loadChunk(ChunkCoordinate coord, ChunkJobPriority priority) {
		// Sampling, the chunk's 2.5 MB of arrays, and its 262k tiles are all made on a worker: tens of ms a chunk
		// that used to hitch the frame when scrolling crossed a chunk row.
		const IWorldSampler*	 source = sampler.get();
		const grove::CanopyCover cover = canopyCover;
		generating.emplace(
			coord,
			Generation{
				jobQueue->submit<std::shared_ptr<Chunk>>(
					priority,
					[source, coord, cover]() {
						auto chunk = std::make_shared<Chunk>(coord, source->sampleChunk(coord), source->getWorldSeed(), source->grid(), cover);
						chunk->generate();
						return chunk;
					}
				),
				std::chrono::steady_clock::now()
			}
		);
		LOG_DEBUG(Engine, "Loading chunk (%d, %d)", coord.column(), coord.row());
	}

	void ChunkManager::pollGeneratedChunks() {
		std::vector<ChunkCoordinate> ready;
		for (auto it = generating.begin(); it != generating.end();) {
			if (!it->second.job.done()) {
				++it;
				continue;
			}
			const ChunkCoordinate coord = it->first;
			Generation			  generation = std::move(it->second);
			it = generating.erase(it);
			try {
				chunks.emplace(coord, generation.job.take());
			} catch (const std::exception& failure) {
				LOG_ERROR(Engine, "Chunk (%d, %d) failed to generate: %s", coord.column(), coord.row(), failure.what());
				continue;
			}
			ready.push_back(coord);
			LOG_DEBUG(
				Engine,
				"Loaded chunk (%d, %d) %.1f ms after its request",
				coord.column(),
				coord.row(),
				std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - generation.requested).count()
			);
		}
		reportInOrder(ready, ChunkChangeKind::GroundReady);
		for (const ChunkCoordinate& coord : ready) {
			if (heldBy(coord, HoldKind::View)) {
				buildView(coord);
			}
		}
	}

	void ChunkManager::buildView(ChunkCoordinate coordinate) {
		const auto found = chunks.find(coordinate);
		if (found == chunks.end()) {
			return;
		}
		if (const auto queued = viewBuilds.find(coordinate); queued != viewBuilds.end()) {
			jobQueue->cancel(queued->second.job);
			viewBuilds.erase(queued);
		}
		const std::shared_ptr<const Chunk> source = found->second;
		viewBuilds.emplace(
			coordinate,
			ViewBuild{
				jobQueue->submit<std::shared_ptr<const ChunkView>>(
					ChunkJobPriority::View, [source]() { return std::make_shared<const ChunkView>(source->buildView()); }
				),
				found->second
			}
		);
	}

	void ChunkManager::dropView(ChunkCoordinate coordinate) {
		if (const auto queued = viewBuilds.find(coordinate); queued != viewBuilds.end()) {
			jobQueue->cancel(queued->second.job);
			viewBuilds.erase(queued);
		}
		if (const auto found = chunks.find(coordinate); found != chunks.end()) {
			found->second->dropView();
		}
	}

	void ChunkManager::pollViewBuilds() {
		for (auto it = viewBuilds.begin(); it != viewBuilds.end();) {
			if (!it->second.job.done()) {
				++it;
				continue;
			}
			const ChunkCoordinate coord = it->first;
			ViewBuild			  build = std::move(it->second);
			it = viewBuilds.erase(it);
			try {
				build.chunk->setView(build.job.take());
				++builtViewCount;
			} catch (const std::exception& failure) {
				LOG_ERROR(Engine, "Chunk (%d, %d) failed to build its view: %s", coord.column(), coord.row(), failure.what());
			}
		}
	}

	void ChunkManager::finishPendingGeneration() {
		for (auto& [coord, generation] : generating) {
			generation.job.wait();
		}
		pollGeneratedChunks();
		for (auto& [coord, build] : viewBuilds) {
			build.job.wait();
		}
		pollViewBuilds();
	}

} // namespace world
