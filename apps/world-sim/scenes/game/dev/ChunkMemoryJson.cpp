#include "scenes/game/dev/ChunkMemoryJson.h"

#include "scenes/game/dev/DevCoordinate.h"
#include "scenes/game/dev/DevJson.h"

#include <world/Biome.h>
#include <world/chunk/Chunk.h>
#include <world/chunk/ChunkManager.h>

#include <sstream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
// psapi.h needs windows.h first
#include <psapi.h>
#endif

namespace world_sim {

	namespace {

		/// Whether a thing holds the chunk: a hold of any kind but the camera's View.
		bool heldByThing(const world::ChunkManager& chunks, world::ChunkCoordinate chunk) {
			for (size_t kind = 0; kind < world::kHoldKindCount; ++kind) {
				const auto holdKind = static_cast<world::HoldKind>(kind);
				if (holdKind != world::HoldKind::View && chunks.heldBy(chunk, holdKind)) {
					return true;
				}
			}
			return false;
		}

	} // namespace

	size_t thingHeldChunkCount(const world::ChunkManager& chunks) {
		size_t count = 0;
		for (const world::Chunk* chunk : chunks.getLoadedChunks()) {
			count += heldByThing(chunks, chunk->coordinate()) ? 1 : 0;
		}
		return count;
	}

	ChunkMemoryReport chunkMemoryReport(const ChunkMemorySources& sources) {
		ChunkMemoryReport report;
		for (const world::Chunk* chunk : sources.chunks->getLoadedChunks()) {
			ChunkMemoryRow row;
			row.chunk = chunk->coordinate();
			row.ready = sources.chunks->groundReady(row.chunk);
			row.placed = sources.chunks->placed(row.chunk);
			for (size_t kind = 0; kind < world::kHoldKindCount; ++kind) {
				row.holds[kind] = sources.chunks->holdCount(row.chunk, static_cast<world::HoldKind>(kind));
			}
			row.held = heldByThing(*sources.chunks, row.chunk);
			row.biome = world::biomeToString(chunk->primaryBiome());
			row.ground = chunk->memoryBytes();
			if (sources.placement != nullptr) {
				if (const assets::SpatialIndex* index = sources.placement->getChunkIndex(row.chunk)) {
					row.placedEntities = index->size();
				}
				row.placement = sources.placement->placedChunkMemory(row.chunk);
			}
			if (sources.drawing) {
				row.drawing = sources.drawing(row.chunk);
			}
			report.rows.push_back(std::move(row));
		}
		if (sources.placement != nullptr) {
			for (const world::ChunkCoordinate chunk : sources.placement->recordedChunks()) {
				if (sources.chunks->getChunk(chunk) == nullptr) {
					report.unloadedRecords += sources.placement->placedChunkMemory(chunk).records;
				}
			}
		}
		return report;
	}

	namespace {

		constexpr std::array<const char*, world::kHoldKindCount> kHoldKindNames = {"mover", "building", "furniture", "crate", "site", "view"};

		void writeHolds(std::ostringstream& out, const std::array<uint64_t, world::kHoldKindCount>& holds) {
			out << "\"holds\":{";
			for (size_t kind = 0; kind < holds.size(); ++kind) {
				out << (kind == 0 ? "" : ",") << '"' << kHoldKindNames[kind] << "\":" << holds[kind];
			}
			out << "}";
		}

		/// Chunks and their bytes in the process's memory.
		struct HeldTotal {
			size_t chunks = 0;
			size_t cpu = 0;
		};

		void writeHeldTotal(std::ostringstream& out, const HeldTotal& total) {
			out << "{\"chunks\":" << total.chunks << ",\"cpu\":" << total.cpu << "}";
		}

		void writeOptional(std::ostringstream& out, std::optional<uint64_t> value) {
			if (value) {
				out << *value;
			} else {
				out << "null";
			}
		}

	} // namespace

	std::string chunkMemoryJson(const ChunkMemoryReport& report, const ProcessMemory& process) {
		const std::vector<ChunkMemoryRow>& rows = report.rows;
		std::ostringstream				   out;
		size_t			   ready = 0;
		size_t			   placed = 0;
		size_t			   drawn = 0;
		size_t			   ground = 0;
		size_t			   placement = 0;
		size_t			   defNames = 0;
		size_t			   drawingCpu = 0;
		size_t			   cpu = 0;
		size_t			   gpu = 0;
		std::array<uint64_t, world::kHoldKindCount> holds{};
		HeldTotal										held;
		std::array<HeldTotal, world::kHoldKindCount>	heldByKind{};
		out << "{\"chunks\":[";
		for (size_t i = 0; i < rows.size(); ++i) {
			const ChunkMemoryRow& row = rows[i];
			const world::ChunkMemory& part = row.ground;
			const assets::SpatialIndex::Memory& index = row.placement.index;
			out << (i == 0 ? "" : ",") << "{\"chunk\":\"" << devChunkText(row.chunk) << "\",\"biome\":\"" << jsonEscape(row.biome)
				<< "\",\"ready\":" << (row.ready ? "true" : "false") << ",\"placed\":" << (row.placed ? "true" : "false")
				<< ",\"drawn\":" << (row.drawing.drawn ? "true" : "false") << ",\"entities\":" << row.placedEntities << ",";
			writeHolds(out, row.holds);
			out << ",\"ground\":{\"tiles\":" << part.tiles << ",\"renderTiles\":" << part.renderTiles << ",\"groundMacro\":" << part.groundMacro
				<< ",\"distanceField\":" << part.distanceField << ",\"terrainPolygons\":" << part.terrainPolygons << ",\"hydrology\":" << part.hydrology
				<< ",\"other\":" << part.other << ",\"total\":" << part.total() << "},\"placement\":{\"cells\":" << index.cells
				<< ",\"entities\":" << index.entities << ",\"defNames\":" << index.defNames << ",\"records\":" << row.placement.records
				<< ",\"total\":" << row.placement.total() << "},\"drawing\":{\"textureGpu\":" << row.drawing.textureGpu << ",\"bakedGpu\":"
				<< row.drawing.bakedGpu << ",\"bakedPending\":" << row.drawing.bakedPending << ",\"groundcover\":" << row.drawing.groundcover
				<< ",\"depthStatics\":" << row.drawing.depthStatics << "},\"cpu\":" << row.cpu() << ",\"gpu\":" << row.drawing.gpu() << "}";
			ready += row.ready ? 1 : 0;
			placed += row.placed ? 1 : 0;
			drawn += row.drawing.drawn ? 1 : 0;
			ground += part.total();
			placement += row.placement.total();
			defNames += index.defNames;
			drawingCpu += row.drawing.cpu();
			cpu += row.cpu();
			gpu += row.drawing.gpu();
			for (size_t kind = 0; kind < holds.size(); ++kind) {
				holds[kind] += row.holds[kind];
				if (row.holds[kind] > 0) {
					++heldByKind[kind].chunks;
					heldByKind[kind].cpu += row.cpu();
				}
			}
			if (row.held) {
				++held.chunks;
				held.cpu += row.cpu();
			}
		}
		out << "],\"totals\":{\"chunks\":" << rows.size() << ",\"ready\":" << ready << ",\"placed\":" << placed << ",\"drawn\":" << drawn
			<< ",\"ground\":" << ground << ",\"placement\":" << placement << ",\"defNames\":" << defNames << ",\"drawingCpu\":" << drawingCpu
			<< ",\"cpu\":" << cpu << ",\"gpu\":" << gpu << ",\"unloadedRecords\":" << report.unloadedRecords << ",";
		writeHolds(out, holds);
		out << ",\"held\":";
		writeHeldTotal(out, held);
		out << ",\"heldByKind\":{";
		for (size_t kind = 0; kind < heldByKind.size(); ++kind) {
			out << (kind == 0 ? "" : ",") << '"' << kHoldKindNames[kind] << "\":";
			writeHeldTotal(out, heldByKind[kind]);
		}
		out << "}},\"processPrivateBytes\":";
		writeOptional(out, process.privateBytes);
		out << ",\"processHeapBytes\":";
		writeOptional(out, process.heapBytes);
		out << "}";
		return out.str();
	}

	ProcessMemory processMemory() {
		ProcessMemory memory;
#ifdef _WIN32
		PROCESS_MEMORY_COUNTERS_EX counters{};
		if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters)) != 0) {
			memory.privateBytes = static_cast<uint64_t>(counters.PrivateUsage);
		}
		HEAP_SUMMARY summary{};
		summary.cb = sizeof(summary);
		if (HeapSummary(GetProcessHeap(), 0, &summary) != 0) {
			memory.heapBytes = static_cast<uint64_t>(summary.cbAllocated);
		}
#endif
		return memory;
	}

} // namespace world_sim
