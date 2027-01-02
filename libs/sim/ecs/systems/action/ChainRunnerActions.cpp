// The one start path of every chain `do` step, and its builders: the action entry (an action group's member for the
// target), started with two things from the step: its `EffectContext`, the values its rows read, and its row target,
// what its one target-acting row acts on (`Action::rowTarget`), both from the step's target, item, and amount. See
// /docs/technical/queries-and-chains.md (Chains, An action entry).

#include "../ActionSystem.h"

#include "../../FoodServices.h"
#include "../../GoalTaskRegistry.h"
#include "../../InventoryMass.h"
#include "../../Ownership.h"
#include "../../WhereItGoes.h"
#include "../../WorkServices.h"
#include "../../WorkingStation.h"
#include "../../World.h"
#include "../../components/Action.h"
#include "../../components/Inventory.h"
#include "../../components/LowMood.h"
#include "../../components/Memory.h"
#include "../../components/Needs.h"
#include "../../components/Packaged.h"
#include "../../components/Skills.h"
#include "../../components/StructureBlueprint.h"
#include "../../components/Task.h"
#include "../../components/Transform.h"
#include "../../components/UniqueItem.h"
#include "../../components/WorkQueue.h"
#include "../AIDecisionSystem.h"
#include "../ChainClaims.h"
#include "../ColonyStock.h"
#include "../MarkSystem.h"

#include <assets/AssetRegistry.h>
#include <assets/figure/FigureDef.h>

#include <cedar/utils/Log.h>

#include <algorithm>
#include <cassert>
#include <limits>
#include <variant>

namespace ecs {

	namespace {
		[[nodiscard]] uint32_t inboundHeld(const Task& task, uint32_t item) {
			uint32_t inbound = 0;
			for (const Claim& claim : task.claims) {
				if (claim.kind() == ClaimKind::Inbound && claim.itemDefNameId() == item) {
					inbound += claim.quantity();
				}
			}
			return inbound;
		}
	} // namespace

	assets::EntryHandle<assets::ActionEntry> ActionSystem::memberFor(const assets::ActionEntry& group, const ChainTarget& target) const {
		const auto& registry = assets::AssetRegistry::Get();
		const auto* packaged = target.entity() != kInvalidEntity ? world->getComponent<Packaged>(target.entity()) : nullptr;
		const auto* def = registry.getDefinitionById(target.defNameId);
		const auto* garment = def != nullptr ? def->garment.get() : nullptr;
		const bool	pile = target.kind() == ChainTarget::Kind::Thing && def != nullptr && def->capabilities.carryable.has_value() &&
						  !def->capabilities.harvestable.has_value();
		for (const auto& member : group.members) {
			const std::optional<assets::ActionTarget>& on = chainWiring.library->actions[member.handle.index].on;
			if (!on.has_value()) {
				continue;
			}
			const bool matches = (on->kind == assets::ActionTarget::Kind::Packaged && packaged != nullptr) ||
								 (on->kind == assets::ActionTarget::Kind::LooseItem && pile) ||
								 (on->kind == assets::ActionTarget::Kind::Clothes && garment != nullptr && !garment->armour) ||
								 (on->kind == assets::ActionTarget::Kind::Armour && garment != nullptr && garment->armour) ||
								 (on->kind == assets::ActionTarget::Kind::Capability && packaged == nullptr &&
				 (target.kind() == ChainTarget::Kind::StorageContainer ? on->capability == assets::CapabilityType::Storage
																	   : registry.hasCapability(target.defNameId, on->capability)));
			if (matches) {
				return member.handle;
			}
		}
		return {};
	}

	uint32_t ActionSystem::carriedForChain(const ChainActor& actor, uint32_t item) const {
		const auto&	   registry = assets::AssetRegistry::Get();
		const uint64_t root = actor.task.chain.goal.rootGoalId;
		return root != 0 ? carriedToward(*world, actor.task, actor.inventory, registry, root, item)
						 : sharedQuantity(*world, actor.inventory, registry.getDefName(item));
	}

	ActionSystem::DoStart ActionSystem::startChainAction(const ChainActor& actor, const assets::DoStep& step, ChainLift& alreadyHeld) {
		auto&			   registry = assets::AssetRegistry::Get();
		const ChainTarget& target = doTarget(actor.task, step);
		// Given away since the walk ended, as while he lays his gear by. Given away under him, he lies on.
		if (!actor.task.chain.liesDown && usesSomebodyElses(actor, step, target)) {
			LOG_DEBUG(Engine, "[Chain] What it would use is somebody else's by now");
			return DoStart::Refused;
		}

		assets::EntryHandle<assets::ActionEntry> handle = step.action.handle;
		const assets::ActionEntry&				 named = chainWiring.library->actions[handle.index];
		if (named.group) {
			handle = memberFor(named, target);
			if (!handle.valid()) {
				// A remembered thing no member acts on is no longer what it was when the chain set out for it.
				if (const KnownWorldEntity* known = target.thing() != nullptr ? actor.memory.getWorldEntity(*target.thing()) : nullptr) {
					actor.memory.forgetWorldEntity(known->position, known->defNameId);
				}
				LOG_DEBUG(Engine, "[Chain] No member of action group %s acts on its target", named.id.c_str());
				return DoStart::Refused;
			}
		}
		// An action that works on a packaged thing starts on nothing else, so a chain naming it never takes a plain item.
		const std::optional<assets::ActionTarget>& worksOn = chainWiring.library->actions[handle.index].on;
		if (worksOn.has_value() && worksOn->kind == assets::ActionTarget::Kind::Packaged &&
			(target.entity() == kInvalidEntity || !world->hasComponent<Packaged>(target.entity()))) {
			LOG_DEBUG(Engine, "[Chain] %s works on a packaged thing, and its target is none", chainWiring.library->actions[handle.index].id.c_str());
			return DoStart::Refused;
		}
		const ActionValues& values = actionEntries.of(handle);
		Action				started = Action::fromEntry(values);
		started.targetPosition = target.resolved() ? target.position : actor.position;

		bool takes = false;
		bool puts = false;
		bool works = false;
		bool crafts = false;
		bool installs = false;
		bool kills = false;
		bool wears = false;
		bool undresses = false;
		bool worksStrip = false;
		bool bySleepQuality = false;
		bool onTarget = false;
		bool consumes = false;
		for (const EffectRow& row : values.effects) {
			takes = takes || std::holds_alternative<TakeRow>(row);
			puts = puts || std::holds_alternative<PutRow>(row);
			works = works || std::holds_alternative<WorkRow>(row);
			crafts = crafts || std::holds_alternative<CraftRow>(row);
			installs = installs || std::holds_alternative<InstallRow>(row);
			kills = kills || std::holds_alternative<KillRow>(row);
			wears = wears || std::holds_alternative<WearRow>(row);
			const auto* undress = std::get_if<UndressRow>(&row);
			undresses = undresses || (undress != nullptr && !undress->gear);
			worksStrip = worksStrip || std::holds_alternative<StripRow>(row);
			consumes = consumes || std::holds_alternative<ConsumeRow>(row);
			if (const auto* restore = std::get_if<RestoreRow>(&row)) {
				bySleepQuality = bySleepQuality || restore->bySleepQuality;
				onTarget = onTarget || restore->onTarget;
			}
		}

		// An action that consumes starts only while the creature holds a unit; the one it sets out to use, what the chain
		// took when it holds that, is what it eats first.
		if (consumes) {
			const std::string* food = heldEdibleUnit(actor.inventory, actor.task.chain.takenItem, world->getComponent<LowMoodEpisode>(actor.entity));
			if (food == nullptr) {
				LOG_DEBUG(Engine, "[Chain] %s consumes, and nothing it could consume is held", values.id.c_str());
				return DoStart::Refused;
			}
			started.context.consumedDefNameId = registry.getDefNameId(*food);
			started.context.nutrition = nutritionOf(*food);
		}
		if (bySleepQuality) {
			const bool					   thing = target.kind() == ChainTarget::Kind::Thing || target.kind() == ChainTarget::Kind::Entity;
			const assets::AssetDefinition* def = thing ? registry.getDefinitionById(target.defNameId) : nullptr;
			started.context.sleepQuality = !thing ? actionEntries.groundSleepQuality : def != nullptr ? def->capabilities.sleepQuality() : 0.0F;
		}
		if (onTarget) {
			if (target.entity() == kInvalidEntity || world->getComponent<NeedsComponent>(target.entity()) == nullptr) {
				LOG_WARNING(Engine, "[Chain] %s restores its target's need, and its target is no creature", values.id.c_str());
				return DoStart::Refused;
			}
			started.context.targetCreature = target.entity();
		}

		bool built = true;
		if (takes) {
			const DoStart take = buildTake(actor, step, target, started, alreadyHeld);
			if (take != DoStart::Started) {
				return take;
			}
		} else if (puts) {
			const DoStart put = buildPut(actor, step, target, started);
			if (put != DoStart::Started) {
				return put;
			}
		} else if (works) {
			const DoStart work = buildWork(actor, target, started);
			if (work != DoStart::Started) {
				return work;
			}
		} else if (crafts) {
			const DoStart craft = buildCraft(target, started);
			if (craft != DoStart::Started) {
				return craft;
			}
		} else if (installs) {
			built = buildInstall(actor, target, started);
		} else if (kills) {
			const DoStart kill = buildKill(actor, target, started);
			if (kill != DoStart::Started) {
				return kill;
			}
		} else if (wears || undresses) {
			const DoStart change = buildChangeOfClothes(actor, target, wears, started);
			if (change != DoStart::Started) {
				return change;
			}
		} else if (worksStrip) {
			const DoStart strip = buildStripWork(actor, target, started);
			if (strip != DoStart::Started) {
				return strip;
			}
		}
		if (values.holdsTarget && target.kind() == ChainTarget::Kind::Mover) {
			started.heldTarget = target.entity();
		}
		if (!built) {
			return DoStart::Refused;
		}
		if (values.duration == assets::ActionDuration::FromDurability && started.duration <= 0.0F) {
			LOG_WARNING(Engine, "[Chain] %s takes its time from a durability, and its target has none", values.id.c_str());
			return DoStart::Refused;
		}
		actor.action = std::move(started);
		return DoStart::Started;
	}

	uint32_t ActionSystem::episodeTakeUnits(const ChainActor& actor, const assets::DoStep& step, uint32_t item, uint32_t available) const {
		const auto& registry = assets::AssetRegistry::Get();
		uint32_t	units = 0;
		if (step.amount == assets::StepAmount::Pack) {
			units = pickupUnitsThatFit(actor.inventory, registry, item, carriedCargoMassKg(actor.inventory, registry));
		} else if (step.amount == assets::StepAmount::Full) {
			const ChainFrame&					  frame = actor.task.chain.frame();
			const std::optional<assets::StepFill> fill =
				assets::fillAfter(*chainWiring.library, chainWiring.library->chains[frame.chain.index], frame.step);
			const uint8_t slot = fill.has_value() ? chainNeedSlots.slotOf(actor.needs, fill->need) : kNoNeedSlot;
			if (slot == kNoNeedSlot) {
				return 0;
			}
			units = mealUnits(registry, item, std::max(fill->upTo - actor.needs.at(slot).value, 0.0F));
		}
		const ChainTarget& target = doTarget(actor.task, step);
		const uint32_t	   claimed = target.claimQuantity > 0 ? target.claimQuantity : units;
		return std::min({units, available, claimed});
	}

	ActionSystem::DoStart ActionSystem::buildTake(
		const ChainActor&	  actor,
		const assets::DoStep& step,
		const ChainTarget&	  target,
		Action&				  started,
		ChainLift&			  alreadyHeld
	) {
		auto&				 registry = assets::AssetRegistry::Get();
		Task&				 task = actor.task;
		const ChainProgress& progress = task.chain;
		const auto*			 packaged = target.entity() != kInvalidEntity ? world->getComponent<Packaged>(target.entity()) : nullptr;
		if (packaged != nullptr) {
			PackagedThing lift;
			lift.packagedEntityId = static_cast<uint64_t>(target.entity());
			lift.targetPosition = packaged->targetPosition.value_or(target.position);
			started.rowTarget =lift;
			return DoStart::Started;
		}

		// The goods already carried beyond what the chain was handed, what he held when the work was offered, and what it
		// has taken: the take is done as having lifted them, before anything about the source is asked. A chain whose goal
		// wants no item (a site clear) carries nothing toward it, so whatever it holds is never its take.
		// A garment to put on goes on from wherever on him it is.
		const bool changing = progress.entryKind == ChainEntryKind::Change;
		if (target.uniqueItem != kInvalidEntity) {
			const auto isInHand = [&target](const std::optional<ItemStack>& hand) { return hand.has_value() && hand->uniqueItem == target.uniqueItem; };
			if (isInHand(actor.inventory.leftHand) || isInHand(actor.inventory.rightHand) || (changing && holdsItem(actor.inventory, target.uniqueItem))) {
				alreadyHeld = {.item = target.item, .quantity = 1, .uniqueItem = target.uniqueItem};
				return DoStart::AlreadyHeld;
			}
		} else if (progress.goal.rootGoalId != 0 && progress.goal.item != 0 && target.item != 0) {
			const uint32_t taken = progress.takenItem == target.item ? progress.takenQuantity : 0U;
			const uint32_t carried = carriedForChain(actor, target.item);
			const uint32_t before = std::max(progress.goal.cargo, progress.goal.heldAtOffer) + taken;
			if (carried > before) {
				alreadyHeld = {.item = target.item, .quantity = carried - before};
				return DoStart::AlreadyHeld;
			}
		}

		if (changing) {
			makeRoomForGarment(actor, target.uniqueItem);
		}
		// A garment to put on is no cargo either: its weight is no reason to leave it.
		const bool asEquipment = changing || toolFetchOf(*chainWiring.library, progress) != nullptr;
		const auto amountOf = [&](uint32_t item) -> uint32_t {
			if (step.amount == assets::StepAmount::Carried) {
				return carriedForChain(actor, item);
			}
			if (target.claimKind == assets::ClaimKind::SourceQuantity && target.claimQuantity > 0) {
				return target.claimQuantity;
			}
			return std::max(progress.goal.quantity, 1U);
		};
		// A take to full or a packful is sized where he stands, as a meal's walk is at each decision: his hunger or his pack
		// may have moved since its claim was sized, which bounds it, and the claim lets go of what it no longer takes. One
		// that would lift nothing ends the task before the act begins.
		const bool sizedHere = step.amount == assets::StepAmount::Full || step.amount == assets::StepAmount::Pack;
		const auto sizeHere	 = [&](uint32_t item, uint32_t available) -> uint32_t {
			 const uint32_t units = episodeTakeUnits(actor, step, item, available);
			 if (units > 0 && !step.on && units < task.chain.stepTarget.claimQuantity) {
				 task.chain.stepTarget.claimQuantity = units;
				 for (Claim& claim : task.claims) {
					 if (claim.kind() == ClaimKind::SourceQuantity && claim.itemDefNameId() == item && claim.quantity() > units) {
						 claim.setQuantity(units);
					 }
				 }
				 fileClaims(actor);
			 }
			 return units;
		};

		if (target.kind() == ChainTarget::Kind::StorageContainer) {
			if (goodsAt(*world, target.entity()) == nullptr || world->hasComponent<Packaged>(target.entity())) {
				LOG_DEBUG(
					Engine, "[Chain] Storage container %llu is gone or being moved", static_cast<unsigned long long>(target.entity())
				);
				return DoStart::Refused;
			}
			// An `every` take's first item is the best the storage container holds for him, whatever the draw named.
			if (step.every.has_value() && progress.takenItem == 0 && !takeNextOfEvery(actor, step, 0)) {
				LOG_DEBUG(
					Engine,
					"[Chain] Storage container %llu holds nothing of its kind his pack has room for",
					static_cast<unsigned long long>(target.entity())
				);
				return DoStart::Ended;
			}
			const bool work = progress.entryKind == ChainEntryKind::Work;
			const bool keepsMinimum = leavesMinimum(*world, rootTakenFor(task));
			const auto sizedFor = [&](uint32_t item) -> uint32_t {
				if (target.uniqueItem != kInvalidEntity) {
					return !keepsMinimum || isBeyondMinimum(*world, registry, target.entity(), target.uniqueItem) ? 1U : 0U;
				}
				const uint32_t held = sharedQuantity(*world, *goodsAt(*world, target.entity()), registry.getDefName(item), claimedItems());
				if (sizedHere) {
					return sizeHere(item, held);
				}
				const uint32_t takeable = keepsMinimum ? unitsAboveMinimum(*world, registry, target.entity(), item, held, claimedItems()) : held;
				return work ? std::min(amountOf(item), takeable) : amountOf(item);
			};
			uint32_t quantity = sizedFor(target.item);
			// An `every` take whose next item went while he took the last goes on to the one after; with none left, what it
			// took is the whole take, and the step is done.
			while (step.every.has_value() && progress.takenItem != 0 && quantity == 0) {
				if (!takeNextOfEvery(actor, step, target.item)) {
					alreadyHeld = {.item = progress.takenItem, .quantity = 0};
					return DoStart::AlreadyHeld;
				}
				quantity = sizedFor(target.item);
			}
			const std::string& item = registry.getDefName(target.item);
			if (sizedHere && quantity == 0) {
				LOG_DEBUG(
					Engine,
					"[Chain] Its take would lift nothing from storage container %llu",
					static_cast<unsigned long long>(target.entity())
				);
				return DoStart::Ended;
			}
			// Work whose source has nothing left to give lifts nothing, and goes on only with what it already carries.
			if (work && quantity == 0) {
				alreadyHeld = {.item = target.item, .quantity = 0};
				return DoStart::AlreadyHeld;
			}
			if (step.amount == assets::StepAmount::Meal || step.amount == assets::StepAmount::Full) {
				makeRoomToEat(*world, actor.inventory, task, item, quantity, actor.position, m_onDropResource);
			}
			TakeSource withdraw;
			withdraw.itemDefName = item;
			withdraw.quantity = quantity;
			withdraw.sourcePosition = target.position;
			withdraw.sourceDefName = item;
			withdraw.destroySource = false;
			withdraw.sourceStorageId = static_cast<uint64_t>(target.entity());
			withdraw.uniqueItem = target.uniqueItem;
			const AIDecisionSystem* decisions = decisionSystem();
			withdraw.setsAside = decisions != nullptr && decisions->carriesOff(task);
			withdraw.leavesMinimum = keepsMinimum;
			withdraw.asEquipment = asEquipment;
			started.rowTarget =withdraw;
			return DoStart::Started;
		}

		const KnownWorldEntity* known = target.thing() != nullptr ? actor.memory.getWorldEntity(*target.thing()) : nullptr;
		if (known == nullptr) {
			LOG_DEBUG(Engine, "[Chain] Its take's target is no thing it remembers");
			return DoStart::Refused;
		}
		const auto* def = registry.getDefinitionById(known->defNameId);
		if (known->defNameId != target.defNameId || def == nullptr ||
			(!def->capabilities.harvestable.has_value() && !def->capabilities.carryable.has_value())) {
			actor.memory.forgetWorldEntity(known->position, known->defNameId);
			LOG_DEBUG(Engine, "[Chain] Its take's target is no longer what it was - forgot it");
			return DoStart::Refused;
		}
		TakeSource collection;
		collection.sourcePosition = known->position;
		collection.sourceDefName = def->defName;
		if (def->capabilities.harvestable.has_value()) {
			const auto& harvestable = *def->capabilities.harvestable;
			if (!ecs::holdsOwnToolToCut(*world, actor.entity, actor.inventory, task, registry, def)) {
				LOG_DEBUG(Engine, "[Chain] Cannot cut %s without a %s", def->defName.c_str(), harvestable.requiredToolType.c_str());
				return DoStart::Refused;
			}
			uint32_t yield = harvestable.amountMin;
			if (harvestable.amountMax > harvestable.amountMin) {
				assert(actor.draws != nullptr && "a chain's step draws only in a turn that was given a generator");
				yield += actor.draws->nextRange(harvestable.amountMax - harvestable.amountMin + 1U);
			}
			if (step.amount == assets::StepAmount::Meal || step.amount == assets::StepAmount::Full) {
				makeRoomToEat(
					*world,
					actor.inventory,
					task,
					harvestable.yieldDefName,
					std::max(target.claimQuantity, 1U),
					actor.position,
					m_onDropResource
				);
			}
			collection.itemDefName = harvestable.yieldDefName;
			collection.quantity = yield;
			collection.destroySource = harvestable.destructive;
			collection.regrowthTime = harvestable.regrowthTime;
			// What he can't carry drops where he stands to work the source, or where a thing a region marks stood, on the
			// region's ground (DropResourceCallback), whatever goal he cuts it for.
			const auto* markSystem = world->tryGetSystem<MarkSystem>();
			const Mark* mark = markSystem != nullptr ? markSystem->registry().find(*target.thing()) : nullptr;
			collection.dropAt = mark != nullptr && mark->owner() == MarkOwner::Region ? known->position : actor.position;
			const AIDecisionSystem* decisions = decisionSystem();
			collection.leavesGoods = decisions != nullptr && decisions->leavesItsGoods(task);
			collection.askedFor = progress.entryKind == ChainEntryKind::Order || (mark != nullptr && mark->byPlayer);
			collection.boundFor = progress.goal.refills ? progress.destination.entity() : kInvalidEntity;
			const GoalTask* goal = GoalTaskRegistry::Get().getGoal(progress.goal.goalId);
			if (goal != nullptr && goal->marked.has_value() && goal->marked->key == MarkTarget{*target.thing()} &&
				goal->marked->region.has_value()) {
				collection.clears = true;
			}
			if (started.values->duration == assets::ActionDuration::FromDurability) {
				// Never quite nothing: two cutters' work, or the rounding of one's, can come to the whole.
				constexpr float kLeastWorkLeft = 0.001F;
				started.duration = harvestable.durability > 0.0F
									   ? std::max(harvestable.durability - m_cutWork.doneOn(*target.thing()), kLeastWorkLeft)
									   : 0.0F;
			}
			if (!harvestable.requiredToolType.empty()) {
				const std::string& toolType = harvestable.requiredToolType;
				if (const EntityID tool = sharedToolToEquip(*world, actor.inventory, task, registry, toolType); tool != kInvalidEntity) {
					ownToolEquipped(
						*world,
						actor.entity,
						tool,
						progress.afterSharedTool ? progress.givenUpOnTools
												 : ObtainableTools(*world, registry).lostTools(toolType, actor.entity, actor.memory)
					);
				}
			}
		} else {
			// A pile of unknown count is bounded by him alone, and the collection lifts what it holds as it lands.
			const uint32_t quantity =
				sizedHere ? sizeHere(known->defNameId, takeableUnits(*world, m_loosePiles, registry, target, false, claimedItems()).value_or(std::numeric_limits<uint32_t>::max()))
						  : amountOf(known->defNameId);
			if (sizedHere && quantity == 0) {
				LOG_DEBUG(Engine, "[Chain] Its take would lift nothing from the pile");
				return DoStart::Ended;
			}
			if (step.amount == assets::StepAmount::Meal || step.amount == assets::StepAmount::Full) {
				makeRoomToEat(*world, actor.inventory, task, def->defName, quantity, actor.position, m_onDropResource);
			}
			collection.itemDefName = def->defName;
			collection.quantity = target.uniqueItem != kInvalidEntity ? 1U : quantity;
			collection.uniqueItem = target.uniqueItem;
			const AIDecisionSystem* decisions = decisionSystem();
			collection.setsAside = decisions != nullptr && decisions->carriesOff(task);
			collection.destroySource = true;
			collection.asEquipment = asEquipment;
		}
		started.rowTarget =collection;
		return DoStart::Started;
	}

	ActionSystem::DoStart ActionSystem::buildPut(const ChainActor& actor, const assets::DoStep& step, const ChainTarget& target, Action& started) {
		const ChainProgress& progress = actor.task.chain;
		if (const EntityID byId = progress.goal.uniqueItem; byId != kInvalidEntity) {
			if (!holdsItem(actor.inventory, byId) || !containerTakes(*world, target.entity(), byId)) {
				LOG_DEBUG(Engine, "[Chain] The one thing its put is for is gone, or its storage container no longer takes it");
				return DoStart::Refused;
			}
			started.rowTarget = PutReceiver{
				.itemDefName = world->getComponent<UniqueItem>(byId)->defName,
				.receiverEntityId = static_cast<uint64_t>(target.entity()),
				.uniqueItem = byId,
			};
			return DoStart::Started;
		}
		const uint32_t item = progress.takenItem != 0 ? progress.takenItem : progress.goal.item != 0 ? progress.goal.item : target.item;
		if (item == 0 || target.entity() == kInvalidEntity || world->hasComponent<Packaged>(target.entity())) {
			LOG_DEBUG(Engine, "[Chain] Its put has nothing to put, or nowhere to put it");
			return DoStart::Refused;
		}
		const uint32_t held = carriedForChain(actor, item);
		uint32_t	   quantity = held;
		if (step.amount == assets::StepAmount::Carried) {
			// The cargo the task's claims cover.
			quantity = progress.goal.rootGoalId != 0 ? std::min(held, inboundHeld(actor.task, item)) : held;
		} else if (progress.goal.quantity > 0) {
			// For the goal, the default: no more than the goal plans, of what is carried.
			quantity = std::min(held, progress.goal.quantity + progress.goal.cargo);
		}
		const AIDecisionSystem* decisions = decisionSystem();
		if (const auto most = decisions != nullptr ? decisions->mostToPutIn(actor.entity, actor.task, held) : std::nullopt) {
			quantity = std::min(held, *most);
			// Pulled goods go nowhere but where they are bound, and what he keeps goes elsewhere. Where it is short until others
			// come he may be back with it, if they don't (rankGatheringLegs).
			if (quantity < held && actor.task.pulledFrom != kInvalidEntity &&
				storageLevelOf(*world, assets::AssetRegistry::Get(), target.entity(), item).shortage() <= quantity) {
				actor.task.boundFor = kInvalidEntity;
			}
			if (quantity == 0) {
				return DoStart::GoesElsewhere;
			}
		}
		PutReceiver receiver;
		receiver.itemDefName = assets::AssetRegistry::Get().getDefName(item);
		receiver.quantity = quantity;
		receiver.receiverEntityId = static_cast<uint64_t>(target.entity());
		receiver.deliverToCraftStation = world->hasComponent<WorkQueue>(target.entity());
		started.rowTarget =receiver;
		return DoStart::Started;
	}

	ActionSystem::DoStart ActionSystem::buildWork(const ChainActor& actor, const ChainTarget& target, Action& started) {
		const bool	alive = target.entity() != kInvalidEntity && world->isAlive(target.entity());
		const auto* blueprint = alive ? world->getComponent<StructureBlueprint>(target.entity()) : nullptr;
		const auto& work = std::get<WorkRow>(started.values->effects[started.values->boundRow]);
		if (blueprint == nullptr || !workMayStart(work, *blueprint)) {
			LOG_DEBUG(Engine, "[Chain] Its work's target is no blueprint it may work");
			return DoStart::Ended;
		}
		if (builderSpotLeft(*world, constructionWorld, actor.task)) {
			LOG_DEBUG(Engine, "[Chain] The builder spot it works from has left where it stands");
			return DoStart::Ended;
		}
		WorkedBlueprint worked;
		worked.targetEntityId = static_cast<uint64_t>(target.entity());
		if (const auto* skills = world->getComponent<Skills>(actor.entity)) {
			worked.skillLevel = skills->getLevel(work.skill);
		}
		started.rowTarget =worked;
		return DoStart::Started;
	}

	ActionSystem::DoStart ActionSystem::buildCraft(const ChainTarget& target, Action& started) {
		const auto*				  queue = isWorkingStation(*world, target.entity()) ? world->getComponent<WorkQueue>(target.entity()) : nullptr;
		const CraftingJob*		  job = queue != nullptr ? queue->getNextJob() : nullptr;
		std::optional<CraftReady> ready =
			job != nullptr ? craftReady(*job, static_cast<uint64_t>(target.entity())) : std::nullopt;
		if (!ready) {
			// Its inputs left the station on the way, its job went, or the station was packed up: nothing to make, so he decides again at once.
			LOG_DEBUG(Engine, "[Chain] Its craft's station has no job it can make now");
			return DoStart::Ended;
		}
		// What is left of the unit: work done on it before, by him or another crafter, stays done.
		started.duration = assets::jobWorkSeconds(std::max(ready->workAmount - job->workDone, 0.0F));
		started.rowTarget =std::move(ready->craft);
		return DoStart::Started;
	}

	bool ActionSystem::buildInstall(const ChainActor& actor, const ChainTarget& target, Action& started) {
		// The packaged thing it carries, else the option's target when that is a packaged thing, else the step's own. One
		// it carries is put down even when it is no longer packaged, so its hands are let go of it (applyInstall).
		const auto packagedAt = [this](EntityID entity) {
			return entity != kInvalidEntity && world->hasComponent<Packaged>(entity);
		};
		const EntityID optionTarget = actor.task.chain.target.entity();
		EntityID	   placing = kInvalidEntity;
		if (actor.inventory.carryingPackagedEntity) {
			placing = static_cast<EntityID>(*actor.inventory.carryingPackagedEntity);
		} else if (packagedAt(optionTarget)) {
			placing = optionTarget;
		} else if (packagedAt(target.entity())) {
			placing = target.entity();
		}
		// At the placement the option took (its destination), position and turn together. A thing cancelled or given another
		// spot or turn since is not installed: a carried one is set down beside him (applyInstall).
		const ChainTarget& destination = actor.task.chain.destination;
		if (placing == kInvalidEntity || !destination.resolved()) {
			LOG_DEBUG(Engine, "[Chain] Its install has no packaged thing, or no placement to put it at");
			return false;
		}
		PackagedThing place;
		place.packagedEntityId = static_cast<uint64_t>(placing);
		place.targetPosition = destination.position;
		place.targetRotation = destination.turn;
		started.targetPosition = place.targetPosition;
		started.rowTarget =place;
		return true;
	}

} // namespace ecs
