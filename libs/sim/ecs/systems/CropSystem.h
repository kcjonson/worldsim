#pragma once

// CropSystem - what has been sown, and how it grows by the day's warmth (docs/technical/crops.md, Growing and Never
// harvested). When a game day ends, each planting sown before it passes that day, by the day's mean at its own place. A
// skip in time is stepped through day by day, over as many updates as that takes. One with nothing left to harvest ends: its
// ground becomes Worked. That is a whole update's work, so they end one an update, by id, and no day passes until all have:
// however time was skipped, the same plantings end in the same order. What stands under a floor once its building starts ends
// too, with nothing given: one patch of ground an update, and the plants outside the floor stand on.
//
// Priority 50: after the clock, and before StripSystem (59), which joins no stretch in an update a planting ended in.

#include "../EntityID.h"
#include "../ISystem.h"

#include <fields/CropGrowth.h>
#include <fields/Plantings.h>
#include <fields/RowAxes.h>
#include <polygon/Region.h>
#include <world/coordinates/Frame.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

namespace fields {
	struct Field;
	class FieldStore;
	class WorkedGround;
} // namespace fields

namespace ecs {

	class CropSystem : public ISystem {
	  public:
		/// How many times a planting passes a day in one update, in whole days and at least one.
		static constexpr std::size_t kPlantingDaysPerUpdate = 500;

		void update(float deltaTime) override;

		[[nodiscard]] int		  priority() const override { return 50; }
		[[nodiscard]] const char* name() const override { return "Crop"; }

		/// The world needs its TimeSystem and WeatherSystem once these are set.
		void setFields(const fields::FieldStore* newFields, fields::WorkedGround* newWorked) {
			fieldStore = newFields;
			worked = newWorked;
		}

		[[nodiscard]] const fields::Plantings& plantings() const { return sown; }
		/// The game day every planting sown before it has passed: TimeSystem::gameDay() - 1, but for a skip not yet stepped through.
		[[nodiscard]] std::int64_t		 lastDayPassed() const { return lastPassed; }
		[[nodiscard]] fields::GrowthPace pace() const;

		/// Sows what is Tilled under `ground`, in `rows`, with `crop`: it joins the planting of it sown in that field today, or begins
		/// one. Some of it must be Tilled. For one update alone, as WorkedGround::move is.
		fields::PlantingId
		sow(EntityID field, std::uint32_t crop, const fields::RowAxes& rows, const std::vector<geometry::RegionPolygon>& ground);
		/// With the crop and the rows `field` has now.
		fields::PlantingId sow(const fields::Field& field, const std::vector<geometry::RegionPolygon>& ground);
		/// What a square metre of that planting gives now, in units of its crop's product: none before it is ripe, and none once it is
		/// gone.
		[[nodiscard]] double unitsPerSquareMeter(fields::PlantingId planting) const;
		/// Whether that planting, which still stands, is losing its yield.
		[[nodiscard]] bool isPastRipe(fields::PlantingId planting) const;
		/// Cuts what stands of `planting` under `ground`, in `rows`, at `unitsPerSquareMeter`. The whole units that gives with what was
		/// owed of the planting, which is owed the rest. Once none of it is left it goes. For one update alone, as
		/// WorkedGround::move is.
		[[nodiscard]] std::uint32_t reap(
			fields::PlantingId							planting,
			const fields::RowAxes&						rows,
			const std::vector<geometry::RegionPolygon>& ground,
			double										unitsPerSquareMeter
		);
		/// What stands under `floor`, in `frame`'s millimetres, ends over the next updates, but for the plantings of a field that is
		/// still there: no floor lies on one by more than rounding.
		void endUnder(const world::Frame& frame, const geometry::RegionPolygon& floor) {
			underFloors.push_back({.rows = {.frame = frame, .origin = {}, .rowMillidegrees = 0}, .ground = floor});
		}
		struct Floor {
			fields::RowAxes			rows;
			geometry::RegionPolygon ground;
			std::size_t				patchesLookedAt = 0; // of WorkedGround::patches()
		};
		/// Those under which something may still stand, in the order they came.
		[[nodiscard]] const std::deque<Floor>& floors() const { return underFloors; }
		/// For the dev tools.
		void setGrowth(fields::PlantingId planting, const fields::Growth& growth) { sown.setGrowth(planting, growth); }

	  private:
		void passDay(std::int64_t day, const fields::GrowthPace& growing);
		/// Ends what the next patch has under a floor. False when nothing stands under one any more.
		bool endNextUnderFloor();

		const fields::FieldStore* fieldStore = nullptr;
		fields::WorkedGround*	  worked = nullptr;
		fields::Plantings		  sown;
		std::int64_t			  lastPassed = 0;
		std::deque<Floor>		  underFloors;
	};

} // namespace ecs
