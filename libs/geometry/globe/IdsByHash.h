#pragma once

#include "../core/IncrementalHashMap.h"
#include "../core/PagedVector.h"

#include <cstddef>
#include <cstdint>

namespace geometry::globe {

	// Finds the ids of things kept elsewhere by a hash of each, without a copy of the thing. Nothing here grows by moving
	// all of it at once.
	class IdsByHash {
	  public:
		// The id under `hash` that `same` says is the one, or -1.
		template <typename Same>
		std::int32_t find(std::size_t hash, const Same& same) const {
			const std::int32_t* first = firstWith.find(keyOf(hash));
			std::int32_t		id = first == nullptr ? -1 : *first;
			while (id >= 0 && !same(id)) {
				id = nextWith[static_cast<std::size_t>(id)];
			}
			return id;
		}

		// For an id that isn't in it.
		void insert(std::size_t hash, std::int32_t id) {
			while (nextWith.size() <= static_cast<std::size_t>(id)) {
				nextWith.push_back(-1);
			}
			std::int32_t& next = nextWith[static_cast<std::size_t>(id)];
			if (std::int32_t* first = firstWith.find(keyOf(hash))) {
				next = *first;
				*first = id;
			} else {
				next = -1;
				firstWith.insert(keyOf(hash), id);
			}
		}

		// For an id put in under the same hash.
		void erase(std::size_t hash, std::int32_t id) {
			const std::int32_t next = nextWith[static_cast<std::size_t>(id)];
			std::int32_t*	   at = firstWith.find(keyOf(hash));
			if (*at == id && next < 0) {
				firstWith.erase(keyOf(hash));
				return;
			}
			while (*at != id) {
				at = &nextWith[static_cast<std::size_t>(*at)];
			}
			*at = next;
		}

	  private:
		static std::uint32_t keyOf(std::size_t hash) { return static_cast<std::uint32_t>(hash); }

		struct AsItIs {
			std::uint64_t operator()(std::uint32_t key) const { return key; }
		};

		IncrementalHashMap<std::uint32_t, std::int32_t, AsItIs> firstWith;
		PagedVector<std::int32_t>								nextWith; // by id: another with the same key, or -1
	};

} // namespace geometry::globe
