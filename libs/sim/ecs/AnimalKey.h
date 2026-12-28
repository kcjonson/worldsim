#pragma once

// Which wild animal one is, however often it is taken out of the simulation and put back: what marks, memories, and claims
// name it by. Its entity lasts only while it is simulated. See /docs/technical/wild-animals.md.

#include "EntityID.h"

#include <world/chunk/ChunkCoordinate.h>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <variant>

namespace ecs {

	/// The chunk whose land gave it, its group there, and which of the group it is. None is made empty.
	struct AnimalKey {
		world::ChunkCoordinate chunk;
		std::uint32_t		   group;
		std::uint32_t		   number;

		constexpr AnimalKey(world::ChunkCoordinate newChunk, std::uint32_t newGroup, std::uint32_t newNumber)
			: chunk(newChunk),
			  group(newGroup),
			  number(newNumber) {}

		bool				 operator==(const AnimalKey&) const = default;
		std::strong_ordering operator<=>(const AnimalKey&) const = default;
	};

	/// No animal's key: it sorts before every one.
	inline constexpr AnimalKey kBeforeAnimals{{.band = INT32_MIN, .number = INT32_MIN}, 0, 0};

	/// The group of the animals in a chunk that no herd of the land has: those put there by hand (LiveAnimals::nextLooseKey).
	inline constexpr std::uint32_t kLooseAnimals = UINT32_MAX;

	/// Who a mover is, for a memory and a claim: a wild animal by its key, anyone else by the entity (MoverNames.h).
	using MoverName = std::variant<EntityID, AnimalKey>;

} // namespace ecs

template <>
struct std::hash<ecs::AnimalKey> {
	[[nodiscard]] std::size_t operator()(const ecs::AnimalKey& key) const noexcept {
		std::uint64_t hash = key.chunk.key() + 0x9e3779b97f4a7c15ULL;
		hash = (hash ^ (hash >> 30)) * 0xbf58476d1ce4e5b9ULL;
		hash ^= std::uint64_t{key.group} << 32U | key.number;
		hash = (hash ^ (hash >> 27)) * 0x94d049bb133111ebULL;
		return static_cast<std::size_t>(hash ^ (hash >> 31));
	}
};
