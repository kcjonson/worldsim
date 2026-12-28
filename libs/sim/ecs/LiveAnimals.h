#pragma once

// The wild animals simulated now, by their keys. The world's: it files each as its WildAnimal is added and takes it out as
// that goes, so nothing else writes it. From an entity to its key is the component.

#include "AnimalKey.h"
#include "EntityID.h"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <unordered_map>

namespace ecs {

	class LiveAnimals {
	  public:
		/// The entity of the animal `key` names; kInvalidEntity while it is not simulated.
		[[nodiscard]] EntityID find(const AnimalKey& key) const {
			const auto found = live.find(key);
			return found != live.end() ? found->second : kInvalidEntity;
		}

		/// Moves whenever an animal comes or goes.
		[[nodiscard]] std::uint64_t version() const { return changes; }

		/// A key for an animal put into `chunk` by hand: one no animal there has had, a dead one included.
		[[nodiscard]] AnimalKey nextLooseKey(world::ChunkCoordinate chunk) const {
			const auto found = looseGiven.find(chunk);
			return {chunk, kLooseAnimals, found != looseGiven.end() ? found->second : 0U};
		}

	  private:
		friend class World;

		void add(const AnimalKey& key, EntityID entity) {
			[[maybe_unused]] const bool added = live.try_emplace(key, entity).second;
			assert(added && "one animal is not simulated twice");
			if (key.group == kLooseAnimals) {
				std::uint32_t& given = looseGiven[key.chunk];
				given = std::max(given, key.number + 1);
			}
			++changes;
		}
		void remove(const AnimalKey& key, EntityID entity) {
			if (const auto found = live.find(key); found != live.end() && found->second == entity) {
				live.erase(found);
				++changes;
			}
		}

		std::unordered_map<AnimalKey, EntityID>					  live;
		std::unordered_map<world::ChunkCoordinate, std::uint32_t> looseGiven;
		std::uint64_t											  changes = 0;
	};

} // namespace ecs
