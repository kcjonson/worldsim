#pragma once

// What a loaded chunk's data costs in memory, and the counting rules every per-chunk memoryBytes() shares. Counted on
// demand for the dev views (/api/state?what=chunks): a container counts its capacity, not its size, since the capacity is
// what it holds, and a string counts its heap buffer only when it has outgrown the string's own small buffer. A hash
// table's nodes and buckets are counted at two links each, the most any of the three standard libraries keeps, so it
// reads high by a few bytes an element on libstdc++ and libc++. What any allocator keeps around a block is not counted.

#include <cstddef>
#include <string>
#include <vector>

namespace world {

	/// Bytes a vector holds for its elements.
	template <typename Element> [[nodiscard]] size_t vectorBytes(const std::vector<Element>& vector) {
		return vector.capacity() * sizeof(Element);
	}

	/// Bytes a string holds on the heap: none while it fits in the string itself.
	[[nodiscard]] inline size_t stringHeapBytes(const std::string& text) {
		static const size_t kInlineCapacity = std::string{}.capacity();
		return text.capacity() > kInlineCapacity ? text.capacity() + 1 : 0;
	}

	/// Bytes one element's node in an unordered map or set holds, not counting what its value holds on the heap.
	template <typename HashTable> [[nodiscard]] constexpr size_t hashNodeBytes() {
		return sizeof(typename HashTable::value_type) + 2 * sizeof(void*);
	}

	/// Bytes an unordered map or set holds for its nodes and buckets, not counting what its values hold on the heap.
	template <typename HashTable> [[nodiscard]] size_t hashTableBytes(const HashTable& table) {
		return table.size() * hashNodeBytes<HashTable>() + table.bucket_count() * 2 * sizeof(void*);
	}

	/// A chunk's own data by part (Chunk::memoryBytes), in bytes.
	struct ChunkMemory {
		size_t tiles = 0;			///< the 512 x 512 TileData array
		size_t renderTiles = 0;		///< the render tiles, the square and its render apron
		size_t groundMacro = 0;		///< the ground macro texture
		size_t distanceField = 0;	///< the terrain distance field's textures
		size_t terrainPolygons = 0; ///< rings, nav rings, thalwegs, edge index, shore points and bar tiles
		size_t hydrology = 0;		///< the sampled corners and the gathered river segments and ponds
		size_t other = 0;			///< the rest of the Chunk object

		[[nodiscard]] size_t total() const {
			return tiles + renderTiles + groundMacro + distanceField + terrainPolygons + hydrology + other;
		}
	};

} // namespace world
