#include "TakeApart.h"

#include "ChunkHolding.h"
#include "EntityPosition.h"
#include "StorageChanges.h"
#include "StoreOrDrop.h"
#include "World.h"
#include "components/Action.h"
#include "components/Appearance.h"
#include "components/Inventory.h"
#include "components/Packaged.h"
#include "systems/ConstructionSystem.h"

#include <assets/AssetRegistry.h>
#include <assets/Entries.h>
#include <assets/RecipeRegistry.h>

#include <algorithm>
#include <utility>

namespace ecs {

	namespace {

		/// As much work to undo as an untrained builder does in the time the item takes to make.
		[[nodiscard]] float workToUndo(const assets::RecipeDef& recipe) {
			// With no work to undo the order would never be carried out.
			constexpr float kLeastSeconds = 1.0F;
			return std::max(assets::jobWorkSeconds(recipe.workAmount), kLeastSeconds) * constructionWorkRate(0.0F);
		}

		[[nodiscard]] StructureBlueprint builtFrom(const assets::RecipeDef& recipe) {
			StructureBlueprint blueprint;
			blueprint.phase = StructureBlueprint::BuildPhase::Complete;
			for (const assets::RecipeItem& input : recipe.itemsFor(0)) {
				blueprint.required.emplace_back(assets::AssetRegistry::Get().getDefName(input.item), input.count);
			}
			blueprint.delivered = blueprint.required;
			blueprint.workTotal = workToUndo(recipe);
			blueprint.workDone = blueprint.workTotal;
			return blueprint;
		}

	} // namespace

	bool canBeTakenApart(const World& world, EntityID item) {
		const auto* appearance = world.getComponent<Appearance>(item);
		const auto* definition = appearance != nullptr ? assets::AssetRegistry::Get().getDefinition(appearance->defName) : nullptr;
		const auto* crate = world.getComponent<Packaged>(item);
		return definition != nullptr && definition->parts != nullptr && (crate == nullptr || !crate->beingCarried) &&
			   assets::RecipeRegistry::Get().recipeMaking(appearance->defName) != nullptr;
	}

	bool isMadeOfNothing(const std::string& defName) {
		const assets::RecipeDef* recipe = assets::RecipeRegistry::Get().recipeMaking(defName);
		return recipe != nullptr && recipe->inputs.empty();
	}

	bool orderApart(World& world, EntityID item) {
		if (!canBeTakenApart(world, item) || isOrderedApart(world, item)) {
			return false;
		}
		StructureBlueprint order = builtFrom(*assets::RecipeRegistry::Get().recipeMaking(world.getComponent<Appearance>(item)->defName));
		order.demolishing = true;
		if (world.hasComponent<Packaged>(item)) {
			package(world, item, Packaged{});
		}
		world.getSystem<ConstructionSystem>().letGoOf(item);
		world.addComponent<StructureBlueprint>(item, std::move(order));
		return true;
	}

	bool cancelApart(World& world, EntityID item) {
		if (!isOrderedApart(world, item) || !world.getSystem<ConstructionSystem>().withdrawDemolition(item)) {
			return false;
		}
		world.removeComponent<StructureBlueprint>(item);
		return true;
	}

	Goods makeSalvage(World& world, const std::string& defName, std::uint32_t quantity) {
		Goods salvage = makeGoods(world, defName, quantity);
		salvage.askedFor = true;
		return salvage;
	}

	void putDownContents(World& world, EntityID item, const DropResourceCallback& drop) {
		const auto* held = world.getComponent<Inventory>(item);
		if (!drop || held == nullptr || held->items.empty()) {
			return;
		}
		const world::WorldPoint at = placeOf(world, item);
		for (auto* store = world.getComponent<Inventory>(item); !store->items.empty(); store = world.getComponent<Inventory>(item)) {
			Goods goods = store->takeFromSlot(0, store->items.front().quantity);
			goods.askedFor = true;
			storeOrDrop(world, std::move(goods), at, drop);
		}
		storageChanged(world);
	}

} // namespace ecs
