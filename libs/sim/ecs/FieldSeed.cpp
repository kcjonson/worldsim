#include "FieldSeed.h"

#include "ColonyMembership.h"
#include "Ownership.h"
#include "UniqueItems.h"
#include "World.h"
#include "components/Inventory.h"
#include "components/Location.h"
#include "components/Memory.h"
#include "components/Packaged.h"
#include "components/StorageConfiguration.h"
#include "components/WorkQueue.h"

#include <assets/AssetRegistry.h>
#include <fields/FieldStore.h>
#include <polygon/Polygon.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace ecs {

	std::uint32_t CropSeed::unitsFor(double squareMeters) const {
		// A rate written 0.1 is a hair over it, which must not ask for one unit more.
		constexpr double kSlackUnits = 1.0e-3;
		return static_cast<std::uint32_t>(std::max(std::ceil(squareMeters * unitsPerSquareMeter - kSlackUnits), 0.0));
	}

	std::optional<CropSeed> seedOf(std::uint32_t crop) {
		const auto&					   registry = assets::AssetRegistry::Get();
		const assets::AssetDefinition* plant = crop != 0 ? registry.getDefinitionById(crop) : nullptr;
		if (plant == nullptr || !plant->cultivation.has_value()) {
			return std::nullopt;
		}
		const assets::Cultivation::Good& seed = plant->cultivation->seed;
		return CropSeed{.item = registry.getDefNameId(seed.itemDefName), .unitsPerSquareMeter = static_cast<double>(seed.perSquareMeter)};
	}

	std::uint32_t seedWanted(const fields::Field& field) {
		const std::optional<CropSeed> seed = seedOf(field.crop);
		return seed.has_value() ? seed->unitsFor(std::abs(geometry::signedAreaSquareMeters(field.ring))) : 0U;
	}

	bool isSharedStorage(const World& world, EntityID container) {
		return world.hasComponent<StorageConfiguration>(container) && world.hasComponent<Location>(container) &&
			   !world.hasComponent<Packaged>(container) && !world.hasComponent<WorkQueue>(container) &&
			   ownerOf(world, container) == kInvalidEntity;
	}

	std::uint32_t unitsInStorage(const World& world, std::uint32_t item) {
		const std::string& name = assets::AssetRegistry::Get().getDefName(item);
		std::uint32_t	   units = 0;
		world.visitEach<StorageConfiguration>([&](EntityID container, const StorageConfiguration&) {
			const auto* store = isSharedStorage(world, container) ? world.getComponent<Inventory>(container) : nullptr;
			units += store != nullptr ? sharedQuantity(world, *store, name) : 0U;
			return true;
		});
		return units;
	}

	bool isSourceKnown(const World& world, std::uint32_t item) {
		const std::vector<std::uint32_t>& plants = assets::AssetRegistry::Get().harvestablesYielding(item);
		bool							  isKnown = false;
		world.visitEach<ColonyMember>([&](EntityID colonist, const ColonyMember&) {
			const auto* memory = world.getComponent<Memory>(colonist);
			const auto	remembers = [memory](std::uint32_t definition) {
				 return !memory->worldEntitiesOfDef(definition).empty();
			};
			isKnown = memory != nullptr && (remembers(item) || std::ranges::any_of(plants, remembers));
			return !isKnown;
		});
		return isKnown;
	}

} // namespace ecs
