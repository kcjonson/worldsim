#include "../AIDecisionSystem.h"
#include "../ActionSystem.h"
#include "../ChainClaims.h"
#include "../ColonyStock.h"
#include "../MarkSystem.h"

#include "../../InventoryMass.h"
#include "../../Ownership.h"
#include "../../PlaceKey.h"
#include "../../PointText.h"
#include "../../StorageChanges.h"
#include "../../StoreOrDrop.h"
#include "../../UniqueItems.h"
#include "../../World.h"
#include "../../WorldSource.h"
#include "../../components/Action.h"
#include "../../components/Inventory.h"
#include "../../components/LaidByPack.h"
#include "../../components/Location.h"
#include "../../components/Memory.h"
#include "../../components/Needs.h"
#include "../../components/ResourceStack.h"
#include "../../components/Task.h"
#include "../../components/Transform.h"
#include "../../components/UniqueItem.h"

#include "assets/AssetRegistry.h"

#include <cedar/utils/Log.h>

#include <algorithm>
#include <utility>

namespace ecs {

	namespace {

		/// The loose pile found at a position: the matched entity plus the live ResourceStack
		/// to mutate. `stack` is nullptr (and `entity` kInvalidEntity) when no pile is there.
		struct LoosePile {
			EntityID	   entity = kInvalidEntity;
			ResourceStack* stack = nullptr;
		};

		/// Find the loose ground pile of `defNameId` filed at `pos`'s world key (the key Memory
		/// remembers it under): the one `item` lies in, or for goods by name a shared one that isn't in `claimed`. Returns the
		/// entity id and its live ResourceStack, so a drained pile is removed by exact id.
		[[nodiscard]] LoosePile findLoosePile(
			World* world, const LoosePileIndex& piles, uint32_t defNameId, world::WorldPoint pos, EntityID item, const ItemsClaimed& claimed
		) {
			if (world == nullptr) {
				return {};
			}
			const EntityID entity = item != kInvalidEntity ? piles.holding(*world, defNameId, pos, item)
															 : piles.find(*world, defNameId, pos, kInvalidEntity, claimed);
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

		/// What a cut works on, as its work is kept.
		[[nodiscard]] PlaceKey cutThing(const TakeSource& source, const assets::AssetRegistry& registry) {
			return placeKey(source.sourcePosition, registry.getDefNameId(source.sourceDefName));
		}

	} // namespace

	bool ActionSystem::applyTake(EntityID taker, const Action& action, world::WorldPoint colonistPosition, Inventory& inventory, Memory& memory) {
		if (action.hasPackagedThing()) {
			return liftPackaged(taker, action, inventory);
		}
		if (!action.hasTakeSource()) {
			return refuseWithoutTarget(action, "take");
		}
		return takeFromSource(taker, action, colonistPosition, inventory, memory);
	}

	bool ActionSystem::drawToHand(EntityID taker, Inventory& inventory, EntityID item, world::WorldPoint colonistPosition) {
		if (!holdsItem(inventory, item)) {
			return false;
		}
		Goods		  goods = takeItem(inventory, item);
		const uint8_t hands = itemIsTwoHand(assets::AssetRegistry::Get(), goods.defName()) ? 2 : 1;
		if (!inventory.hasHandsFree(hands)) {
			stowHeldToolsForArmful(taker, inventory, colonistPosition);
		}
		goods = inventory.pickUp(std::move(goods), hands);
		const bool drawn = goods.empty();
		// His hands are full of what can't be stowed: back it goes, to the pack or the belt slot it left.
		ecs::storeOrDrop(*world, inventory.stowToBelt(inventory.addItem(std::move(goods))), colonistPosition, m_onDropResource);
		return drawn;
	}

	bool ActionSystem::stillGivesUp(EntityID source, EntityID item, EntityID taker) const {
		const auto* laidBy = world->getComponent<LaidByPack>(ownedThing(*world, source));
		const bool	somebodyElses = laidBy != nullptr ? laidBy->colonist != taker : world->hasComponent<Task>(source);
		return !somebodyElses || holderToTakeFrom(*world, taker, item) == source;
	}

	void ActionSystem::takenFrom(EntityID carrier, EntityID item) {
		const auto* at = world->getComponent<Location>(carrier);
		auto*		task = world->getComponent<Task>(carrier);
		auto*		action = world->getComponent<Action>(carrier);
		auto*		needs = world->getComponent<NeedsComponent>(carrier);
		auto*		memory = world->getComponent<Memory>(carrier);
		auto*		inventory = world->getComponent<Inventory>(carrier);
		if (at == nullptr || task == nullptr || action == nullptr || needs == nullptr || memory == nullptr || inventory == nullptr) {
			return;
		}
		const auto&		 registry = assets::AssetRegistry::Get();
		const ChainActor actor{
			.entity = carrier, .position = at->point, .task = *task, .action = *action, .needs = *needs, .memory = *memory, .inventory = *inventory
		};
		const bool haulEnded = ownedThingGone(*world, *task, *inventory, item, registry.getDefNameId(world->getComponent<UniqueItem>(item)->defName));
		const bool cutEnded = action->isActive() && action->hasTakeSource() &&
							  !holdsOwnToolToCut(*world, carrier, *inventory, *task, registry, registry.getDefinition(action->takeSource().sourceDefName));
		if (haulEnded || cutEnded) {
			endChain(actor, "its owner took what it was done with");
		} else {
			fileClaims(actor);
		}
	}

	std::optional<float> ActionSystem::cutProgress(const Action& action) const {
		if (!action.isActive() || !action.hasTakeSource() || action.takeSource().workPerSecond <= 0.0F) {
			return std::nullopt;
		}
		const auto& registry = assets::AssetRegistry::Get();
		const float done = m_cutWork.doneOn(cutThing(action.takeSource(), registry));
		return std::min(done / registry.getDefinition(action.takeSource().sourceDefName)->capabilities.harvestable->durability, 1.0F);
	}

	void ActionSystem::startCutWork(const TakeSource& source) {
		if (source.workPerSecond > 0.0F) {
			m_cutWork.start(cutThing(source, assets::AssetRegistry::Get()));
		}
	}

	void ActionSystem::addCutWork(float gameSeconds, const Action& action) {
		if (!action.hasTakeSource() || action.takeSource().workPerSecond <= 0.0F) {
			return;
		}
		const PlaceKey thing = cutThing(action.takeSource(), assets::AssetRegistry::Get());
		if (action.isComplete()) {
			m_cutWork.forget(thing);
		} else {
			m_cutWork.add(thing, gameSeconds * action.takeSource().workPerSecond);
		}
	}

	bool ActionSystem::takeFromSource(EntityID taker, const Action& action, world::WorldPoint colonistPosition, Inventory& inventory, Memory& memory) {
		const auto&				source = action.takeSource();
		const bool				clears = source.clears;
		const world::WorldPoint sourceAt = source.sourcePosition;

		auto& harvestRegistry = assets::AssetRegistry::Get();

		// One item by its id is that item or nothing: it may have been given to another, or gone, while he walked.
		if (source.uniqueItem != kInvalidEntity) {
			if (!world->isAlive(source.uniqueItem) || (!source.setsAside && !mayTake(*world, taker, source.uniqueItem))) {
				LOG_DEBUG(Engine, "[Action] Item %llu is gone or somebody else's: not taken", static_cast<unsigned long long>(source.uniqueItem));
				return false;
			}
			if (source.sourceStorageId == static_cast<uint64_t>(taker)) {
				return drawToHand(taker, inventory, source.uniqueItem, colonistPosition);
			}
			// Somebody he takes it from may have been told to keep it, or have moved off from where he came up to them.
			const auto holder = static_cast<EntityID>(source.sourceStorageId);
			if (holder != kInvalidEntity && world->isAlive(holder)) {
				const auto* at = world->hasComponent<Task>(holder) ? world->getComponent<Location>(holder) : nullptr;
				if (!stillGivesUp(holder, source.uniqueItem, taker) ||
					(at != nullptr && world::distanceMeters(at->point, source.sourcePosition) > kSameSpotMeters)) {
					LOG_DEBUG(Engine, "[Action] Item %llu can't be taken from entity %llu any more", static_cast<unsigned long long>(source.uniqueItem), static_cast<unsigned long long>(holder));
					return false;
				}
			}
		}

		// Cap this withdrawal by what the colonist can actually take this action: the carry weight
		// (tools are equipment and don't count), and the pack's stack/slot headroom or, for a two-hand
		// good, the armful's. Clamping by it means a pool is only debited by what truly lands in the
		// inventory, so a tree's wood is conserved. At the limit `wanted` is 0: a pickup or a
		// one-hand cut takes nothing and leaves the source for the next trip. A fell, a clear, and a marked thing's cut give
		// all they would whatever the room, and what won't fit drops. A cut whose goods are left takes none of them on, so all
		// it cuts drops.
		const uint32_t room =
			source.leavesGoods	 ? 0U
			: source.asEquipment ? (canTakeTool(*world, taker, inventory, harvestRegistry.getDefNameId(source.itemDefName)) ? 1U : 0U)
								 : ecs::pickupUnitsThatFit(inventory, harvestRegistry, source.itemDefName, ecs::carriedCargoMassKg(inventory, harvestRegistry));
		const uint32_t wanted = std::min(source.quantity, room);
		const auto	   seat = [&](Goods goods) {
			  if (!source.asEquipment) {
				  auto* task = world->getComponent<Task>(taker);
				  if (task != nullptr && task->chain.entryKind == ChainEntryKind::Work && setDownWhenAbandoned(harvestRegistry.getDefinition(goods.defName()))) {
					  const bool noneYet = goodsOf(*task, harvestRegistry.getDefNameId(goods.defName())) == 0;
					  std::erase_if(task->liftedTools, [&](EntityID tool) {
						  return !holdsItem(inventory, tool) || (noneYet && world->getComponent<UniqueItem>(tool)->defName == goods.defName());
					  });
					  task->liftedTools.insert(task->liftedTools.end(), goods.uniqueItems().begin(), goods.uniqueItems().end());
				  }
				  return inventory.addItem(std::move(goods));
			  }
			  const EntityID item = goods.uniqueItems().empty() ? kInvalidEntity : goods.uniqueItems().front();
			  if (!goods.empty() && !roomForTool(inventory, harvestRegistry, harvestRegistry.getDefNameId(goods.defName()))) {
				  partWithSpareTool(*world, taker, colonistPosition, m_onDropResource);
			  }
			  goods = ecs::seatOneHandItem(inventory, harvestRegistry, std::move(goods));
			  if (goods.empty()) {
				  const auto* task = world->getComponent<Task>(taker);
				  ownToolEquipped(*world, taker, item, task != nullptr ? std::span<const EntityID>(task->chain.givenUpOnTools) : std::span<const EntityID>{});
			  }
			  return goods;
		};

		const ItemsClaimed claimed = claimedItems();
		uint32_t		   added = 0;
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
				forgetGone(*world, memory, source.sourcePosition, harvestRegistry.getDefNameId(source.sourceDefName));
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

		// Yield the colonist couldn't carry off drops as one loose, haulable pile at `dropAt`.
		const auto dropUncarried = [&](Goods goods) {
			if (goods.empty()) {
				return;
			}
			if (!m_onDropResource) {
				LOG_WARNING(Engine, "[Action] No drop callback: %u x %s he can't carry are lost", goods.quantity(), goods.defName().c_str());
				spend(*world, std::move(goods));
				return;
			}
			goods.boundFor = source.boundFor;
			const world::WorldPoint at = source.dropAt.value_or(source.sourcePosition);
			LOG_INFO(Engine, "[Action] Dropped loose pile of %u x %s at %s", goods.quantity(), source.itemDefName.c_str(), pointText(at).c_str());
			m_onDropResource(std::move(goods), at, colonistPosition);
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
			auto*	   sourceInv = world != nullptr ? goodsAt(*world, sourceContainer) : nullptr;
			if (sourceInv == nullptr) {
				LOG_WARNING(
					Engine,
					"[Action] Withdraw failed: storage container %llu holds nothing to take from",
					static_cast<unsigned long long>(source.sourceStorageId)
				);
				return false;
			}
			Goods goods;
			if (source.uniqueItem == kInvalidEntity) {
				const uint32_t held = sharedQuantity(*world, *sourceInv, source.itemDefName, claimed);
				const uint32_t takeable =
					source.leavesMinimum
						? unitsAboveMinimum(*world, harvestRegistry, sourceContainer, harvestRegistry.getDefNameId(source.itemDefName), held, claimed)
						: held;
				goods = removeShared(*world, *sourceInv, source.itemDefName, std::min(wanted, takeable), claimed);
			} else if (wanted > 0 && (!source.leavesMinimum || isBeyondMinimum(*world, harvestRegistry, sourceContainer, source.uniqueItem))) {
				goods = takeItem(*sourceInv, source.uniqueItem);
			}
			const uint32_t removed = goods.quantity();
			if (removed == 0) {
				return false;
			}
			// A two-hand good (wood) can't ride in the pack: it must seat into the hands as a
			// weight-limited armful, mirroring the loose-pile and single-shot branches above/below.
			// Stow any held one-hand tool first so it doesn't block the lift. addItem would silently
			// violate the two-hand invariant, then the deposit leg's removeFromHands would find empty
			// hands and strand the good -- breaking the Wood storage-container-to-storage-container case.
			if (ecs::itemIsTwoHand(harvestRegistry, source.itemDefName)) {
				stowHeldToolsForArmful(taker, inventory, colonistPosition);
				goods = ecs::addArmful(inventory, harvestRegistry, std::move(goods));
			} else {
				goods = seat(std::move(goods));
			}
			added = removed - goods.quantity();
			// The take is capped at what he can hold, so nothing should be left over. If anything is, it goes back in
			// the source storage container, or near him if that has no room.
			ecs::storeOrDrop(*world, sourceInv->addItem(std::move(goods)), colonistPosition, m_onDropResource);
			storageChanged(*world);
			if (source.uniqueItem != kInvalidEntity) {
				const auto* laidBy = world->getComponent<LaidByPack>(ownedThing(*world, sourceContainer));
				const EntityID carrier = laidBy != nullptr ? laidBy->colonist : sourceContainer;
				if (carrier != taker) {
					takenFrom(carrier, source.uniqueItem);
				}
			}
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

		// A pickup takes the item itself (source and item are one def, a pile or a loose stone), and the player marks no such
		// thing. A mark asks for the thing to go, so a cut on one gives all it would whatever room he has, as does a cut whose
		// goods are left: refused for want of room, it would be cut again and again for nothing.
		const bool	   cut = source.sourceDefName != source.itemDefName;
		auto*		   marks = cut && world != nullptr ? world->tryGetSystem<MarkSystem>() : nullptr;
		const PlaceKey sourceKey = placeKey(sourceAt, harvestRegistry.getDefNameId(source.sourceDefName));
		const bool	   givesAll = source.leavesGoods || (marks != nullptr && marks->registry().marked(sourceKey));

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
								   ? findLoosePile(world, m_loosePiles, harvestRegistry.getDefNameId(source.itemDefName), source.sourcePosition, source.uniqueItem, claimed)
								   : LoosePile{};
		// What lies there is somebody else's, or the one item he came for has gone: nothing is taken, and only a bare spot is
		// forgotten.
		if (source.sourceDefName == source.itemDefName && pile.stack == nullptr) {
			const uint32_t item = harvestRegistry.getDefNameId(source.itemDefName);
			const bool	   somethingLies = m_loosePiles.any(*world, item, source.sourcePosition) != kInvalidEntity;
			if (source.uniqueItem != kInvalidEntity && !somethingLies) {
				forgetGone(*world, memory, source.sourcePosition, item);
			}
			if (source.uniqueItem != kInvalidEntity || somethingLies) {
				LOG_DEBUG(Engine, "[Action] No %s he may take at %s", source.itemDefName.c_str(), pointText(sourceAt).c_str());
				return false;
			}
		}
		if (pile.stack) {
			// A pickup from a ground pile takes only what was REQUESTED (source.quantity, the
			// remaining craft need), not the whole pile -- the pile is at a known reachable spot,
			// so leaving the surplus there costs nothing (pile of 7, need 2 -> take 2, leave 5).
			// Carry capacity still clamps. A harvest (the pool/single-shot branches below) instead
			// takes all it can carry, because a far harvest spot shouldn't strand cut resources.
			const uint32_t requested = std::min(source.quantity, pile.stack->quantity);
			const bool	   twoHandPile = ecs::itemIsTwoHand(harvestRegistry, source.itemDefName);
			if (twoHandPile) {
				// A two-hand armful needs both hands; stow any held one-hand tool (belt -> pack -> drop)
				// so an axe in hand doesn't block the lift.
				stowHeldToolsForArmful(taker, inventory, colonistPosition);
			}
			// Off the live component, so the pile tracks what is left, and back on it what he can't hold.
			Goods		   goods = liftFromPile(*pile.stack, source.itemDefName, twoHandPile ? requested : std::min(requested, room));
			goods.askedFor = goods.askedFor && !source.asEquipment;
			const uint32_t lifted = goods.quantity();
			goods = twoHandPile ? ecs::addArmful(inventory, harvestRegistry, std::move(goods)) : seat(std::move(goods));
			added = lifted - goods.quantity();
			layOnPile(*pile.stack, std::move(goods));
			took = added > 0;

			if (pile.stack->quantity == 0) {
				// Remove the exact entity we drained, not the first pile matching this position:
				// two same-material piles in one cell would otherwise alias.
				if (m_onRemoveEntityById) {
					m_onRemoveEntityById(pile.entity);
				}
				forgetGone(*world, memory, source.sourcePosition, harvestRegistry.getDefNameId(source.itemDefName));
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
			const uint32_t	  request = clears ? UINT32_MAX : givesAll ? source.quantity : wanted;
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
				Goods drawn = makeGoods(*world, source.itemDefName, draw.removed);
				drawn.askedFor = source.askedFor;
				drawn.join(inventory.addItem(drawn.split(packRoom)));
				added = draw.removed - drawn.quantity();
				dropUncarried(std::move(drawn));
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
			// source when something fits, except a marked thing's cut or a region's clear, which
			// takes it regardless and drops what doesn't fit, like a fell.
			const bool isTwoHand = ecs::itemIsTwoHand(harvestRegistry, source.itemDefName);

			if (isTwoHand) {
				// A fell completes regardless of how much lands in hands; bulk goods never regrow.
				const bool fells = source.destroySource || clears;
				if (takeSource(fells ? SourceTake::Remove : SourceTake::Keep) == SourceState::Ready) {
					// Felling yields a two-hand armful (wood) that needs both hands. If the colonist
					// crafted/holds a one-hand axe, it sits in a hand and would block the lift; stow it
					// (belt -> pack -> drop) first so the wood goes into the hands rather than dropping.
					Goods felled = makeGoods(*world, source.itemDefName, source.quantity);
					felled.askedFor = source.askedFor;
					if (!source.leavesGoods) {
						stowHeldToolsForArmful(taker, inventory, colonistPosition);
						felled = ecs::addArmful(inventory, harvestRegistry, std::move(felled));
					}
					added = source.quantity - felled.quantity();
					dropUncarried(std::move(felled));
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
				if ((take > 0 || clears || givesAll) && takeSource(leaves) == SourceState::Ready) {
					const uint32_t yield = cut || clears ? source.quantity : take;
					Goods		   goods = makeGoods(*world, source.itemDefName, yield);
					goods.askedFor = source.askedFor;
					goods.join(seat(goods.split(take)));
					added = yield - goods.quantity();
					dropUncarried(std::move(goods));
					took = true;
				}
			}

			// Below the full yield when carry- or slot-limited, or the source was gone or regrowing.
			LOG_INFO(Engine, "[Action] Collected %u of %u x %s", added, source.quantity, source.itemDefName.c_str());
		}
		// A cut that landed on a marked thing is the work its mark asked for, whatever goal it was cut for; a pooled
		// source's, once its pool is drawn dry or it is cleared.
		if (took && !poolLeft && marks != nullptr) {
			marks->harvested(sourceKey, removed);
		}
		return took;
	}

} // namespace ecs
