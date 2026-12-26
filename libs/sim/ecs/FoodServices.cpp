#include "FoodServices.h"

#include "InventoryMass.h"
#include "Ownership.h"
#include "StoreOrDrop.h"
#include "components/Inventory.h"
#include "components/Needs.h"
#include "components/Task.h"
#include "systems/ChainClaims.h"

#include "assets/AssetRegistry.h"

#include <cedar/utils/Log.h>

#include <cmath>
#include <cstddef>
#include <iterator>
#include <string>
#include <utility>

namespace ecs {

	uint32_t mealUnits(const assets::AssetRegistry& registry, uint32_t item, float shortfall) {
		const auto* def = registry.getDefinitionById(item);
		const float restore = def != nullptr && def->itemProperties.has_value() && def->itemProperties->edible.has_value()
								  ? def->itemProperties->edible->nutrition * 100.0F
								  : 0.0F;
		return restore > 0.0F && shortfall > restore ? static_cast<uint32_t>(std::ceil(shortfall / restore)) : 1U;
	}

	float mealShortfall(const NeedsComponent& needs, uint8_t slot, float upTo) {
		return slot != kNoNeedSlot ? std::max(upTo - needs.at(slot).value, 0.0F) : 0.0F;
	}

	void makeRoomToEat(
		World&						world,
		Inventory&					inventory,
		const Task&					task,
		const std::string&			food,
		uint32_t					meal,
		world::WorldPoint			position,
		const DropResourceCallback& drop
	) {
		auto&		   registry = assets::AssetRegistry::Get();
		const uint32_t claimedItem = task.suspended ? task.suspended->itemDefNameId : 0U;
		const bool	   twoHandFood = ecs::itemIsTwoHand(registry, food);
		const float	   foodMassKg = registry.getItemMassKg(food);
		const auto*	   foodDef = registry.getDefinition(food);
		const uint32_t foodStackCap =
			foodDef != nullptr && foodDef->itemProperties.has_value() ? foodDef->itemProperties->stackSize : UINT32_MAX;

		const auto isTool = [&](const std::string& defName) {
			const auto* def = registry.getDefinition(defName);
			return def != nullptr && def->category == assets::ItemCategory::Tool;
		};
		// Tools are equipment and never go, nor does what is somebody's; food is not in the way of food.
		const auto mayGo = [&](const ItemStack& stack) {
			const auto* def = registry.getDefinition(stack.defName);
			return mayTake(world, kInvalidEntity, stack.uniqueItem) && (def == nullptr || (!isTool(stack.defName) && !def->isEdible()));
		};
		// Goods a suspended record carries are under claims, and go only once nothing else is left. What is somebody's is never
		// among them.
		const auto underClaim = [&](const ItemStack& stack) {
			return claimedItem != 0 && registry.getDefNameId(stack.defName) == claimedItem && mayTake(world, kInvalidEntity, stack.uniqueItem);
		};
		const auto putAway = [&](Goods goods) {
			LOG_DEBUG(Engine, "[Action] Put away %u x %s to make room to eat", goods.quantity(), goods.defName().c_str());
			ecs::storeOrDrop(world, std::move(goods), position, drop);
		};
		// The last pack stack that may go, under no claim first.
		const auto packStackToGo = [&]() -> std::optional<size_t> {
			for (const bool claimed : {false, true}) {
				for (size_t index = inventory.items.size(); index-- > 0;) {
					const ItemStack& stack = inventory.items[index];
					if (mayGo(stack) && underClaim(stack) == claimed) {
						return index;
					}
				}
			}
			return std::nullopt;
		};

		// Tools and what is somebody's stay with him, moved to the belt or a hand.
		const auto movable = [&](const ItemStack& stack) {
			return stack.quantity == 1 && (isTool(stack.defName) || !mayTake(world, kInvalidEntity, stack.uniqueItem)) &&
				   !ecs::itemIsTwoHand(registry, stack.defName);
		};
		const auto lastMovable = [&](bool claimed) {
			return std::find_if(inventory.items.rbegin(), inventory.items.rend(), [&](const ItemStack& stack) {
				return movable(stack) && underClaim(stack) == claimed;
			});
		};

		for (;;) {
			const float carriedKg = ecs::carriedCargoMassKg(inventory, registry);
			if (ecs::pickupUnitsThatFit(inventory, registry, food, carriedKg) >= meal) {
				return;
			}

			// A slot: a pack stack for one-hand food, or the hands another armful holds for a two-hand one.
			uint32_t slotRoom = 0;
			if (twoHandFood) {
				const std::optional<ItemStack>& held = inventory.leftHand.has_value() ? inventory.leftHand : inventory.rightHand;
				if (held.has_value() && held->defName != food && ecs::itemIsTwoHand(registry, held->defName)) {
					if (!mayGo(*held)) {
						return;
					}
					putAway(inventory.putDown(std::string{held->defName}));
					continue;
				}
				const uint32_t heldFood = ecs::handHeldQuantity(inventory, food);
				slotRoom = heldFood < foodStackCap ? foodStackCap - heldFood : 0U;
			} else {
				slotRoom = inventory.addableCount(food);
				if (slotRoom < meal) {
					if (const auto index = packStackToGo()) {
						putAway(inventory.takeFromSlot(*index, inventory.items[*index].quantity));
						continue;
					}
					// Only tools and what is somebody's hold the pack's slots: one moved to the belt or a free hand
					// frees a slot and keeps the thing. A tool a suspended record carries goes only when no other will do,
					// and then to a free hand and never the belt: carried goods are counted in the hands and the
					// pack, so there it would be lost to its record and pass for his own. With no hand free it is
					// set down, since eating comes before the delivery.
					const bool handFree = inventory.freeHandCount() > 0;
					auto	   tool = lastMovable(false);
					if (tool == inventory.items.rend() || (!handFree && !inventory.beltHasFreeSlot())) {
						tool = lastMovable(true);
					}
					const bool goods = tool != inventory.items.rend() && underClaim(*tool) &&
									   sharedQuantity(world, inventory, tool->defName) <= cargoClaimed(task, claimedItem);
					if (tool != inventory.items.rend() && (inventory.beltHasFreeSlot() || handFree || goods)) {
						const bool toHand = handFree && (underClaim(*tool) || !inventory.beltHasFreeSlot());
						Goods	   moved = inventory.takeFromSlot(static_cast<size_t>(std::next(tool).base() - inventory.items.begin()), 1);
						if (goods && !toHand) {
							putAway(std::move(moved));
							continue;
						}
						// One of the two has room for it, so nothing is left over.
						moved = toHand ? inventory.pickUp(std::move(moved)) : inventory.stowToBelt(std::move(moved));
						continue;
					}
				}
			}

			// Weight: free what the meal (or what the slots let in) needs, and no more.
			const uint32_t target = std::min(meal, slotRoom);
			const uint32_t byWeight = ecs::massUnitsThatFit(inventory.carryCapacityKg - carriedKg, foodMassKg, UINT32_MAX);
			if (target == 0 || byWeight >= target) {
				return;
			}
			const float needKg = static_cast<float>(target) * foodMassKg - (inventory.carryCapacityKg - carriedKg);
			const auto	unitsFor = [&](const ItemStack& stack) {
				 const float mass = registry.getItemMassKg(stack.defName);
				 return std::min(stack.quantity, std::max(1U, static_cast<uint32_t>(std::ceil(needKg / mass))));
			};
			bool freed = false;
			for (const bool claimed : {false, true}) {
				for (size_t index = inventory.items.size(); !freed && index-- > 0;) {
					const ItemStack& stack = inventory.items[index];
					if (!mayGo(stack) || underClaim(stack) != claimed || registry.getItemMassKg(stack.defName) <= 0.0F) {
						continue;
					}
					putAway(inventory.takeFromSlot(index, unitsFor(stack)));
					freed = true;
				}
				for (std::optional<ItemStack>* hand : {&inventory.leftHand, &inventory.rightHand}) {
					if (freed || !hand->has_value() || !mayGo(**hand) || underClaim(**hand) != claimed ||
						registry.getItemMassKg((*hand)->defName) <= 0.0F) {
						continue;
					}
					const std::string name = (*hand)->defName;
					const uint32_t	  units = unitsFor(**hand);
					// A two-hand good comes off both hands, which mirror it.
					putAway(ecs::itemIsTwoHand(registry, name) ? ecs::removeFromHands(inventory, name, units) : liftFrom(*hand, units));
					freed = true;
				}
				if (freed) {
					break;
				}
			}
			if (!freed) {
				// What is left is his own: a heavy thing on the belt weighs nothing as cargo.
				const auto isHeavy = [&](const ItemStack& stack) {
					return movable(stack) && !isTool(stack.defName) && registry.getItemMassKg(stack.defName) > 0.0F;
				};
				if (!inventory.beltHasFreeSlot()) {
					return;
				}
				Goods heavy;
				if (const auto packed = std::find_if(inventory.items.rbegin(), inventory.items.rend(), isHeavy); packed != inventory.items.rend()) {
					heavy = inventory.takeFromSlot(static_cast<size_t>(std::next(packed).base() - inventory.items.begin()), 1);
				} else if (inventory.leftHand.has_value() && isHeavy(*inventory.leftHand)) {
					heavy = liftFrom(inventory.leftHand, 1);
				} else if (inventory.rightHand.has_value() && isHeavy(*inventory.rightHand)) {
					heavy = liftFrom(inventory.rightHand, 1);
				} else {
					return;
				}
				[[maybe_unused]] const Goods left = inventory.stowToBelt(std::move(heavy));
			}
		}
	}

} // namespace ecs
