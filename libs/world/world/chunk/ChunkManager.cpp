#include "ChunkManager.h"

#include "world/coordinates/WorldGrid.h"

#include <cedar/utils/Log.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace world {

	namespace {

		// Chunks are held as heldChunkOf numbers them: a point's held chunk, and its metres from that chunk's corner.
		struct HeldPlace {
			ChunkCoordinate chunk;
			glm::dvec2		meters{0.0};
		};

		HeldPlace heldPlaceOf(WorldPoint point) {
			const ChunkCoordinate chunk = heldChunkOf(point);
			return {chunk, offsetExact(WorldPoint(chunk, glm::dvec2(0.0)), point)};
		}

		int32_t chunkSteps(double meters) {
			return static_cast<int32_t>(std::floor(meters / static_cast<double>(kChunkWorldSize)));
		}

		/// A block of chunks on one sheet, inclusive; empty when a first is past its last.
		struct ChunkSpan {
			Sheet	sheet = Sheet::Main;
			int32_t firstColumn = 0;
			int32_t firstRow = 0;
			int32_t lastColumn = -1;
			int32_t lastRow = -1;

			bool operator==(const ChunkSpan&) const = default;
		};

		/// The chunks whose square overlaps the open square of half-side `range` around
		/// `point`. Open, so an anchor exactly `range` from a border doesn't reach across it
		/// and a keep range of half a chunk holds at most two chunks per axis.
		ChunkSpan chunksWithin(WorldPoint point, float range) {
			const HeldPlace place = heldPlaceOf(point);
			const auto		reach = static_cast<double>(range);
			const auto		chunkMeters = static_cast<double>(kChunkWorldSize);
			auto			first = [&](double at) { return static_cast<int32_t>(std::floor((at - reach) / chunkMeters)); };
			auto			last = [&](double at) { return static_cast<int32_t>(std::ceil((at + reach) / chunkMeters)) - 1; };
			return {
				place.chunk.sheet(),
				place.chunk.column() + first(place.meters.x),
				place.chunk.row() + first(place.meters.y),
				place.chunk.column() + last(place.meters.x),
				place.chunk.row() + last(place.meters.y),
			};
		}

		void appendSpan(const ChunkSpan& span, std::vector<ChunkCoordinate>& out) {
			for (int32_t row = span.firstRow; row <= span.lastRow; ++row) {
				for (int32_t column = span.firstColumn; column <= span.lastColumn; ++column) {
					out.emplace_back(span.sheet, column, row);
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

	ChunkManager::ChunkManager(std::unique_ptr<IWorldSampler> worldSampler, grove::CanopyCover canopyCover)
		: sampler(std::move(worldSampler)),
		  canopyCover(canopyCover) {}

	void ChunkManager::update(WorldPoint cameraCenter, std::span<const ChunkAnchor> anchors) {
		// Integrate any chunks whose generation worker finished
		pollGeneratedChunks();

		cameraChunk = heldChunkOf(cameraCenter);
		std::vector<ChunkCoordinate> cameraChunks;
		appendSpan(
			{cameraChunk.sheet(),
			 cameraChunk.column() - cameraLoadRadius,
			 cameraChunk.row() - cameraLoadRadius,
			 cameraChunk.column() + cameraLoadRadius,
			 cameraChunk.row() + cameraLoadRadius},
			cameraChunks
		);
		for (const ChunkCoordinate& coord : cameraChunks) {
			if (chunks.find(coord) == chunks.end() && (!cameraLoads || cameraLoads(coord))) {
				loadChunk(coord);
			}
		}

		gatherAnchorChunks(anchors);
		for (const ChunkCoordinate& coord : anchorLoadChunks) {
			if (chunks.find(coord) == chunks.end()) {
				loadChunk(coord);
			}
		}

		// Runs every update, not only when something moved: chunks are exempt while
		// their generation worker is in flight, so a sweep gated on movement could
		// strand finished chunks behind a camera and anchors that stopped.
		unloadUnheldChunks();
	}

	void ChunkManager::gatherAnchorChunks(std::span<const ChunkAnchor> anchors) {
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
				appendSpan(load, anchorLoadChunks);
				lastLoad = load;
			}
			const ChunkSpan keep = chunksWithin(anchor.position, anchorKeepRange(anchor.rangeMeters));
			if (keep != lastKeep) {
				appendSpan(keep, anchorKeepChunks);
				lastKeep = keep;
			}
		}
		sortUnique(anchorLoadChunks);
		sortUnique(anchorKeepChunks);
	}

	Chunk* ChunkManager::getChunk(ChunkCoordinate coord) {
		auto it = chunks.find(coord);
		if (it != chunks.end()) {
			it->second->touch();
			return it->second.get();
		}
		return nullptr;
	}

	const Chunk* ChunkManager::getChunk(ChunkCoordinate coord) const {
		auto it = chunks.find(coord);
		if (it != chunks.end()) {
			it->second->touch();
			return it->second.get();
		}
		return nullptr;
	}

	std::vector<Chunk*> ChunkManager::getLoadedChunks() {
		std::vector<Chunk*> result;
		result.reserve(chunks.size());
		for (const auto& [coord, chunk] : chunks) {
			result.push_back(chunk.get());
		}
		std::sort(result.begin(), result.end(), [](const Chunk* a, const Chunk* b) { return coordLess(a->coordinate(), b->coordinate()); });
		return result;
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
		const HeldPlace				 place = heldPlaceOf(low);
		const glm::dvec2			 high = place.meters + sizeMeters;
		std::vector<ChunkCoordinate> covered;
		appendSpan(
			{place.chunk.sheet(),
			 place.chunk.column(),
			 place.chunk.row(),
			 place.chunk.column() + chunkSteps(high.x),
			 place.chunk.row() + chunkSteps(high.y)},
			covered
		);
		std::vector<const Chunk*> result;
		for (const ChunkCoordinate& coord : covered) {
			if (const Chunk* chunk = getChunk(coord); chunk != nullptr) {
				result.push_back(chunk);
			}
		}
		return result;
	}

	void ChunkManager::loadChunk(ChunkCoordinate coord) {
		// Sample world data for this chunk (cheap; stays on the main thread)
		ChunkSampleResult sampleResult = sampler->sampleChunk(coord);

		auto chunk = std::make_unique<Chunk>(coord, std::move(sampleResult), sampler->getWorldSeed(), canopyCover, sampler->grid());

		// Generate the 262k tiles on a worker thread: this takes tens of ms per
		// chunk and used to hitch the frame when scrolling crossed a chunk row.
		// Consumers gate on chunk->isReady(); pollGeneratedChunks() retires the
		// task once the worker finishes.
		Chunk* rawChunk = chunk.get();
		chunks[coord] = std::move(chunk);
		generating.push_back(
			{coord, std::async(std::launch::async, [rawChunk]() { rawChunk->generate(); }), std::chrono::steady_clock::now()}
		);

		LOG_DEBUG(Engine, "Loading chunk (%d, %d)", coord.column(), coord.row());
	}

	void ChunkManager::pollGeneratedChunks() {
		for (auto it = generating.begin(); it != generating.end();) {
			if (it->task.valid() && it->task.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready) {
				it->task.get();
				LOG_DEBUG(
					Engine,
					"Loaded chunk (%d, %d) %.1f ms after its request",
					it->coord.column(),
					it->coord.row(),
					std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - it->requested).count()
				);
				it = generating.erase(it);
			} else {
				++it;
			}
		}
	}

	void ChunkManager::finishPendingGeneration() {
		for (Generation& generation : generating) {
			if (generation.task.valid()) {
				generation.task.get();
			}
		}
		generating.clear();
	}

	bool ChunkManager::isGenerating(ChunkCoordinate coord) const {
		for (const Generation& generation : generating) {
			if (generation.coord == coord) {
				return true;
			}
		}
		return false;
	}

	void ChunkManager::unloadUnheldChunks() {
		const WorldGrid&			 grid = WorldGrid::active();
		std::vector<ChunkCoordinate> toUnload;
		for (const auto& [coord, chunk] : chunks) {
			if (grid.chebyshevDistance(coord, cameraChunk) <= cameraUnloadRadius) {
				continue;
			}
			if (std::binary_search(anchorKeepChunks.begin(), anchorKeepChunks.end(), coord, coordLess)) {
				continue;
			}
			// Never unload a chunk whose generation worker still references it
			if (isGenerating(coord)) {
				continue;
			}
			toUnload.push_back(coord);
		}

		for (const auto& coord : toUnload) {
			LOG_DEBUG(Engine, "Unloaded chunk (%d, %d)", coord.column(), coord.row());
			chunks.erase(coord);
		}
	}

} // namespace world
