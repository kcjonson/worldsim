#pragma once

// What has been sown and still stands (docs/technical/crops.md, Plantings). The ground of each is in WorkedGround, whose
// Sown patches name their planting, so this knows no shapes. A planting outlives its field.

#include "CropGrowth.h"

#include <ecs/EntityID.h>
#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <vector>

namespace fields {

	using PlantingId = std::uint64_t;
	inline constexpr PlantingId kInvalidPlanting = 0;

	/// What makes two stretches one planting: sown in one field, with one crop, on one game day.
	struct Sowing {
		ecs::EntityID field = ecs::kInvalidEntity; // may since have been removed
		std::uint32_t crop = 0;					   // the plant's definition
		std::int64_t  day = 0;

		bool operator==(const Sowing&) const = default;
	};

	struct Planting {
		PlantingId		  id = kInvalidPlanting;
		Sowing			  sowing;
		world::WorldPoint place; // where it reads the temperature
		Growth			  growth;
		std::int64_t	  owed = 0; // harvest cut but not yet a whole unit, in millionths
	};

	class Plantings {
	  public:
		[[nodiscard]] const std::vector<Planting>& all() const { return records; } // in id order
		[[nodiscard]] PlantingId				   nextId() const { return next; }
		/// Null for an id not in the store. Good until a planting comes or goes.
		[[nodiscard]] const Planting* get(PlantingId id) const;

		/// The planting of that sowing, begun at `place` when there is none yet: one that has begun keeps its own place. Ids
		/// are given out once.
		PlantingId joinOrBegin(const Sowing& sowing, const world::WorldPoint& place);

		// Each of these is for an id in the store.

		void setGrowth(PlantingId id, const Growth& growth);
		void setOwed(PlantingId id, std::int64_t millionths);
		/// Once none of its ground is left.
		void remove(PlantingId id);

	  private:
		Planting& find(PlantingId id);

		std::vector<Planting> records;
		PlantingId			  next = 1;
	};

} // namespace fields
