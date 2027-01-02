#include "../ActionSystem.h"
#include "../CraftingGoalSystem.h"
#include "../TimeSystem.h"

#include "../../InventoryMass.h"
#include "../../Ownership.h"
#include "../../StoreOrDrop.h"
#include "../../World.h"
#include "../../components/Action.h"
#include "../../components/Inventory.h"
#include "../../components/WorkQueue.h"

#include "assets/AssetRegistry.h"
#include "assets/RecipeDef.h"
#include "assets/RecipeRegistry.h"

#include <cedar/utils/Log.h>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ecs {

	namespace {
		using CraftInputs = std::vector<std::pair<std::string, uint32_t>>;

		/// The first input the station's store holds fewer units of than the craft needs, counting what is shared and not in
		/// `claimed`; null when it holds them all.
		[[nodiscard]] const std::pair<std::string, uint32_t>*
		firstMissingInput(const World& world, const Inventory& store, const CraftInputs& inputs, const ItemsClaimed& claimed) {
			const auto missing = std::ranges::find_if(inputs, [&](const std::pair<std::string, uint32_t>& input) {
				return sharedQuantity(world, store, input.first, claimed) < input.second;
			});
			return missing != inputs.end() ? &*missing : nullptr;
		}
	} // namespace

	bool ActionSystem::applyCraft(const Action& action, Inventory& inventory) {
		if (!action.hasCraftAtStation()) {
			return refuseWithoutTarget(action, "craft");
		}
		const auto& craft = action.craftAtStation();

		auto& assetRegistry = assets::AssetRegistry::Get();
		auto* workQueue = world->getComponent<WorkQueue>(static_cast<EntityID>(craft.stationEntityId));

		// Consume inputs from the STATION's store, not the colonist's pack: the materials were
		// hauled into the station's Inventory during provisioning (mirroring construction, where
		// the build consumes from the on-site manifest).
		// A store that no longer holds every input makes nothing and spends nothing, and the job keeps its work. The
		// inputs were summed at the start.
		auto*			   stationInv = world->getComponent<Inventory>(static_cast<EntityID>(craft.stationEntityId));
		const ItemsClaimed claimed = claimedItems();
		if (stationInv == nullptr || firstMissingInput(*world, *stationInv, craft.inputs, claimed) != nullptr) {
			LOG_WARNING(
				Engine,
				"[Action] Craft of %s failed: station %llu no longer holds its inputs",
				craft.recipeDefName.c_str(),
				static_cast<unsigned long long>(craft.stationEntityId)
			);
			return false;
		}
		for (const auto& [itemName, count] : craft.inputs) {
			spend(*world, removeShared(*world, *stationInv, itemName, count, claimed));
		}

		// Route each output by category. FURNITURE (shelves, storage containers, stations) is never seated in
		// the colonist's hands: it comes out PACKAGED, a crate set down beside the station that
		// waits for the player to place it. A TOOL is nobody's until somebody's work fetches it, and
		// one on the crafter would be the crafter's: it goes into storage within reach, else beside the
		// station. Everything else (raw materials) goes through the canonical "give to colonist"
		// cascade: an empty hand, then a belt slot, then the backpack, then a loose ground drop --
		// weight-respecting at every step. Keying on category
		// (not handsRequired) is deliberate: Wood is also two-hand but must stay a carryable
		// resource, not become a packaged install.
		// The colonist crafts standing at the station.
		const world::WorldPoint dropPos = action.targetPosition;
		bool			crated = false;
		for (const auto& [itemName, count, material] : craft.outputs) {
			// Everything crafted is off an order in the station's queue, which the player put there.
			const auto make = [&] {
				Goods made = makeGoods(*world, itemName, count, material);
				made.askedFor = true;
				return made;
			};
			const auto* outputDef = assetRegistry.getDefinition(itemName);
			const bool	isFurniture =
				outputDef != nullptr && outputDef->category == assets::ItemCategory::Furniture;

			if (isFurniture) {
				// One crate per unit, set down by the app beside the station. Deferred (ENQUEUE) --
				// the callback never spawns synchronously inside this view loop.
				if (m_onSpawnPackagedAt) {
					for (uint32_t i = 0; i < count; ++i) {
						m_onSpawnPackagedAt(itemName, dropPos);
					}
					crated = true;
					LOG_INFO(Engine, "[Action] Crafted %u x %s (crated beside the station, awaiting placement)", count, itemName.c_str());
				} else {
					LOG_WARNING(Engine, "[Action] Crafted furniture %s but no spawn-packaged callback set (lost)", itemName.c_str());
				}
				continue;
			}

			if (outputDef != nullptr && outputDef->category == assets::ItemCategory::Tool) {
				const uint32_t stored = ecs::storeOrDrop(*world, make(), dropPos, m_onDropResource);
				LOG_INFO(Engine, "[Action] Crafted %u x %s (%u stored nearby, the rest beside the station)", count, itemName.c_str(), stored);
				continue;
			}

			const uint32_t carried = ecs::giveItemToColonist(
				inventory, assetRegistry, make(),
				[&](Goods goods) {
					// Overflow goes into storage within reach, else a loose ground pile at the
					// colonist's position -- which is on the mesh, so the pile is reachable/haulable.
					ecs::storeOrDrop(*world, std::move(goods), dropPos, m_onDropResource);
				}
			);
			const uint32_t dropped = count - carried;
			if (dropped > 0) {
				LOG_INFO(Engine, "[Action] Crafted %u x %s (%u carried, %u stored nearby or dropped - no room)", count, itemName.c_str(), carried, dropped);
			} else {
				LOG_INFO(Engine, "[Action] Crafted %u x %s (added to inventory)", carried, itemName.c_str());
			}
		}

		// Fire notification callback for crafted item
		if (m_onItemCrafted) {
			auto&		recipeRegistry = assets::RecipeRegistry::Get();
			const auto* recipe = recipeRegistry.getRecipe(craft.recipeDefName);
			if (recipe != nullptr) {
				m_onItemCrafted(recipe->label, crated);
			} else {
				LOG_WARNING(
					Engine,
					"[Action] Crafted item notification skipped: recipe '%s' not found in registry",
					craft.recipeDefName.c_str()
				);
			}
		}

		if (workQueue != nullptr) {
			auto* job = workQueue->getNextJob();
			if (job != nullptr && job->isFor(craft.recipeDefName, craft.material)) {
				job->completed++;
				job->unsettle();
				LOG_INFO(
					Engine, "[Action] Updated WorkQueue: %s %u/%u complete", job->recipeDefName.c_str(), job->completed, job->quantity
				);
				// Clean up completed jobs
				workQueue->cleanupCompleted();
			}
			if (auto* craftingGoals = world->tryGetSystem<CraftingGoalSystem>()) {
				craftingGoals->craftEnded(static_cast<EntityID>(craft.stationEntityId));
			}
		}
		return true;
	}

	std::optional<ActionSystem::CraftReady> ActionSystem::craftReady(const CraftingJob& job, uint64_t stationEntityId) {
		const auto* recipe = assets::RecipeRegistry::Get().getRecipe(job.recipeDefName);
		if (recipe == nullptr) {
			LOG_ERROR(Engine, "[Action] Unknown recipe: %s", job.recipeDefName.c_str());
			return std::nullopt;
		}

		// Verify the station's store holds all required inputs (hauled in during provisioning).
		// This mirrors construction gating on materialsComplete() before the build proceeds.
		const auto* stationInv = world->getComponent<Inventory>(static_cast<EntityID>(stationEntityId));
		if (stationInv == nullptr) {
			LOG_WARNING(Engine, "[Action] Cannot craft %s - station has no Inventory store", recipe->label.c_str());
			return std::nullopt;
		}
		const uint32_t material = job.material();
		if (!recipe->isSettledBy(material)) {
			LOG_WARNING(Engine, "[Action] Cannot craft %s - no material is settled on", recipe->label.c_str());
			return std::nullopt;
		}
		const auto& definitions = assets::AssetRegistry::Get();
		CraftReady	ready{.workAmount = recipe->workAmount};
		ready.craft.recipeDefName = job.recipeDefName;
		ready.craft.material = material;
		ready.craft.stationEntityId = stationEntityId;
		for (const assets::RecipeItem& input : recipe->itemsFor(material)) {
			ready.craft.inputs.emplace_back(definitions.getDefName(input.item), input.count);
		}
		if (const auto* missing = firstMissingInput(*world, *stationInv, ready.craft.inputs, claimedItems())) {
			LOG_WARNING(
				Engine, "[Action] Cannot craft %s - station missing %u x %s", recipe->label.c_str(), missing->second, missing->first.c_str()
			);
			return std::nullopt;
		}
		for (const auto& output : recipe->outputs) {
			ready.craft.outputs.push_back({
				.defName = output.defName,
				.count = output.count,
				.material = output.madeOf.has_value() ? definitions.getDefName(recipe->inputs[*output.madeOf].itemOf(material)) : std::string{},
			});
		}
		return ready;
	}

	void ActionSystem::addCraftWork(float gameSeconds, const CraftAtStation& craft) {
		auto*		 queue = world->getComponent<WorkQueue>(static_cast<EntityID>(craft.stationEntityId));
		CraftingJob* job = queue != nullptr ? queue->getNextJob() : nullptr;
		const auto*	 recipe = job != nullptr && job->isFor(craft.recipeDefName, craft.material)
								  ? assets::RecipeRegistry::Get().getRecipe(craft.recipeDefName)
								  : nullptr;
		if (recipe == nullptr) {
			return;
		}
		const float workPerGameSecond = assets::kJobWorkTicksPerGameMinute / static_cast<float>(kSimulationSecondsPerGameMinute);
		job->workDone				  = std::min(job->workDone + (gameSeconds * workPerGameSecond), recipe->workAmount);
	}

	bool ActionSystem::craftInputsHeld(const World& world, const Inventory* store, const assets::RecipeDef& recipe, uint32_t material, const ItemsClaimed& claimed) {
		// Asked per colonist and craft at each decision, so it sums each item's lines in place rather than building them.
		return store != nullptr && std::ranges::all_of(recipe.inputs, [&](const assets::RecipeInput& input) {
				   const uint32_t item = input.itemOf(material);
				   return item != 0 &&
						  sharedQuantity(world, *store, assets::AssetRegistry::Get().getDefName(item), claimed) >= recipe.countOf(item, material);
			   });
	}

} // namespace ecs
