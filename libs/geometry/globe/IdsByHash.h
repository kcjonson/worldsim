#pragma once

#include "../core/PagedVector.h"
#include "PagedKeyMap.h"
#include "Place.h"

#include <cstddef>
#include <cstdint>
#include <functional>

namespace geometry::globe {

	// For keyNear: the metre or so a place is in. Places and links crowd at corners, and a run of slots holds only so many.
	inline std::uint64_t neighbourhoodOf(const Place& place) {
		constexpr int kShift = 10;
		const auto	  part = [](std::int64_t number) {
			   return static_cast<std::uint64_t>(number >> kShift);
		};
		return mixOf(part(place.x), part(place.y), part(place.z));
	}
	inline std::uint64_t keyOf(const Place& place) {
		return keyNear(neighbourhoodOf(place), std::hash<Place>{}(place));
	}

	// Finds the ids of things kept elsewhere by a key of each, without a copy of the thing. Nothing here grows by moving
	// all of it at once.
	class IdsByHash {
	  public:
		// The id under `key` that `same` says is the one, or -1.
		template <typename Same>
		std::int32_t find(std::uint64_t key, const Same& same) const {
			std::int32_t id = firstWith.find(key);
			while (id >= 0 && !same(id)) {
				id = nextWith[static_cast<std::size_t>(id)];
			}
			return id;
		}

		std::size_t size() const { return count; }

		// For an id that isn't in it.
		void insert(std::uint64_t key, std::int32_t id) {
			const std::int32_t first = firstWith.find(key);
			nextWith.growTo(static_cast<std::size_t>(id) + 1);
			setNext(id, first);
			if (first < 0) {
				firstWith.insert(key, id);
			} else {
				firstWith.change(key, id);
			}
			++count;
		}

		// For an id put in under the same key.
		void erase(std::uint64_t key, std::int32_t id) {
			const std::int32_t next = nextWith[static_cast<std::size_t>(id)];
			std::int32_t	   at = firstWith.find(key);
			--count;
			if (at == id) {
				if (next < 0) {
					firstWith.erase(key);
				} else {
					firstWith.change(key, next);
				}
				return;
			}
			while (nextWith[static_cast<std::size_t>(at)] != id) {
				at = nextWith[static_cast<std::size_t>(at)];
			}
			setNext(at, next);
		}

	  private:
		void setNext(std::int32_t id, std::int32_t next) {
			if (nextWith[static_cast<std::size_t>(id)] != next) {
				nextWith.write(static_cast<std::size_t>(id)) = next;
			}
		}

		PagedKeyMap				  firstWith;
		PagedVector<std::int32_t> nextWith; // by id: another with the same key, or -1
		std::size_t				  count = 0;
	};

} // namespace geometry::globe
