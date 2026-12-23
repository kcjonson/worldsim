#include "../ActionSystem.h"
#include "../ColonyStock.h"
#include "../MarkSystem.h"
#include "../SpareTools.h"
#include "../../ColonyMembership.h"

#include "../../InventoryMass.h"
#include "../../PlaceKey.h"
#include "../../PointText.h"
#include "../../StorageChanges.h"
#include "../../World.h"
#include "../../components/Action.h"
#include "../../components/Inventory.h"
#include "../../components/Memory.h"
#include "../../components/ResourceStack.h"
#include "../../components/Transform.h"

#include "assets/AssetRegistry.h"

#include <cedar/utils/Log.h>

#include <algorithm>

namespace ecs {

	namespace {

		/// The loose pile found at a position: the matched entity plus the live ResourceStack
		/// to mutate. `stack` is nullptr (and `entity` kInvalidEntity) when no pile is there.
		struct LoosePile {
			EntityID	   entity = kInvalidEntity;
			ResourceStack* stack = nullptr;
		};

		/// Find the loose ground pile of `defNameId` filed at `pos`'s world key (the key Memory
		/// remembers it under). Returns the entity id and its live ResourceStack, so a drained pile
		/// is removed by exact id.
		[[nodiscard]] LoosePile findLoosePile(World* world, const LoosePileIndex& piles, uint32_t defNameId, world::WorldPoint pos) {
			if (world == nullptr) {
				return {};
			}
			const EntityID entity = piles.find(*world, defNameId, pos);
			if (entity == kInvalidEntity) {
				return {};
			}
			ResourceStack* stack = world->getComponent<ResourceStack>(entity);
			return stack != nullptr ? LoosePile{entity, stack} : LoosePile{};
		}

		/// Does `sourceDefName` harvest from a finite resource pool (trees) rather than being
		/// single-shot (ground pickup, regrowth bush)?
		[[nodiscard]] bool sourceHasResourcePool(const assets::AssetRegistry& registry, const std::string& sourceDefName) {
			const auto* sourceDef = registry.getDefinition(sourceDefName);
			if (sourceDef == nullptr || !sourceDef->capabilities.harvestable.has_value()) {
				return false;
			}
			const auto& harv = sourceDef->capabilities.harvestable.value();
			return harv.totalResourceMin > 0 && harv.totalResourceMax > 0;
		}

	} // namespace

	bool ActionSystem::applyTake(const Action& action, world::WorldPoint colonistPosition, Inventory& inventory, Memory& memory) {
		if (action.hasPackagedThing()) {
			return liftPackaged(action, inventory);
		}
		if (!action.hasTakeSource()) {
			return refuseWithoutTarget(action, "take");
		}
		return takeFromSource(action, colonistPosition, inventory, memory);
	}

	bool ActionSystem::takeFromSource(const Action& action, world::WorldPoint colonistPosition, Inventory& inventory, Memory& memory) {
		const auto&				source = action.takeSource();
		const bool				clears = source.clears;
		const world::WorldPoint sourceAt = source.sourcePosition;

		auto& harvestRegistry = assets::AssetRegistry::Get();

		// Cap this withdrawal by what the colonist can actually take this action: the carry weight
		// (tools are equipment and don't count), and the pack's stack/slot headroom or, for a two-hand
		// good, the armful's. Clamping by it means a pool is only debited by what truly lands in the
		// inventory, so a tree's wood is conserved. At the limit `wanted` is 0: take nothing and leave
		// the source for the next trip rather than dropping items on the floor. A cut whose goods are left takes none of
		// them on, so all it cuts drops.
		const uint32_t room =
			source.leavesGoods	 ? 0U
			: source.asEquipment ? (ecs::roomForTool(inventory, harvestRegistry, harvestRegistry.getDefNameId(source.itemDefName)) ? 1U : 0U)
								 : ecs::pickupUnitsThatFit(inventory, harvestRegistry, source.itemDefName, ecs::carriedCargoMassKg(inventory, harvestRegistry));
		const uint32_t wanted = std::min(source.quantity, room);
		const auto	   seat = [&](uint32_t quantity) {
			  return source.asEquipment ? ecs::seatOneHandItem(inventory, source.itemDefName, quantity) : inventory.addItem(source.itemDefName, quantity);
		};

		uint32_t added = 0;
		// Whether the collection happened: something came off the source, or a clear removed it.
		bool took = false;
		// A pooled source (a bush's sticks) gives over several cuts; its mark asks for the whole pool.
		bool poolLeft = false;
		// The source left the world: a fell, a clear, or a pool drawn dry. A regrowing plant stays.
		bool removed = false;

		// Take the source from the world and report what it was just before; a source that is gone,
		// whoever took it, is forgotten so the colonist doesn't walk back to it.
		const auto takeSource = [&](SourceTake take) {
			const SourceState state =
				m_onTakeSource
					? m_onTakeSource(source.sourceDefName, sourceAt, take, source.regrowthTime)
					: SourceState::Ready;
			removed = removed || (take == SourceTake::Remove && state != SourceState::Gone);
			if (take == SourceTake::Remove || state == SourceState::Gone) {
				memory.forgetWorldEntity(source.sourcePosition, harvestRegistry.getDefNameId(source.sourceDefName));
			}
			if (state != SourceState::Ready) {
				LOG_DEBUG(
					Engine,
					"[Action] Source %s at %s was %s at completion: no yield",
					source.sourceDefName.c_str(),
					pointText(sourceAt).c_str(),
					state == SourceState::Gone ? "gone" : "regrowing"
				);
			}
			return state;
		};

		// Yield the colonist couldn't carry off drops as one loose, haulable pile: beside the source, or
		// for a region's clear just outside its footprint.
		const auto dropUncarried = [&](uint32_t quantity) {
			if (quantity == 0 || !m_onDropResource) {
				return;
			}
			const world::WorldPoint at = source.dropAt.value_or(source.sourcePosition);
			m_onDropResource(source.itemDefName, at, quantity, colonistPosition);
			LOG_INFO(Engine, "[Action] Dropped loose pile of %u x %s at %s", quantity, source.itemDefName.c_str(), pointText(at).c_str());
		};

		// A take from a storage container (a withdraw): take the item OUT of the source storage container's
		// Inventory, not a ground entity. It is held to the storage container's live quantity, less the minimum its
		// rules set now for goods bound for another one, so a concurrent second colonist that beat us to it, or a
		// minimum raised meanwhile, just withdraws less and the AI re-evaluates next tick -- the same self-correcting
		// race handling the loose pickup relies on. Add exactly what we removed to the colonist (sized by
		// pickupUnitsThatFit via `wanted`). This intercepts before every ground path; a Withdraw never touches a pile,
		// pool, or single-shot source.
		if (source.sourceStorageId != 0) {
			const auto sourceContainer = static_cast<EntityID>(source.sourceStorageId);
			auto*	   sourceInv = world != nullptr ? world->getComponent<Inventory>(sourceContainer) : nullptr;
			if (sourceInv == nullptr) {
				LOG_WARNING(
					Engine,
					"[Action] Withdraw failed: source storage container %llu has no Inventory",
					static_cast<unsigned long long>(source.sourceStorageId)
				);
				return false;
			}
			if (isColonyMember(*world, sourceContainer)) {
				// Asked again as the take lands: he may have fallen asleep, set to work with it, or put it down meanwhile.
				if (wanted == 0 ||
					toolsToSpare(*world, harvestRegistry, sourceContainer, harvestRegistry.getDefNameId(source.itemDefName)) == 0 ||
					!takeToolFrom(*sourceInv, source.itemDefName)) {
					return false;
				}
				added = seat(1);
				LOG_INFO(
					Engine,
					"[Action] Took a %s from colonist %llu",
					source.itemDefName.c_str(),
					static_cast<unsigned long long>(source.sourceStorageId)
				);
				return added > 0;
			}
			const uint32_t held = sourceInv->getQuantity(source.itemDefName);
			const uint32_t takeable =
				source.leavesMinimum
					? unitsAboveMinimum(*world, harvestRegistry, sourceContainer, harvestRegistry.getDefNameId(source.itemDefName), held)
					: held;
			const uint32_t removed = sourceInv->removeItem(source.itemDefName, std::min(wanted, takeable));
			if (removed == 0) {
				return false;
			}
			// A two-hand good (wood) can't ride in the pack: it must seat into the hands as a
			// weight-limited armful, mirroring the loose-pile and single-shot branches above/below.
			// Stow any held one-hand tool first so it doesn't block the lift. addItem would silently
			// violate the two-hand invariant, then the deposit leg's removeFromHands would find empty
			// hands and strand the good -- breaking the Wood storage-container-to-storage-container case.
			if (ecs::itemIsTwoHand(harvestRegistry, source.itemDefName)) {
				stowHeldToolsForArmful(inventory, colonistPosition);
				added = ecs::addArmful(inventory, harvestRegistry, source.itemDefName, removed);
			} else {
				added = seat(removed);
			}
			if (added < removed) {
				// Colonist couldn't hold all we pulled (raced carry/slot state, or a two-hand stack/
				// weight cap): put the remainder back in the source storage container so nothing is lost.
				sourceInv->addItem(source.itemDefName, removed - added);
			}
			storageChanged(*world);
			LOG_INFO(
				Engine,
				"[Action] Withdrew %u x %s from storage container %llu (now carrying %u)",
				added,
				source.itemDefName.c_str(),
				static_cast<unsigned long long>(source.sourceStorageId),
				ecs::availableQuantity(inventory, source.itemDefName)
			);
			return added > 0;
		}

		// A loose ground pile: one world entity whose Appearance defName IS the material and
		// which carries a per-entity ResourceStack (the haulable remainder a fell left behind).
		// Hauling it must lift a weight-limited armful and decrement the LIVE stack, removing
		// the entity only when it empties -- never the full-destroy a Pickup's TakeSource
		// requests (destroySource=true), which would delete a still-loaded pile. This branch
		// intercepts before the pool/single-shot logic so a pile never reaches that destroy.
		// Only a ground pickup (sourceDefName == itemDefName, e.g. "Wood" from "Wood") may take the
		// loose-pile path. A tree-fell yields "Wood" from "Flora_Tree..."; its source differs, so it
		// must NOT be diverted here -- otherwise a pile sitting on the fell spot would hijack the chop.
		// A pickup whose pile has left the index goes on to the single-shot branch, where the world never
		// answers for a pile: the source reads Gone, its memory entry is forgotten, and nothing is taken.
		const LoosePile pile = (source.sourceDefName == source.itemDefName)
								   ? findLoosePile(world, m_loosePiles, harvestRegistry.getDefNameId(source.itemDefName), source.sourcePosition)
								   : LoosePile{};
		if (pile.stack) {
			// A pickup from a ground pile takes only what was REQUESTED (source.quantity, the
			// remaining craft need), not the whole pile -- the pile is at a known reachable spot,
			// so leaving the surplus there costs nothing (pile of 7, need 2 -> take 2, leave 5).
			// Carry capacity still clamps. A harvest (the pool/single-shot branches below) instead
			// takes all it can carry, because a far harvest spot shouldn't strand cut resources.
			const uint32_t requested = std::min(source.quantity, pile.stack->quantity);
			if (ecs::itemIsTwoHand(harvestRegistry, source.itemDefName)) {
				// A two-hand armful needs both hands; stow any held one-hand tool (belt -> pack -> drop)
				// so an axe in hand doesn't block the lift.
				stowHeldToolsForArmful(inventory, colonistPosition);
				added = ecs::addArmful(inventory, harvestRegistry, source.itemDefName, requested);
			} else {
				added = seat(std::min(requested, room));
			}

			pile.stack->quantity -= added; // mutate the live component so the pile tracks what is left
			took = added > 0;

			if (pile.stack->quantity == 0) {
				// Remove the exact entity we drained, not the first pile matching this position:
				// two same-material piles in one cell would otherwise alias.
				if (m_onRemoveEntityById) {
					m_onRemoveEntityById(pile.entity);
				}
				uint32_t pileDefNameId = harvestRegistry.getDefNameId(source.itemDefName);
				memory.forgetWorldEntity(source.sourcePosition, pileDefNameId);
				LOG_INFO(
					Engine,
					"[Action] Hauled last %u x %s from loose pile at %s - pile removed",
					added,
					source.itemDefName.c_str(),
					pointText(sourceAt).c_str()
				);
			} else {
				LOG_INFO(
					Engine,
					"[Action] Hauled %u x %s from loose pile at %s - %u left",
					added,
					source.itemDefName.c_str(),
					pointText(sourceAt).c_str(),
					pile.stack->quantity
				);
			}
		} else if (sourceHasResourcePool(harvestRegistry, source.sourceDefName) && m_onDecrementResource) {
			// Withdraw only what the colonist can carry; the pool clamps to its own contents and
			// reports depletion, so a bush's sticks are conserved across trips. A clear takes the
			// whole pool in one pass and removes the bush: the pack takes all that fits (not one cut's
			// yield) and the rest drops. The source must still stand before its pool pays, as for a
			// single-shot source. Removing the source erases its pool, so the removal follows the draw.
			const uint32_t	  request = clears ? UINT32_MAX : source.leavesGoods ? source.quantity : wanted;
			const uint32_t	  packRoom = clears ? room : wanted;
			const SourceState state = takeSource(SourceTake::Keep);
			if (state != SourceState::Ready) {
				if (state == SourceState::OnCooldown && clears) {
					takeSource(SourceTake::Remove); // a clear still removes a regrowing source, with no yield
					took = true;
				}
			} else if (request > 0) {
				const ResourceDraw draw =
					m_onDecrementResource(source.sourceDefName, sourceAt, request);
				added = inventory.addItem(source.itemDefName, std::min(draw.removed, packRoom));
				dropUncarried(draw.removed - added);
				took = draw.removed > 0 || clears;
				LOG_INFO(
					Engine,
					"[Action] Chopped %u x %s (now carrying %u)",
					added,
					source.itemDefName.c_str(),
					inventory.getQuantity(source.itemDefName)
				);
				if (draw.depleted || clears) {
					takeSource(SourceTake::Remove);
				} else {
					poolLeft = true;
				}
			} else {
				LOG_DEBUG(
					Engine,
					"[Action] Colonist at carry limit - leaving %s at %s for next trip",
					source.sourceDefName.c_str(),
					pointText(sourceAt).c_str()
				);
			}
		} else {
			// Single-shot source: take what fits, then remove it (destructive) or start its
			// regrowth cooldown. The source is taken from the world first and pays only if it was
			// still standing and not regrowing, so a later finisher on the same plant gets nothing.
			//
			// Two-hand bulk goods (a felled tree's wood) ride in the hands as a weight-limited
			// armful, never the backpack. Felling is one destructive action: whatever the
			// colonist can't carry off drops as a loose, haulable ground pile, and the tree
			// always falls -- even if the colonist's hands were already full (added == 0), the
			// whole yield still drops and the source is removed, so no wood is lost and no stump
			// lingers. Everything else (one-hand) stacks into the pack and only touches the
			// source when something fits, except a region's clear, which removes it regardless
			// and drops what doesn't fit, like a fell.
			const bool isTwoHand = ecs::itemIsTwoHand(harvestRegistry, source.itemDefName);

			if (isTwoHand) {
				// A fell completes regardless of how much lands in hands; bulk goods never regrow.
				const bool fells = source.destroySource || clears;
				if (takeSource(fells ? SourceTake::Remove : SourceTake::Keep) == SourceState::Ready) {
					// Felling yields a two-hand armful (wood) that needs both hands. If the colonist
					// crafted/holds a one-hand axe, it sits in a hand and would block the lift; stow it
					// (belt -> pack -> drop) first so the wood goes into the hands rather than dropping.
					if (!source.leavesGoods) {
						stowHeldToolsForArmful(inventory, colonistPosition);
						added = ecs::addArmful(inventory, harvestRegistry, source.itemDefName, source.quantity);
					}
					dropUncarried(source.quantity - added);
					took = true;
				}
			} else {
				// A loose-item fetch (source IS the material, e.g. picking up a SmallStone) yields
				// only that one entity's carryable count -- never more than is physically there, even
				// if the craft requested a larger remaining need (the shortfall is met by fetching
				// further items). A harvest cut (source differs from the yield, e.g. a bush yielding
				// Sticks) is NOT capped this way: its yield is whatever the harvestable gives.
				uint32_t take = wanted;
				if (source.sourceDefName == source.itemDefName) {
					const auto* srcDef = harvestRegistry.getDefinition(source.itemDefName);
					if (srcDef != nullptr && srcDef->capabilities.carryable.has_value()) {
						take = std::min(take, srcDef->capabilities.carryable->quantity);
					}
				}
				SourceTake leaves = SourceTake::Keep;
				if (clears || source.destroySource) {
					leaves = SourceTake::Remove;
				} else if (source.regrowthTime > 0.0F) {
					leaves = SourceTake::Regrow;
				}
				// A cut gives its whole yield: what the pack can't take drops beside the plant as a loose pile,
				// as a fell's overflow does, rather than being lost. A loose-item fetch takes only its own item.
				const bool cut = source.sourceDefName != source.itemDefName;
				if ((take > 0 || clears || source.leavesGoods) && takeSource(leaves) == SourceState::Ready) {
					added = seat(take);
					if (cut || clears) {
						dropUncarried(source.quantity - added);
					}
					took = true;
				}
			}

			// Below the full yield when carry- or slot-limited, or the source was gone or regrowing.
			LOG_INFO(Engine, "[Action] Collected %u of %u x %s", added, source.quantity, source.itemDefName.c_str());
		}
		// A cut that landed on a marked thing is the work its mark asked for, whatever goal it was cut for; a pooled
		// source's, once its pool is drawn dry or it is cleared. A pickup takes the item itself (source and item are one
		// def, a pile or a loose stone), and the player marks no such thing.
		if (took && !poolLeft && source.sourceDefName != source.itemDefName && world != nullptr) {
			if (auto* marks = world->tryGetSystem<MarkSystem>()) {
				marks->harvested(placeKey(sourceAt, harvestRegistry.getDefNameId(source.sourceDefName)), removed);
			}
		}
		return took;
	}

} // namespace ecs
