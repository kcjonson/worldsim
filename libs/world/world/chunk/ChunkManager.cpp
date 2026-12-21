#include "ChunkManager.h"

#include "world/coordinates/WorldGrid.h"

#include <cedar/utils/Log.h>
#include <worldgen/sampling/LandingSite.h>

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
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

		/// The chunks a view centred on `center` touches, edges included, and `margin` more on each side.
		ChunkSpan viewSpanOf(WorldPoint center, glm::dvec2 viewSizeMeters, int32_t margin) {
			const glm::dvec2 inChunk = center.metersInChunk();
			const glm::dvec2 half = viewSizeMeters * 0.5;
			const auto		 chunkMeters = static_cast<double>(kChunkWorldSize);
			auto			 step = [&](double at) { return static_cast<int32_t>(std::floor(at / chunkMeters)); };
			return {
				center.chunk(),
				step(inChunk.x - half.x) - margin,
				step(inChunk.y - half.y) - margin,
				step(inChunk.x + half.x) + margin,
				step(inChunk.y + half.y) + margin
			};
		}

		/// The span grown by `steps` chunks on each side.
		ChunkSpan grown(ChunkSpan span, int32_t steps) {
			span.firstColumnStep -= steps;
			span.firstRowStep -= steps;
			span.lastColumnStep += steps;
			span.lastRowStep += steps;
			return span;
		}

		/// Whether the span has the chunk: its steps from the span's centre, the column counted the short way round on a
		/// sheet that wraps, as WorldGrid::chebyshevDistance counts it.
		bool spanHas(const WorldGrid& grid, const ChunkSpan& span, ChunkCoordinate chunk) {
			if (chunk.sheet() != span.center.sheet()) {
				return false;
			}
			int64_t columnSteps = static_cast<int64_t>(chunk.column()) - span.center.column();
			if (chunk.sheet() == Sheet::Main) {
				const int64_t columns = grid.columnsAround();
				columnSteps = ((columnSteps % columns) + columns) % columns;
				if (columnSteps > columns / 2) {
					columnSteps -= columns;
				}
			}
			const int64_t rowSteps = static_cast<int64_t>(chunk.row()) - span.center.row();
			return columnSteps >= span.firstColumnStep && columnSteps <= span.lastColumnStep && rowSteps >= span.firstRowStep &&
				   rowSteps <= span.lastRowStep;
		}

	} // namespace

	ChunkManager::ChunkManager(std::unique_ptr<IWorldSampler> worldSampler, grove::CanopyCover canopyCover, size_t workerCount)
		: sampler(std::move(worldSampler)),
		  canopyCover(canopyCover),
		  jobQueue(std::make_unique<ChunkJobs>(workerCount)) {}

	void ChunkManager::update(WorldPoint cameraCenter, glm::dvec2 viewSizeMeters) {
		startDueRetries(false);
		pollGeneratedChunks();
		moveViewHold(cameraCenter, viewSizeMeters);
		startDueViewRetries(false);
		pollViewBuilds();
	}

	void ChunkManager::moveViewHold(WorldPoint center, glm::dvec2 viewSizeMeters) {
		assert(cameraUnloadRadius >= cameraLoadRadius && "an unload radius under the load radius gives back the square's own edge");
		const WorldGrid& grid = WorldGrid::active();
		const ChunkSpan	 span = viewSpanOf(center, viewSizeMeters, cameraLoadRadius);
		bool			 viewChanged = false;
		if (viewSquareStale || span != viewSpan) {
			viewSquareStale = false;
			viewSpan = span;
			cameraChunk = center.chunk();
			viewSquare.clear();
			appendSpan(grid, span, viewSquare);
			const ChunkSpan				 kept = grown(span, cameraUnloadRadius - cameraLoadRadius);
			std::vector<ChunkCoordinate> trailing;
			std::erase_if(viewHeld, [&](const ChunkCoordinate& coordinate) {
				if (spanHas(grid, kept, coordinate)) {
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
		generationRetries.erase(coordinate);
		groundOrder.erase(coordinate);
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
		return spanHas(WorldGrid::active(), viewSpan, coord) ? ChunkJobPriority::View : ChunkJobPriority::Hold;
	}

	void ChunkManager::loadChunk(ChunkCoordinate coord, ChunkJobPriority priority, int32_t attempt) {
		// Sampling, the chunk's 2.5 MB of arrays, and its 262k tiles are all made on a worker: tens of ms a chunk
		// that used to hitch the frame when scrolling crossed a chunk row.
		const IWorldSampler*	 source = sampler.get();
		const grove::CanopyCover cover = canopyCover;
		const auto queued = generating.emplace(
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
				std::chrono::steady_clock::now(),
				attempt
			}
		).first;
		groundOrder.try_emplace(coord, queued->second.job.order());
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
				retryGeneration(coord, generation.attempts);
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

	void ChunkManager::buildView(ChunkCoordinate coordinate, int32_t attempt) {
		const auto found = chunks.find(coordinate);
		if (found == chunks.end()) {
			return;
		}
		viewRetries.erase(coordinate);
		if (const auto queued = viewBuilds.find(coordinate); queued != viewBuilds.end()) {
			jobQueue->cancel(queued->second.job);
			viewBuilds.erase(queued);
		}
		const std::shared_ptr<const Chunk>						source = found->second;
		std::function<std::shared_ptr<const ChunkView>()>		work = [source]() { return std::make_shared<const ChunkView>(source->buildView()); };
		const auto												ordered = groundOrder.find(coordinate);
		ChunkJob<std::shared_ptr<const ChunkView>>				job = ordered != groundOrder.end()
																	  ? jobQueue->submitAt(ordered->second, std::move(work))
																	  : jobQueue->submit(ChunkJobPriority::View, std::move(work));
		viewBuilds.emplace(coordinate, ViewBuild{std::move(job), found->second, attempt});
	}

	void ChunkManager::dropView(ChunkCoordinate coordinate) {
		viewRetries.erase(coordinate);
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
				LOG_ERROR(
					Engine, "Chunk (%d, %d) failed to build its view (attempt %d): %s", coord.column(), coord.row(), build.attempts, failure.what()
				);
				if (build.attempts < kGenerationAttempts) {
					constexpr int32_t kFirstWaitFrames = 30;
					viewRetries[coord] = {build.attempts, kFirstWaitFrames << (build.attempts - 1)};
				}
			}
		}
	}

	void ChunkManager::startDueViewRetries(bool now) {
		std::vector<std::pair<ChunkCoordinate, int32_t>> due;
		for (auto it = viewRetries.begin(); it != viewRetries.end();) {
			if (!now && --it->second.framesLeft > 0) {
				++it;
				continue;
			}
			due.emplace_back(it->first, it->second.attempts);
			it = viewRetries.erase(it);
		}
		std::sort(due.begin(), due.end(), [](const auto& a, const auto& b) { return coordLess(a.first, b.first); });
		for (const auto& [coord, attemptsMade] : due) {
			buildView(coord, attemptsMade + 1);
		}
	}

	void ChunkManager::retryGeneration(ChunkCoordinate coord, int32_t attemptsMade) {
		assert(holdRecords.contains(coord) && "a chunk nothing holds is not generating");
		if (attemptsMade >= kGenerationAttempts) {
			LOG_ERROR(Engine, "Chunk (%d, %d) gave up after %d attempts; it stays unloaded while it is held", coord.column(), coord.row(), attemptsMade);
			return;
		}
		// 30 frames after the first failure, 60 after the second: a sampler that keeps throwing never fills the queue.
		constexpr int32_t kFirstWaitFrames = 30;
		generationRetries[coord] = {attemptsMade, kFirstWaitFrames << (attemptsMade - 1)};
	}

	void ChunkManager::startDueRetries(bool now) {
		std::vector<std::pair<ChunkCoordinate, int32_t>> due;
		for (auto it = generationRetries.begin(); it != generationRetries.end();) {
			if (!now && --it->second.framesLeft > 0) {
				++it;
				continue;
			}
			due.emplace_back(it->first, it->second.attempts);
			it = generationRetries.erase(it);
		}
		std::sort(due.begin(), due.end(), [](const auto& a, const auto& b) { return coordLess(a.first, b.first); });
		for (const auto& [coord, attemptsMade] : due) {
			loadChunk(coord, priorityOf(coord), attemptsMade + 1);
		}
	}

	void ChunkManager::finishPendingGeneration() {
		while (!generating.empty() || !generationRetries.empty()) {
			startDueRetries(true);
			for (auto& [coord, generation] : generating) {
				generation.job.wait();
			}
			pollGeneratedChunks();
		}
		while (!viewBuilds.empty() || !viewRetries.empty()) {
			startDueViewRetries(true);
			for (auto& [coord, build] : viewBuilds) {
				build.job.wait();
			}
			pollViewBuilds();
		}
	}

} // namespace world
