#include "ChunkManager.h"

#include "world/coordinates/WorldGrid.h"

#include <cedar/utils/Log.h>
#include <worldgen/sampling/LandingSite.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <optional>
#include <utility>

namespace world {

	// No landing anchor lies in the last worldgen::kJoinLineMarginRows rows before a join line
	// (docs/technical/world-coordinates.md 2.4), so nothing a landing loads reaches past it. The drop is at most
	// kSpawnSearchRadiusMeters from the anchor; from it the camera loads kLandingLoadRadius chunks round the drop's and
	// each colonist holds kMinAnchorKeepRangeMeters round itself (above a default sight's), so both must stay inside
	// the margin from an anchor at its row's north edge.
	static_assert(
		worldgen::kSpawnSearchRadiusMeters + static_cast<double>(ChunkManager::kLandingLoadRadius * kChunkSize) <=
			worldgen::kJoinLineMarginRows * kChunkSize,
		"the camera's load round the drop stays clear of the join line"
	);
	static_assert(
		worldgen::kSpawnSearchRadiusMeters + static_cast<double>(ChunkManager::kMinAnchorKeepRangeMeters) <=
			worldgen::kJoinLineMarginRows * kChunkSize,
		"a colonist's hold round the drop stays clear of the join line"
	);

	namespace {

		/// A block of chunks around a centre chunk, in steps from it, inclusive; empty when a first step is past its last.
		struct ChunkSpan {
			ChunkCoordinate center;
			int32_t			firstColumnStep = 0;
			int32_t			firstRowStep = 0;
			int32_t			lastColumnStep = -1;
			int32_t			lastRowStep = -1;

			bool operator==(const ChunkSpan&) const = default;
		};

		/// The chunks whose square overlaps the open square of half-side `range` around
		/// `point`. Open, so an anchor exactly `range` from a border doesn't reach across it
		/// and a keep range of half a chunk holds at most two chunks per axis.
		ChunkSpan chunksWithin(WorldPoint point, float range) {
			const glm::dvec2 inChunk = point.metersInChunk();
			const auto		 reach = static_cast<double>(range);
			const auto		 chunkMeters = static_cast<double>(kChunkWorldSize);
			auto			 first = [&](double at) { return static_cast<int32_t>(std::floor((at - reach) / chunkMeters)); };
			auto			 last = [&](double at) { return static_cast<int32_t>(std::ceil((at + reach) / chunkMeters)) - 1; };
			return {point.chunk(), first(inChunk.x), first(inChunk.y), last(inChunk.x), last(inChunk.y)};
		}

		/// The span's chunks through the grid, which wraps the column and leaves out a chunk past the sheet's edge.
		void appendSpan(const WorldGrid& grid, const ChunkSpan& span, std::vector<ChunkCoordinate>& out) {
			for (int32_t row = span.firstRowStep; row <= span.lastRowStep; ++row) {
				for (int32_t column = span.firstColumnStep; column <= span.lastColumnStep; ++column) {
					if (const std::optional<ChunkCoordinate> chunk = grid.neighbor(span.center, column, row)) {
						out.push_back(*chunk);
					}
				}
			}
		}

		bool coordLess(const ChunkCoordinate& a, const ChunkCoordinate& b) {
			if (a.sheet() != b.sheet()) {
				return a.sheet() < b.sheet();
			}
			return a.row() != b.row() ? a.row() < b.row() : a.column() < b.column();
		}

		void sortUnique(std::vector<ChunkCoordinate>& coords) {
			std::sort(coords.begin(), coords.end(), coordLess);
			coords.erase(std::unique(coords.begin(), coords.end()), coords.end());
		}

	} // namespace

	ChunkManager::ChunkManager(std::unique_ptr<IWorldSampler> worldSampler, grove::CanopyCover canopyCover, size_t workerCount)
		: sampler(std::move(worldSampler)),
		  canopyCover(canopyCover),
		  jobQueue(std::make_unique<ChunkJobs>(workerCount)) {}

	void ChunkManager::update(WorldPoint cameraCenter, std::span<const ChunkAnchor> anchors) {
		pollGeneratedChunks();

		const WorldGrid& grid = WorldGrid::active();
		cameraChunk = cameraCenter.chunk();
		std::vector<ChunkCoordinate> cameraChunks;
		appendSpan(grid, {cameraChunk, -cameraLoadRadius, -cameraLoadRadius, cameraLoadRadius, cameraLoadRadius}, cameraChunks);
		for (const ChunkCoordinate& coord : cameraChunks) {
			if (!isLoaded(coord) && (!cameraLoads || cameraLoads(coord))) {
				loadChunk(coord, ChunkJobPriority::View);
			}
		}

		gatherAnchorChunks(grid, anchors);
		for (const ChunkCoordinate& coord : anchorLoadChunks) {
			if (!isLoaded(coord)) {
				loadChunk(coord, ChunkJobPriority::Hold);
			}
		}

		unloadUnheldChunks();
	}

	void ChunkManager::gatherAnchorChunks(const WorldGrid& grid, std::span<const ChunkAnchor> anchors) {
		anchorLoadChunks.clear();
		anchorKeepChunks.clear();

		// Movers cluster, so consecutive anchors mostly cover the same chunks; skipping
		// a repeat of the previous span keeps the sort below at the size of the
		// distinct chunks rather than the anchor count.
		ChunkSpan lastLoad;
		ChunkSpan lastKeep;
		for (const ChunkAnchor& anchor : anchors) {
			const ChunkSpan load = chunksWithin(anchor.position, anchorLoadRange(anchor.rangeMeters));
			if (load != lastLoad) {
				appendSpan(grid, load, anchorLoadChunks);
				lastLoad = load;
			}
			const ChunkSpan keep = chunksWithin(anchor.position, anchorKeepRange(anchor.rangeMeters));
			if (keep != lastKeep) {
				appendSpan(grid, keep, anchorKeepChunks);
				lastKeep = keep;
			}
		}
		sortUnique(anchorLoadChunks);
		sortUnique(anchorKeepChunks);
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
	}

	std::shared_ptr<ChunkChanges> ChunkManager::subscribe() {
		auto reader = std::make_shared<ChunkChanges>();
		std::vector<ChunkCoordinate> generated;
		generated.reserve(chunks.size());
		for (const auto& [coord, chunk] : chunks) {
			generated.push_back(coord);
		}
		std::vector<ChunkCoordinate> handedOver(placedChunkSet.begin(), placedChunkSet.end());
		std::sort(generated.begin(), generated.end(), coordLess);
		std::sort(handedOver.begin(), handedOver.end(), coordLess);
		for (const ChunkCoordinate& coord : generated) {
			reader->changes.push_back({coord, ChunkChangeKind::GroundReady});
		}
		for (const ChunkCoordinate& coord : handedOver) {
			reader->changes.push_back({coord, ChunkChangeKind::Placed});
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
	}

	void ChunkManager::finishPendingGeneration() {
		for (auto& [coord, generation] : generating) {
			generation.job.wait();
		}
		pollGeneratedChunks();
	}

	bool ChunkManager::held(const WorldGrid& grid, ChunkCoordinate coord) const {
		return grid.chebyshevDistance(coord, cameraChunk) <= cameraUnloadRadius ||
			   std::binary_search(anchorKeepChunks.begin(), anchorKeepChunks.end(), coord, coordLess);
	}

	void ChunkManager::unloadUnheldChunks() {
		const WorldGrid&			 grid = WorldGrid::active();
		std::vector<ChunkCoordinate> unloaded;
		for (auto it = chunks.begin(); it != chunks.end();) {
			if (held(grid, it->first)) {
				++it;
				continue;
			}
			const ChunkCoordinate coord = it->first;
			LOG_DEBUG(Engine, "Unloaded chunk (%d, %d)", coord.column(), coord.row());
			it = chunks.erase(it);
			placedChunkSet.erase(coord);
			unloaded.push_back(coord);
		}
		reportInOrder(unloaded, ChunkChangeKind::Unloaded);
		// A job not started never runs; one running finishes into a chunk nobody keeps.
		for (auto it = generating.begin(); it != generating.end();) {
			if (held(grid, it->first)) {
				++it;
				continue;
			}
			jobQueue->cancel(it->second.job);
			it = generating.erase(it);
		}
	}

} // namespace world
