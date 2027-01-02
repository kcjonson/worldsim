#include "CropSystem.h"

#include "TimeSystem.h"
#include "WeatherSystem.h"

#include "../World.h"

#include <assets/AssetRegistry.h>
#include <core/BoxTree.h>
#include <fields/FieldStore.h>
#include <fields/RowAxes.h>
#include <fields/WorkedGround.h>

#include <algorithm>
#include <cassert>
#include <cmath>

namespace ecs {

	namespace {

		const assets::Cultivation& cropOf(const fields::Planting& planting) {
			const assets::AssetDefinition* plant = assets::AssetRegistry::Get().getDefinitionById(planting.sowing.crop);
			assert(plant != nullptr && plant->cultivation.has_value() && "only a cultivated plant is sown");
			return *plant->cultivation;
		}

	} // namespace

	void CropSystem::update(float /*deltaTime*/) {
		if (fieldStore == nullptr || worked == nullptr) {
			return;
		}
		const fields::GrowthPace growing = pace();
		const auto				 isGone = [&growing](const fields::Planting& planting) {
			  return fields::yieldLeft(cropOf(planting), planting.growth, growing) <= 0.0;
		};
		if (const auto gone = std::ranges::find_if(sown.all(), isGone); gone != sown.all().end()) {
			const fields::PlantingId id = gone->id;
			worked->endPlanting(id);
			sown.remove(id);
			return;
		}
		if (endNextUnderFloor()) {
			return;
		}
		const std::int64_t lastEnded = world->getSystem<TimeSystem>().gameDay() - 1;
		if (sown.all().empty()) {
			lastPassed = lastEnded;
			return;
		}
		std::size_t passed = 0;
		while (lastPassed < lastEnded && passed < kPlantingDaysPerUpdate && std::ranges::none_of(sown.all(), isGone)) {
			passDay(++lastPassed, growing);
			passed += sown.all().size();
		}
	}

	bool CropSystem::endNextUnderFloor() {
		const auto isOfField = [this](EntityID entity) {
			return std::ranges::any_of(fieldStore->all(), [entity](const fields::Field& field) { return field.entity == entity; });
		};
		// What somebody had sown when their field was removed is joined first, or it would be sown under the floor after.
		if (!underFloors.empty() &&
			std::ranges::any_of(worked->stretches(), [&](const fields::Stretch& stretch) { return !isOfField(stretch.strip.field); })) {
			return false;
		}
		for (; !underFloors.empty(); underFloors.pop_front()) {
			Floor& floor = underFloors.front();
			while (floor.patchesLookedAt < worked->patches().size()) {
				const fields::GroundPatch& patch = worked->patches()[floor.patchesLookedAt++];
				if (patch.use.state != fields::GroundState::Sown || patch.ground.empty() || !fields::canMeet(floor.rows.frame, patch.rows.frame)) {
					continue;
				}
				if (isOfField(sown.get(patch.use.planting)->sowing.field)) {
					continue;
				}
				// Copied: the move may begin a patch.
				const fields::RowAxes	rows = patch.rows;
				const fields::GroundUse use = patch.use;
				const auto				under = fields::movedToRows(floor.rows, rows, floor.ground);
				if (!under.has_value()) {
					continue;
				}
				const geometry::TreeBox box = fields::boxOf(under->outer);
				if (std::ranges::none_of(patch.ground, [&box](const geometry::RegionPolygon& each) { return box.meets(fields::boxOf(each.outer)); })) {
					continue;
				}
				worked->move(rows, {*under}, use, {.state = fields::GroundState::Worked});
				if (worked->squareMetersSown(use.planting) <= 0.0) {
					sown.remove(use.planting);
				}
				return true;
			}
		}
		return false;
	}

	fields::GrowthPace CropSystem::pace() const {
		const auto& time = world->getSystem<TimeSystem>();
		return {.rules = fieldStore->config().growth, .daysInYear = time.yearSeconds() / time.gameDaySeconds()};
	}

	void CropSystem::passDay(std::int64_t day, const fields::GrowthPace& growing) {
		const auto&				   weather = world->getSystem<WeatherSystem>();
		const worldgen::PlanetTime midday = world->getSystem<TimeSystem>().middayOf(day);
		for (const fields::Planting& planting : sown.all()) {
			if (planting.sowing.day >= day) {
				continue;
			}
			fields::Growth growth = planting.growth;
			fields::passDay(growth, cropOf(planting), weather.dailyMeanTemperature(planting.place, midday), growing);
			sown.setGrowth(planting.id, growth);
		}
	}

	fields::PlantingId CropSystem::sow(const fields::Field& field, const std::vector<geometry::RegionPolygon>& ground) {
		return sow(field.entity, field.crop, fields::axesOf(field), ground);
	}

	fields::PlantingId
	CropSystem::sow(EntityID field, std::uint32_t crop, const fields::RowAxes& rows, const std::vector<geometry::RegionPolygon>& ground) {
		assert(!ground.empty());
		const geometry::Vec2d	 within = geometry::interiorPoint(ground.front());
		const fields::Sowing	 sowing{.field = field, .crop = crop, .day = world->getSystem<TimeSystem>().gameDay()};
		const fields::PlantingId planting = sown.joinOrBegin(sowing, fields::placeOf(rows, {std::llround(within.x), std::llround(within.y)}));
		worked->move(rows, ground, {.state = fields::GroundState::Tilled}, {.state = fields::GroundState::Sown, .planting = planting});
		return planting;
	}

	double CropSystem::unitsPerSquareMeter(fields::PlantingId planting) const {
		const fields::Planting* grown = sown.get(planting);
		if (grown == nullptr || !fields::isRipe(cropOf(*grown), grown->growth.degreeDays)) {
			return 0.0;
		}
		const assets::Cultivation& crop = cropOf(*grown);
		return static_cast<double>(crop.product.perSquareMeter) * fields::yieldLeft(crop, grown->growth, pace());
	}

	bool CropSystem::isPastRipe(fields::PlantingId planting) const {
		const fields::Planting* grown = sown.get(planting);
		return grown != nullptr && fields::isPastRipe(cropOf(*grown), grown->growth, pace());
	}

	std::uint32_t CropSystem::reap(
		fields::PlantingId							planting,
		const fields::RowAxes&						rows,
		const std::vector<geometry::RegionPolygon>& ground,
		double										unitsPerSquareMeter
	) {
		constexpr double	   kMillionths = 1.0e6;
		constexpr std::int64_t kAUnit = 1'000'000;
		// 300 square metres at 1 give 300, whatever a millimetre of rounding at each cut and a rate in floats have taken off.
		constexpr std::int64_t kSlack = 1000;

		const double before = worked->squareMetersSown(planting);
		worked->move(rows, ground, {.state = fields::GroundState::Sown, .planting = planting}, {.state = fields::GroundState::Worked});
		const double	   after = worked->squareMetersSown(planting);
		const std::int64_t cut = sown.get(planting)->owed + std::llround((before - after) * unitsPerSquareMeter * kMillionths);
		const std::int64_t units = std::max<std::int64_t>((cut + kSlack) / kAUnit, 0);
		if (after > 0.0) {
			sown.setOwed(planting, cut - units * kAUnit);
		} else {
			sown.remove(planting);
		}
		return static_cast<std::uint32_t>(units);
	}

} // namespace ecs
