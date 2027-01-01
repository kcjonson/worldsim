// The decision's choosing of clothes: the reasons a colonist looks at what to wear, what a real stretch of work is, the
// garments they could have, and the change a choice comes to. What they'd wear out of those is outfits::chooseClothes, and
// going through with it is ecs::changeClothes. See /docs/technical/outfits.md (When they choose).

#include "AIDecisionSystem.h"

#include "../ClothesChange.h"
#include "../ColonyClothing.h"
#include "../ColonyMembership.h"
#include "../EntityPosition.h"
#include "../GoalWorkRow.h"
#include "../Ownership.h"
#include "../StorageLevels.h"
#include "../UniqueItems.h"
#include "../Wearing.h"
#include "../World.h"
#include "../components/Action.h"
#include "../components/ChosenClothes.h"
#include "../components/ClothesChange.h"
#include "../components/Colonist.h"
#include "../components/Inventory.h"
#include "../components/LaidByPack.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/Owner.h"
#include "../components/PlayerOrder.h"
#include "../components/StructureBlueprint.h"
#include "../components/Task.h"
#include "../components/UniqueItem.h"
#include "../components/WorkQueue.h"
#include "ActionSystem.h"
#include "ChainClaims.h"

#include <outfits/ChooseClothes.h>
#include <outfits/ClothingConditions.h>
#include <outfits/ColonyOutfits.h>
#include <outfits/OutfitWeights.h>

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <assets/figure/FigureGarments.h>

#include <cedar/utils/Log.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace ecs {

	namespace {
		using RowHandle = assets::EntryHandle<assets::WorkRow>;
		using Reason = ChosenClothes::Reason;

		constexpr float	 kSecondsAnHour = 3600.0F;
		/// Past any limit on the walk, for a garment that is there and can't be had.
		constexpr float	 kOutOfReach = 1.0e6F;

		constexpr std::array<const char*, 9> kReasonNames = {
			"none",			 "a first look", "their setup changed", "a condition started or stopped", "a stretch of work",
			"bound for bed", "up",			 "a garment is gone",	"a garment turned up"
		};

		[[nodiscard]] bool isUnder(const assets::EntryLibrary& library, RowHandle row, RowHandle above) {
			while (row.valid() && row != above) {
				row = library.workRows[row.index].parent;
			}
			return row.valid();
		}

		/// Whether the player has said anything about what `colonist` wears.
		[[nodiscard]] bool hasSetup(const outfits::ColonyOutfits& colony, EntityID colonist) {
			const outfits::ColonistClothing& theirs = colony.clothingOf(colonist);
			return !colony.conditions().empty() || !theirs.conditions.empty() || !theirs.told.empty() || theirs.assigned.has_value() ||
				   std::ranges::any_of(theirs.slots, [](const auto& ticks) { return ticks.has_value(); });
		}

		/// The garment def of a unique item worn in some clothing slot; null for a pack, and for anything else.
		[[nodiscard]] const assets::GarmentDef* clothingOf(const World& world, EntityID item) {
			const auto* thing = world.getComponent<UniqueItem>(item);
			const auto* definition = thing != nullptr ? assets::AssetRegistry::Get().getDefinition(thing->defName) : nullptr;
			const auto* garment = definition != nullptr ? definition->garment.get() : nullptr;
			return garment != nullptr && !garment->wornIn.empty() ? garment : nullptr;
		}

		[[nodiscard]] bool hasOn(const Inventory& inventory, EntityID item) {
			return std::ranges::find(inventory.worn, item, &ItemStack::uniqueItem) != inventory.worn.end();
		}

		[[nodiscard]] outfits::Candidate candidateFor(const World& world, EntityID item) {
			const auto&					  thing = *world.getComponent<UniqueItem>(item);
			const assets::AssetRegistry&  registry = assets::AssetRegistry::Get();
			const assets::AssetDefinition* material = thing.material.empty() ? nullptr : registry.getDefinition(thing.material);
			return {
				.item = item,
				.defName = thing.defName,
				.garment = registry.getDefinition(thing.defName)->garment.get(),
				.material = material != nullptr && material->itemProperties.has_value() ? &*material->itemProperties : nullptr,
				.owner = ownerOf(world, item),
				.putOnFor = thing.putOnFor,
			};
		}

		/// Whether `outfits` ask for `garment` in every slot it goes in.
		[[nodiscard]] bool suits(const outfits::ColonyOutfits& colony, std::span<const outfits::OutfitId> named, const outfits::Candidate& garment) {
			return std::ranges::all_of(garment.garment->wornIn, [&](assets::ClothingSlot slot) {
				return std::ranges::any_of(named, [&](outfits::OutfitId id) {
					const outfits::Outfit* outfit = colony.outfit(id);
					return outfit != nullptr && outfit->slots[static_cast<std::size_t>(slot)].includes(garment.garment->type, garment.defName);
				});
			});
		}

		/// Whether `old` is `colonist`'s to let go of: theirs, and neither given nor told to them by the player.
		[[nodiscard]] bool mayLetGo(const World& world, const outfits::ColonyOutfits& colony, EntityID colonist, EntityID old) {
			const auto* owner = world.getComponent<Owner>(old);
			return owner != nullptr && owner->colonist == colonist && !owner->given && colony.toldToWear(old) == kInvalidEntity;
		}

		/// Whether `taken`, on for `putOnFor`, does for everything `old` did, and is as warm to `within` a share: `old` is
		/// then of no more use.
		[[nodiscard]] bool replaces(
			const outfits::ColonyOutfits& colony, EntityID colonist, const outfits::Candidate& taken, const outfits::PutOnFor& putOnFor,
			const outfits::Candidate& old, float within
		) {
			std::vector<assets::ClothingSlot> takenIn = taken.garment->wornIn;
			std::vector<assets::ClothingSlot> oldIn = old.garment->wornIn;
			std::ranges::sort(takenIn);
			std::ranges::sort(oldIn);
			if (takenIn != oldIn || taken.garment->everyday != old.garment->everyday || taken.garment->armour != old.garment->armour ||
				!putOnFor.definition.empty()) {
				return false;
			}
			for (const auto* garment : {taken.garment, old.garment}) {
				for (const assets::GarmentEffectDef& effect : garment->effects) {
					const float before = outfits::effectOf(*old.garment, old.material, effect.name);
					const float now = outfits::effectOf(*taken.garment, taken.material, effect.name);
					if (std::abs(now - before) > within * std::max(std::abs(now), std::abs(before))) {
						return false;
					}
				}
			}
			const outfits::ColonistClothing& theirs = colony.clothingOf(colonist);
			for (const assets::ClothingSlot slot : oldIn) {
				const auto& ticks = theirs.slots[static_cast<std::size_t>(slot)];
				if (ticks.has_value() && ticks->includes(old.garment->type, old.defName) && !ticks->includes(taken.garment->type, taken.defName)) {
					return false;
				}
			}
			const auto doesFor = [&](std::span<const outfits::OutfitId> named) { return !suits(colony, named, old) || suits(colony, named, taken); };
			if (theirs.assigned.has_value() && !doesFor({&*theirs.assigned, 1})) {
				return false;
			}
			const std::vector<outfits::ColonistCondition> conditions = colony.conditionsOf(colonist);
			return std::ranges::all_of(conditions, [&](const outfits::ColonistCondition& each) {
				const outfits::ClothingCondition* definition = colony.definitions().find(each.condition->definition);
				// What went on for something that will be over makes way again after it, and `old` is what it makes way for.
				const bool passes = putOnFor.condition == each.condition->id && (definition == nullptr || !definition->always());
				return doesFor(each.outfits) && (!passes || suits(colony, each.outfits, old));
			});
		}

		/// What `memory` holds of a definition within `within` metres of any of `places`, the nearest first.
		[[nodiscard]] std::vector<PlaceKey>
		rememberedNear(const Memory& memory, uint32_t defNameId, std::span<const world::WorldPoint> places, float within) {
			std::vector<std::pair<float, PlaceKey>> near;
			const RememberedOfDefinition*			remembered = memory.rememberedOfDefinition(defNameId);
			if (remembered == nullptr) {
				return {};
			}
			std::vector<world::WorldCell> cells;
			for (const world::WorldPoint place : places) {
				world::WorldGrid::active().cellsNear(place, within, kMemoryCellSize, cells);
				for (const world::WorldCell& at : cells) {
					const MemoryCell* cell = remembered->cellAt(at);
					for (const PlaceKey& key : cell != nullptr ? std::span<const PlaceKey>(cell->keys) : std::span<const PlaceKey>()) {
						const float meters = metersApart(place, memory.getWorldEntity(key)->position);
						if (meters <= within) {
							near.emplace_back(meters, key);
						}
					}
				}
			}
			std::ranges::sort(near);
			std::vector<PlaceKey> keys;
			keys.reserve(near.size());
			std::ranges::transform(near, std::back_inserter(keys), &std::pair<float, PlaceKey>::second);
			return keys;
		}
	} // namespace

	const char* clothesReasonName(ChosenClothes::Reason reason) {
		return kReasonNames[static_cast<std::size_t>(reason)];
	}

	void AIDecisionSystem::setClothesRules(const conditions::ConditionVocabulary& vocabulary, const outfits::OutfitWeights& weights) {
		clothesVocabulary = &vocabulary;
		clothesWeights = &weights;
	}

	bool AIDecisionSystem::isMidJob(const ChainDecision& decision, bool carriesInNext) {
		const Task& task = decision.currentTask;
		const bool	works = task.chain.active() && task.chain.entryKind == ChainEntryKind::Work;
		return taskCargo(task) > 0 || decision.inventory.carryingPackagedEntity.has_value() || (works && !task.load.empty()) ||
			   (carriesInNext && (!task.load.empty() || !task.abandoned.empty()));
	}

	bool AIDecisionSystem::isPutDownForWork(const Task& task, const ChainOffer& next) {
		const ChainEntryKind at = task.chain.active() ? task.chain.entryKind : ChainEntryKind::None;
		return next.kind == ChainEntryKind::Work && (at == ChainEntryKind::Need || at == ChainEntryKind::Order || at == ChainEntryKind::LowMood);
	}

	bool AIDecisionSystem::isSleepOnOffer(const ChainDecision& decision, const EvaluatedOption& option) const {
		return (option.status == OptionStatus::Available || option.status == OptionStatus::Selected) && option.chainOffer < chainOffers.size() &&
			   decision.actions->sleepsFrom(chainOffers[option.chainOffer].chain, 0, 0);
	}

	world::WorldPoint AIDecisionSystem::workPlaceOf(const ChainDecision& decision, const ChainOffer& offer) const {
		if (offer.workedAt.has_value()) {
			return *offer.workedAt;
		}
		const bool cuts = offer.source.kind() == ChainTarget::Kind::Mover ||
						  (offer.source.kind() == ChainTarget::Kind::Thing && m_registry.hasCapability(offer.source.defNameId, assets::CapabilityType::Harvestable));
		if (cuts) {
			return offer.source.position;
		}
		return offer.destination.resolved() ? offer.destination.position : offer.target.resolved() ? offer.target.position : decision.position;
	}

	float AIDecisionSystem::workNear(const ChainDecision& decision, const WorkNear& near) {
		const GoalTaskRegistry& goals = GoalTaskRegistry::Get();
		const float				within = creatureOf(decision.entity)->changeClothes->row->stretchWithin;
		const ClaimExclusion	self = {.colonist = decision.entity};
		float					seconds = 0.0F;
		std::set<PlaceKey>		counted; // a tree one goal is to be cut for is no use to another
		const auto				counts = [&](RowHandle under) {
			 return isUnder(*library, under, near.row) && (decision.priorities == nullptr || !decision.priorities->settings[under.index].forbidden);
		};
		const auto metersFrom = [&near](world::WorldPoint point) {
			float nearest = metersApart(near.places.front(), point);
			for (const world::WorldPoint place : near.places) {
				nearest = std::min(nearest, metersApart(place, point));
			}
			return nearest;
		};
		const auto cutSeconds = [this](uint32_t source) {
			const assets::AssetDefinition* definition = m_registry.getDefinitionById(source);
			if (definition == nullptr) {
				return 0.0F;
			}
			const auto& can = definition->capabilities;
			const float durability = can.harvestable.has_value() ? can.harvestable->durability : can.huntable.has_value() ? can.huntable->durability : 0.0F;
			return durability / harvestWorkRate(0.0F);
		};
		// One they know of, nobody else is at, that has something to give, and that there is a way to.
		const auto countsCut = [&](const PlaceKey& key) { return !counted.contains(key) && canCut(decision, key); };

		std::vector<uint64_t> goalsNear;
		for (const world::WorldPoint place : near.places) {
			goals.goalsBesidesMarksWithin(place, within, goalsNear);
		}
		std::ranges::sort(goalsNear);
		goalsNear.erase(std::ranges::unique(goalsNear).begin(), goalsNear.end());
		for (std::size_t workIndex = 0; workIndex < library->work.size() && seconds < near.enough; ++workIndex) {
			const assets::WorkEntry&				   work = library->work[workIndex];
			const assets::EntryHandle<assets::WorkEntry> handle{static_cast<uint32_t>(workIndex)};
			const std::optional<GoalType>			   type = workChains[workIndex].goalType;
			if (!type.has_value()) {
				continue;
			}
			if (*type == GoalType::Marked) {
				const auto rowOf = [&](const GoalTask& goal) {
					return workRowOf({.work = handle, .goal = goal, .root = *goals.getGoal(goals.rootOf(goal.id))});
				};
				readMarkGroups(decision, workIndex);
				std::vector<MarkedPlaceGroup> groups;
				goals.forEachMarkedPlaceGroup(work.mark->handle, [&](MarkedPlaceGroup group, const GoalTask& one) {
					if (std::ranges::find(markGroups, group, &TakenMarkGroup::group) != markGroups.end() && counts(rowOf(one))) {
						groups.push_back(group);
					}
				});
				for (const world::WorldPoint place : near.places) {
					goals.forEachMarkedPlaceNearestFirst(
						work.mark->handle, place, [&](MarkedPlaceGroup group) { return std::ranges::find(groups, group) != groups.end(); },
						[&](const GoalTask& goal, float meters) {
							if (meters > within || seconds >= near.enough) {
								return false;
							}
							if (const PlaceKey& key = std::get<PlaceKey>(goal.marked->key); countsCut(key)) {
								counted.insert(key);
								seconds += cutSeconds(goal.destinationDefNameId);
							}
							return true;
						}
					);
				}
				goals.forEachMarkedCreature(work.mark->handle, [&](const GoalTask& goal) {
					const AnimalKey& creature = std::get<AnimalKey>(goal.marked->key);
					const auto*		 at = world->getComponent<Location>(world->liveAnimals().find(creature));
					if (at != nullptr && metersFrom(at->point) <= within && counts(rowOf(goal)) &&
						!m_claims.useHolder(ClaimTarget(creature), self).has_value()) {
						seconds += cutSeconds(goal.destinationDefNameId);
					}
				});
				continue;
			}
			if (*type == GoalType::Harvest || *type == GoalType::Seed) {
				// What is still to be cut for each goal, wherever its goods go, from what they know of near by that gives it.
				// What a storage container lacks of a category's minimum is one amount, whichever of its items are cut for it.
				struct CategoryLeft {
					uint64_t			 root = 0;
					assets::ItemCategory category = assets::ItemCategory::None;
					uint32_t			 units = 0;
				};
				std::vector<CategoryLeft> categoriesLeft;
				// A field's goal asks for all its seed, and the fields have what is stored and lies about between them.
				std::map<uint32_t, uint32_t> seedLeft;
				for (const uint64_t goalId : nearGoals) {
					const GoalTask* goal = goals.getGoal(goalId);
					if (goal == nullptr || goal->type != *type || goal->status == GoalStatus::NowhereToStand) {
						continue;
					}
					const GoalTask& root = *goals.getGoal(goals.rootOf(goalId));
					for (const uint32_t item : goal->acceptedDefNameIds) {
						uint32_t	  left = goals.needLeft(*world, m_claims, root.id, item, NeedBasis::Harvest, self);
						CategoryLeft* ofCategory = nullptr;
						uint32_t*	  ofSeed = nullptr;
						if (left > 0 && *type == GoalType::Seed) {
							const auto [known, isNew] = seedLeft.try_emplace(item, 0U);
							if (isNew) {
								known->second = stillToCut(decision, root, item, true);
							}
							ofSeed = &known->second;
							left = std::min(left, *ofSeed);
						}
						if (left > 0 && root.owner == GoalOwner::StorageGoalSystem) {
							const StorageLevel level = storageLevelOf(*world, m_registry, root.destinationEntity, item);
							if (level.categoryMinimum > 0) {
								const Moving arriving = arrivingAt(m_claims, m_registry, level, root.id, item, self);
								auto		 known = std::ranges::find_if(categoriesLeft, [&](const CategoryLeft& each) {
									return each.root == root.id && each.category == level.category;
								});
								if (known == categoriesLeft.end()) {
									categoriesLeft.push_back(
										{.root = root.id, .category = level.category, .units = level.categoryShort(arriving)}
									);
									known = std::prev(categoriesLeft.end());
								}
								ofCategory = &*known;
								left = std::min(left, std::max(level.ownShortage(arriving), ofCategory->units));
							}
						}
						const uint32_t before = left;
						for (const uint32_t source : decision.memory.definitionsWith(assets::CapabilityType::Harvestable)) {
							const assets::AssetDefinition* definition = m_registry.getDefinitionById(source);
							const auto&					   gives = definition->capabilities.harvestable;
							if (left == 0 || !gives.has_value() || m_registry.getDefNameId(gives->yieldDefName) != item ||
								!counts(workRowOf({.work = handle, .goal = *goal, .root = root, .item = item, .source = source})) ||
								(!holdsOwnToolToCut(*world, decision.entity, decision.inventory, decision.currentTask, m_registry, definition) &&
								 toolFirst(decision, workIndex, work.chain.handle, definition) == nullptr)) {
								continue;
							}
							const uint32_t each = std::max((gives->amountMin + gives->amountMax) / 2U, 1U);
							for (const PlaceKey& key : rememberedNear(decision.memory, source, near.places, within)) {
								if (left == 0 || seconds >= near.enough) {
									break;
								}
								if (countsCut(key)) {
									counted.insert(key);
									seconds += cutSeconds(source);
									left -= std::min(left, each);
								}
							}
						}
						if (ofSeed != nullptr) {
							*ofSeed -= before - left;
						}
						if (ofCategory != nullptr) {
							ofCategory->units -= std::min(ofCategory->units, before - left);
						}
					}
				}
				continue;
			}
			for (const uint64_t goalId : goalsNear) {
				const GoalTask* goal = goals.getGoal(goalId);
				if (goal == nullptr || goal->type != *type || goal->status == GoalStatus::NowhereToStand) {
					continue;
				}
				const GoalTask& root = *goals.getGoal(goals.rootOf(goalId));
				if (!counts(workRowOf({
						.work = handle,
						.goal = *goal,
						.root = root,
						.item = goal->acceptedDefNameIds.empty() ? 0U : goal->acceptedDefNameIds.front(),
					}))) {
					continue;
				}
				const auto* structure = world->getComponent<StructureBlueprint>(goal->destinationEntity);
				const auto* queue = world->getComponent<WorkQueue>(goal->destinationEntity);
				if (*type == GoalType::Craft) {
					const CraftingJob*		 job = queue != nullptr ? queue->getNextJob() : nullptr;
					const assets::RecipeDef* recipe = job != nullptr ? m_recipeRegistry.getRecipe(job->recipeDefName) : nullptr;
					if (recipe != nullptr) {
						seconds += assets::jobWorkSeconds(std::max(recipe->workAmount * static_cast<float>(job->remaining()) - job->workDone, 0.0F));
					}
				} else if (structure != nullptr && (*type == GoalType::Build || *type == GoalType::Deconstruct)) {
					const float left = *type == GoalType::Build ? structure->workTotal - structure->workDone : structure->workDone;
					seconds += std::max(left, 0.0F) / constructionWorkRate(0.0F);
				} else if (goal->status == GoalStatus::Available) {
					// A haul or a placing: the walk there and back.
					seconds += 2.0F * metersApart(near.haulsFrom, goal->destinationPosition) * decision.secondsPerMeter;
				}
			}
		}
		return seconds;
	}

	void AIDecisionSystem::followActivities(
		const ChainDecision& decision, const outfits::ColonyOutfits& colony, const ChainOffer& next, assets::EntryHandle<assets::WorkRow> row,
		ChosenClothes& chosen
	) {
		const assets::ChangeClothesRow& tuning = *creatureOf(decision.entity)->changeClothes->row;
		std::vector<RowHandle>			named;
		for (const outfits::ColonistCondition& each : colony.conditionsOf(decision.entity)) {
			const outfits::ClothingCondition* definition = colony.definitions().find(each.condition->definition);
			const RowHandle asked = definition != nullptr && definition->asks == outfits::ConditionAsks::Work ? library->findWorkRow(each.condition->work)
																											  : RowHandle{};
			if (asked.valid() && std::ranges::find(named, asked) == named.end()) {
				named.push_back(asked);
			}
		}
		std::erase_if(chosen.activities, [&](RowHandle held) { return std::ranges::find(named, held) == named.end(); });
		if (named.empty()) {
			chosen.idleSince.reset();
			return;
		}
		if (next.kind == ChainEntryKind::Idle) {
			chosen.idleSince = chosen.idleSince.value_or(decision.now);
			if (decision.now - *chosen.idleSince > tuning.idleHours * kSecondsAnHour) {
				chosen.activities.clear();
			}
			return;
		}
		if (next.kind != ChainEntryKind::Work || !row.valid()) {
			return;
		}
		chosen.idleSince.reset();
		const auto isHeld = [&](RowHandle each) { return std::ranges::find(chosen.activities, each) != chosen.activities.end(); };
		// Measured from the job they are about to begin: by the time they are there it is too late to dress for it.
		const world::WorldPoint there = workPlaceOf(decision, next);
		const world::WorldPoint haulsFrom = next.source.resolved() ? next.source.position : decision.position;
		const float				enough = tuning.stretchHours * kSecondsAnHour;
		const auto				isStretch = [&](RowHandle each) {
			 return workNear(decision, {.row = each, .places = {there}, .haulsFrom = haulsFrom, .enough = enough}) >= enough;
		};
		for (const RowHandle each : named) {
			if (isUnder(*library, row, each) && !isHeld(each) && isStretch(each)) {
				chosen.activities.push_back(each);
			}
		}
		// One job of another kind, the logs carried in between two trees, is no reason to change back.
		const auto isElsewhere = [&](RowHandle held) { return !isUnder(*library, row, held); };
		if (std::ranges::any_of(chosen.activities, isElsewhere)) {
			const bool anotherStretch = isStretch(row);
			std::erase_if(chosen.activities, [&](RowHandle held) {
				return isElsewhere(held) &&
					   (anotherStretch ||
						workNear(decision, {.row = held, .places = {there, haulsFrom, decision.position}, .haulsFrom = haulsFrom, .enough = 1.0F}) <= 0.0F);
			});
		}
	}

	ChosenClothes::Asked
	AIDecisionSystem::askedOf(const ChainDecision& decision, const outfits::ColonyOutfits& colony, const ChosenClothes& chosen, bool toBed, outfits::Moment& moment) {
		// A condition that reads whether they are bound for sleep is to say what it will once they set off.
		Task&	   task = *world->getComponent<Task>(decision.entity);
		const bool bound = std::exchange(task.boundForSleep, toBed);
		moment = outfits::readMoment({
			.definitions = colony.definitions(),
			.vocabulary = *clothesVocabulary,
			.world = *world,
			.colonist = decision.entity,
			.rows = library->workRows,
		});
		task.boundForSleep = bound;
		moment.work.clear();
		if (!toBed) {
			for (const RowHandle row : chosen.activities) {
				moment.work.push_back(library->workRows[row.index].id);
			}
		}
		ChosenClothes::Asked asked{.revision = colony.revisionOf(decision.entity), .conditions = {}, .amounts = {}, .keptFromThem = {}};
		for (const outfits::ColonistCondition& each : colony.conditionsOf(decision.entity)) {
			if (outfits::holdsIn(*each.condition, colony.definitions(), moment)) {
				asked.conditions.push_back(each.condition->id);
			}
		}
		std::ranges::transform(moment.amounts, std::back_inserter(asked.amounts), &outfits::AmountNow::definition);
		for (const outfits::ToldToWear& told : colony.clothingOf(decision.entity).told) {
			if (hasOn(decision.inventory, told.item)) {
				continue;
			}
			// Nowhere is on its way between two places: put down, and not yet on the ground. One they wait for isn't kept from them.
			const std::optional<ItemWhere> where = findItem(*world, told.item);
			const bool					   kept = where.has_value() ? where->holder != decision.entity && world->hasComponent<Colonist>(where->holder) &&
																 !isMovingThing(*world, where->holder, told.item)
															   : clothesStepFor(*world, decision.entity, ClothesStep::Kind::PutOn, told.item) == nullptr;
			if (kept) {
				asked.keptFromThem.push_back(told.item);
			}
		}
		return asked;
	}

	std::vector<outfits::Candidate>
	AIDecisionSystem::garmentsFor(const ChainDecision& decision, const outfits::ColonyOutfits& colony, ChosenClothes& chosen) {
		const auto* change = world->getComponent<ClothesChange>(decision.entity);
		const auto	stepFor = [&](EntityID item) -> const ClothesStep* {
			if (change == nullptr) {
				return nullptr;
			}
			const auto step = std::ranges::find_if(change->steps, [&](const ClothesStep& each) {
				return each.item == item && each.kind == ClothesStep::Kind::PutOn;
			});
			return step != change->steps.end() ? &*step : nullptr;
		};
		struct Elsewhere {
			outfits::Candidate garment;
			ItemWhere		   where;
		};
		const std::vector<std::pair<EntityID, EntityID>> spokenFor = garmentsSpokenFor(*world, decision.entity);

		std::vector<outfits::Candidate> on;
		std::vector<Elsewhere>			elsewhere;
		forEachPlacedStack(*world, [&](const PlacedStack& stack) {
			if (stack.uniqueItem == kInvalidEntity || clothingOf(*world, stack.uniqueItem) == nullptr) {
				return;
			}
			const bool gaveUp = std::ranges::find(chosen.gaveUp, stack.uniqueItem) != chosen.gaveUp.end();
			outfits::Candidate candidate = candidateFor(*world, stack.uniqueItem);
			const ClothesStep* step = stepFor(candidate.item);
			const auto*		   pack = world->getComponent<LaidByPack>(stack.holder);
			// What they were told to wear is chosen however far off it is, so one given up on is left out.
			if (gaveUp && (stack.holder == decision.entity || colony.toldToWear(candidate.item) == decision.entity)) {
				return;
			}
			if (stack.holder == decision.entity || (pack != nullptr && pack->colonist == decision.entity)) {
				candidate.worn = stack.place == ItemPlace::Worn;
				on.push_back(candidate);
				return;
			}
			// What they laid by to sleep goes back on by itself, so it counts as on.
			if (step != nullptr && step->laidBy) {
				candidate.worn = true;
				candidate.putOnFor = step->putOnFor;
				on.push_back(candidate);
				return;
			}
			const auto* at = world->getComponent<Location>(stack.holder);
			if (at == nullptr && pack == nullptr) {
				return;
			}
			candidate.distance = at != nullptr && !gaveUp ? metersApart(decision.position, at->point) : kOutOfReach;
			candidate.owner = whoseToWear(*world, spokenFor, candidate.item, stack.holder);
			if (candidate.owner == kInvalidEntity && !mayTake(*world, decision.entity, stack.holder)) {
				candidate.distance = kOutOfReach; // in somebody's own storage container
			}
			elsewhere.push_back({.garment = candidate, .where = {.holder = stack.holder, .place = stack.place}});
		});
		std::ranges::sort(elsewhere, {}, [](const Elsewhere& each) { return std::tuple(each.garment.distance, each.garment.item); });

		// The nearest of each kind and material that can be had, of theirs and of what is shared, and for the reasons the
		// nearest of each kind that can't.
		const float					 farthest = clothesWeights->farthest;
		std::vector<outfits::Candidate> found = std::move(on);
		const auto						carried = std::ssize(found);
		const auto						have = [&](const outfits::Candidate& like, bool reachable) {
			   return std::any_of(found.begin() + carried, found.end(), [&](const outfits::Candidate& each) {
				   return each.defName == like.defName && each.owner == like.owner &&
						  (reachable ? each.distance <= farthest && each.material == like.material : each.distance > farthest);
			   });
		};
		chosen.lacking.outOfReach.clear();
		for (auto& [candidate, where] : elsewhere) {
			if (colony.toldToWear(candidate.item) == decision.entity) {
				found.push_back(candidate);
				continue;
			}
			if (candidate.owner != kInvalidEntity && candidate.owner != decision.entity) {
				if (!have(candidate, candidate.distance <= farthest)) {
					found.push_back(candidate);
				}
				continue;
			}
			// One they have set off for stays in reach however far the last one took them.
			const ClothesStep* step = stepFor(candidate.item);
			if (step != nullptr) {
				candidate.distance = step->taken ? 0.0F : std::min(candidate.distance, farthest);
			}
			const bool inReach = candidate.distance <= farthest;
			if (inReach && step == nullptr && have(candidate, true)) {
				continue;
			}
			if (inReach && step == nullptr) {
				ChainOffer		  offer;
				const bool		  known = knowsPlaceOf(*world, decision.entity, candidate.item, where.holder);
				const StepOutlook outlook =
					known ? outlookOnFetching(
								decision, {.kind = ClothesStep::Kind::PutOn, .item = candidate.item, .putOnFor = {}}, where, false, offer
							)
						  : StepOutlook{};
				if (!known) {
					candidate.distance = kOutOfReach;
				} else if (outlook.kind != StepOutlook::Kind::Offered && !outlook.onItsWay) {
					candidate.distance = kOutOfReach;
					chosen.lacking.outOfReach.push_back(candidate.item);
				}
			}
			if (candidate.distance <= farthest || !have(candidate, false)) {
				found.push_back(candidate);
			}
		}
		return found;
	}

	bool AIDecisionSystem::somethingTurnedUp(const ChainDecision& decision, const outfits::ColonyOutfits& colony, ChosenClothes& chosen) {
		ChosenClothes::Lacking& lacking = chosen.lacking;
		if (lacking.wouldDo.empty()) {
			return false;
		}
		const GarmentMoves&		 moves = *garmentMoves(*world);
		const PlaceKeyChangeLog& seen = decision.memory.worldEntityChanges;
		const float hours = static_cast<float>(decision.now - lacking.lookedAt) / kSecondsAnHour;
		bool		looks = colony.revision() != lacking.colony || hours >= creatureOf(decision.entity)->changeClothes->row->lookAgainHours;
		if (!looks && moves.version() == lacking.garments && seen.version() == lacking.memory) {
			return false;
		}
		const auto wouldDo = [&](uint32_t defNameId) { return std::ranges::binary_search(lacking.wouldDo, defNameId); };
		const auto wasSeen = [&](const PlaceKey& key) {
			looks = looks || (decision.memory.getWorldEntity(key) != nullptr &&
							  (wouldDo(key.defNameId) || m_registry.hasCapability(key.defNameId, assets::CapabilityType::Storage)));
		};
		const auto hasMoved = [&](EntityID item) {
			const auto* thing = world->getComponent<UniqueItem>(item);
			looks = looks || (thing != nullptr && wouldDo(m_registry.getDefNameId(thing->defName)));
		};
		const bool sightsKnown = seen.forEachChangeSince(lacking.memory, wasSeen);
		const bool movesKnown = moves.forEachChangeSince(lacking.garments, hasMoved);
		lacking.memory = seen.version();
		lacking.garments = moves.version();
		lacking.colony = colony.revision();
		if (!looks && sightsKnown && movesKnown) {
			return false;
		}
		lacking.lookedAt = decision.now;

		struct There {
			float	  meters = 0.0F;
			EntityID  item = kInvalidEntity;
			ItemWhere where;
		};
		std::vector<There>								 there;
		const std::vector<std::pair<EntityID, EntityID>> spokenFor = garmentsSpokenFor(*world, decision.entity);
		forEachPlacedStack(*world, [&](const PlacedStack& stack) {
			const auto* thing = stack.uniqueItem != kInvalidEntity ? world->getComponent<UniqueItem>(stack.uniqueItem) : nullptr;
			if (thing == nullptr || (stack.holder == decision.entity && stack.place == ItemPlace::Worn) ||
				clothesStepFor(*world, decision.entity, ClothesStep::Kind::PutOn, stack.uniqueItem) != nullptr) {
				return;
			}
			const ChosenClothes::Lacking::Kind kind{m_registry.getDefNameId(thing->defName), thing->material};
			const auto*						   at = world->getComponent<Location>(stack.holder);
			const bool told = colony.toldToWear(stack.uniqueItem) == decision.entity;
			if (!wouldDo(kind.first) || (!told && std::ranges::find(lacking.offered, kind) != lacking.offered.end()) || at == nullptr) {
				return;
			}
			const EntityID whose = whoseToWear(*world, spokenFor, stack.uniqueItem, stack.holder);
			const float	   meters = metersApart(decision.position, at->point);
			if ((whose == kInvalidEntity || whose == decision.entity) && (told || meters <= lacking.farthest) &&
				mayTake(*world, decision.entity, stack.holder) && knowsPlaceOf(*world, decision.entity, stack.uniqueItem, stack.holder)) {
				there.push_back({.meters = meters, .item = stack.uniqueItem, .where = {.holder = stack.holder, .place = stack.place}});
			}
		});
		std::ranges::sort(there, {}, [](const There& each) { return std::tuple(each.meters, each.item); });
		lacking.outOfReach.clear();
		for (const There& each : there) {
			// One given up on is worth another try only once nothing stands in its way.
			ChainOffer		  offer;
			const StepOutlook outlook =
				outlookOnFetching(decision, {.kind = ClothesStep::Kind::PutOn, .item = each.item, .putOnFor = {}}, each.where, true, offer);
			if (outlook.kind == StepOutlook::Kind::Offered || outlook.onItsWay) {
				std::erase(chosen.gaveUp, each.item);
				return true;
			}
			lacking.outOfReach.push_back(each.item);
		}
		return false;
	}

	void AIDecisionSystem::noteLacking(
		const ChainDecision& decision, const outfits::ColonyOutfits& colony, std::span<const outfits::Candidate> candidates,
		const outfits::ClothesChoice& choice, ChosenClothes& chosen
	) {
		ChosenClothes::Lacking& lacking = chosen.lacking;
		lacking.wouldDo.clear();
		lacking.offered.clear();
		lacking.farthest = clothesWeights->farthest;

		// What asks for something in a slot, the first first, as chooseClothes goes by it.
		std::vector<outfits::AskedBy> asks{{.from = outfits::AskedFrom::Hand}, {.from = outfits::AskedFrom::Assigned}};
		for (const outfits::ConditionId condition : chosen.asked.conditions) {
			asks.push_back({.from = outfits::AskedFrom::Condition, .condition = condition});
		}
		outfits::BySlot<std::vector<outfits::AskedBy>> unmet;
		outfits::BySlot<bool>						   isBare{};
		bool										   lacksAny = false;
		for (std::size_t slot = 0; slot < unmet.size(); ++slot) {
			const outfits::SlotAnswer& answer = choice.slots[slot];
			const bool isCovered = std::ranges::any_of(choice.wear, [&](const outfits::Worn& each) {
				const std::vector<assets::ClothingSlot>& in = candidates[each.candidate].garment->wornIn;
				return std::ranges::find(in, static_cast<assets::ClothingSlot>(slot)) != in.end();
			});
			isBare[slot] = !isCovered && !answer.metFor.has_value() && clothesWeights->bare[slot] > 0.0F;
			if (answer.notWorn.has_value()) {
				// Those below what they have on is on for are none they go without.
				const auto end = isCovered && answer.metFor.has_value() ? std::ranges::find(asks, *answer.metFor) : asks.end();
				unmet[slot].assign(asks.begin(), end);
			}
			lacksAny = lacksAny || isBare[slot] || !unmet[slot].empty();
		}
		// What they were told to wear and gave up on is wanted, whatever else they have on.
		for (const outfits::ToldToWear& told : colony.clothingOf(decision.entity).told) {
			const auto* thing = world->getComponent<UniqueItem>(told.item);
			if (thing != nullptr && std::ranges::find(chosen.gaveUp, told.item) != chosen.gaveUp.end()) {
				lacking.wouldDo.push_back(m_registry.getDefNameId(thing->defName));
			}
		}
		if (!lacksAny && lacking.wouldDo.empty()) {
			return;
		}
		for (const std::string& defName : m_registry.getDefinitionNames()) {
			const assets::AssetDefinition* definition = m_registry.getDefinition(defName);
			const assets::GarmentDef*	   garment = definition != nullptr ? definition->garment.get() : nullptr;
			const auto					   fills = [&](assets::ClothingSlot slot) {
				const auto index = static_cast<std::size_t>(slot);
				return isBare[index] || std::ranges::any_of(unmet[index], [&](const outfits::AskedBy& asked) {
						   return isTickedBy(colony, decision.entity, asked, slot, *garment, defName);
					   });
			};
			if (garment != nullptr && std::ranges::any_of(garment->wornIn, fills)) {
				lacking.wouldDo.push_back(m_registry.getDefNameId(defName));
			}
		}
		std::ranges::sort(lacking.wouldDo);
		for (const outfits::Candidate& candidate : candidates) {
			const uint32_t defNameId = m_registry.getDefNameId(std::string(candidate.defName));
			if (!candidate.worn && candidate.distance <= lacking.farthest && (candidate.owner == kInvalidEntity || candidate.owner == decision.entity) &&
				std::ranges::binary_search(lacking.wouldDo, defNameId)) {
				lacking.offered.emplace_back(defNameId, world->getComponent<UniqueItem>(candidate.item)->material);
			}
		}
		PlaceKeyChangeLog& seen = world->getComponent<Memory>(decision.entity)->worldEntityChanges;
		seen.keep();
		lacking.memory = seen.version();
		lacking.garments = garmentMoves(*world)->version();
		lacking.colony = colony.revision();
		lacking.lookedAt = decision.now;
	}

	void AIDecisionSystem::letGoOfReplaced(const ChainDecision& decision, const outfits::ColonyOutfits& colony, ChosenClothes& chosen) {
		const float within = creatureOf(decision.entity)->changeClothes->row->replacesWithin;
		std::erase_if(chosen.replaced, [&](const ChosenClothes::Replaced& each) {
			if (!world->isAlive(each.garment) || ownerOf(*world, each.garment) != decision.entity || !world->isAlive(each.by)) {
				return true;
			}
			if (!hasOn(decision.inventory, each.by)) {
				return clothesStepFor(*world, decision.entity, ClothesStep::Kind::PutOn, each.by) == nullptr;
			}
			// The player may have given it to them, or asked for it, since it was chosen to go.
			const outfits::Candidate by = candidateFor(*world, each.by);
			if (hasOn(decision.inventory, each.garment) || !mayLetGo(*world, colony, decision.entity, each.garment) ||
				!replaces(colony, decision.entity, by, by.putOnFor, candidateFor(*world, each.garment), within)) {
				return true;
			}
			letGoFor(*world, each.garment, each.by);
			if (holdsItem(decision.inventory, each.garment)) {
				fileAwayStep(*world, decision.entity, each.garment);
			}
			return true;
		});
	}

	void AIDecisionSystem::changeInto(
		const ChainDecision& decision, const outfits::ColonyOutfits& colony, std::span<const outfits::Candidate> candidates,
		const outfits::ClothesChoice& choice, ChosenClothes& chosen
	) {
		const bool			  toBed = chosen.forBed;
		// To bed, armour is the sleep's own to take off, and to put back on in the morning.
		const auto			  leftToSleep = [&](const outfits::Candidate& each) { return toBed && comesOffToSleep(std::string(each.defName)); };
		std::vector<outfits::Worn> wear = choice.wear;
		std::ranges::sort(wear, {}, [&](const outfits::Worn& each) {
			const outfits::Candidate& candidate = candidates[each.candidate];
			return std::tuple(!candidate.worn, candidate.distance, candidate.item);
		});
		std::vector<ClothesStep>			   steps;
		std::vector<const outfits::Candidate*> goingOn;
		chosen.wearing.clear();
		const float replacesWithin = creatureOf(decision.entity)->changeClothes->row->replacesWithin;
		for (const outfits::Worn& each : wear) {
			const outfits::Candidate& candidate = candidates[each.candidate];
			if (leftToSleep(candidate) || std::ranges::find(chosen.asked.keptFromThem, candidate.item) != chosen.asked.keptFromThem.end()) {
				continue;
			}
			steps.push_back({.kind = ClothesStep::Kind::PutOn, .item = candidate.item, .putOnFor = each.putOnFor, .beforeBed = toBed});
			chosen.wearing.push_back(candidate.item);
			std::erase_if(chosen.replaced, [&](const ChosenClothes::Replaced& old) { return old.garment == candidate.item; });
			if (!candidate.worn) {
				goingOn.push_back(&candidate);
			}
		}
		for (std::size_t index = 0; index < candidates.size(); ++index) {
			const outfits::Candidate& candidate = candidates[index];
			if (!candidate.worn || leftToSleep(candidate) || std::ranges::find(wear, index, &outfits::Worn::candidate) != wear.end()) {
				continue;
			}
			const auto by = std::ranges::find_if(goingOn, [&](const outfits::Candidate* each) {
				return assets::clashingPlace(*each->garment, *candidate.garment).has_value();
			});
			if (by == goingOn.end()) {
				steps.push_back({.kind = ClothesStep::Kind::TakeOff, .item = candidate.item, .putOnFor = {}, .beforeBed = toBed});
				continue;
			}
			const auto reason = std::ranges::find_if(wear, [&](const outfits::Worn& each) { return &candidates[each.candidate] == *by; });
			if ((*by)->owner == kInvalidEntity && mayLetGo(*world, colony, decision.entity, candidate.item) &&
				replaces(colony, decision.entity, **by, reason->putOnFor, candidate, replacesWithin)) {
				chosen.replaced.push_back({.garment = candidate.item, .by = (*by)->item});
			}
		}
		for (const EntityID refused : changeClothes(*world, decision.entity, steps)) {
			std::erase(chosen.wearing, refused);
			chosen.gaveUp.push_back(refused);
		}
	}

	bool AIDecisionSystem::chooseClothes(const ChainDecision& decision, const DecisionTrace& trace, const EvaluatedOption* selected, bool starts) {
		outfits::ColonyOutfits* colony = clothesWeights != nullptr && selected != nullptr ? colonyOutfits(*world) : nullptr;
		const CreatureChains*	creature = colony != nullptr ? creatureOf(decision.entity) : nullptr;
		if (creature == nullptr || !creature->changeClothes.has_value() || !isColonyMember(*world, decision.entity)) {
			return false;
		}
		Reason		reason = Reason::None;
		const auto	because = [&reason](Reason why) { reason = reason == Reason::None ? why : reason; };
		if (!world->hasComponent<ChosenClothes>(decision.entity)) {
			world->addComponent<ChosenClothes>(decision.entity, ChosenClothes{});
			because(Reason::FirstLook);
		}
		ChosenClothes&		 chosen = *world->getComponent<ChosenClothes>(decision.entity);
		const Task&			 task = decision.currentTask;
		const ChainEntryKind at = task.chain.active() ? task.chain.entryKind : ChainEntryKind::None;
		const ChainOffer&	 next = chainOffers[selected->chainOffer];
		const bool			 sleeps = next.kind == ChainEntryKind::Need && decision.actions->sleepsFrom(next.chain, 0, 0);
		if (task.boundForSleep) {
			chosen.sleepAsks = chosen.sleepAsks && chosen.forBed;
			chosen.forBed = true;
			return false;
		}
		const bool between = at == ChainEntryKind::None || at == ChainEntryKind::Idle || at == ChainEntryKind::Change ||
							 (starts && (sleeps || isPutDownForWork(task, next)));
		if (!between || isMidJob(decision, next.carriesIn) || world->hasComponent<PlayerOrder>(decision.entity)) {
			return false;
		}
		// The night's things come off, and the pack goes on, before the day's clothes are chosen.
		if (chosen.forBed && next.kind == ChainEntryKind::Change) {
			return false;
		}

		const bool		asks = hasSetup(*colony, decision.entity) ||
						  std::ranges::any_of(colony->definitions().all, [](const outfits::ClothingCondition& each) { return each.amount.has_value(); });
		outfits::Moment moment;
		moment.holds.resize(colony->definitions().all.size());
		if (chosen.forBed && !sleeps) {
			const auto isSleep = [&](const EvaluatedOption& option) { return isSleepOnOffer(decision, option); };
			if (next.kind != ChainEntryKind::Need || std::ranges::none_of(trace.options, isSleep)) {
				chosen.forBed = false;
				chosen.sleepAsks = false;
				because(Reason::Woke);
			}
		} else if (sleeps && !chosen.forBed) {
			chosen.forBed = true;
			// Somebody about to drop goes to bed as they are.
			if (asks && selected->tier > m_rungs.criticalNeed) {
				const ChosenClothes::Asked asleep = askedOf(decision, *colony, chosen, true, moment);
				ChosenClothes::Asked	   awake = askedOf(decision, *colony, chosen, false, moment);
				// The end of the day's work alone is no reason to undress.
				std::erase_if(awake.conditions, [&](outfits::ConditionId id) {
					const auto conditions = colony->conditionsOf(decision.entity);
					const auto each = std::ranges::find_if(conditions, [id](const auto& condition) { return condition.condition->id == id; });
					const auto* definition = colony->definitions().find((*each).condition->definition);
					return definition != nullptr && definition->asks == outfits::ConditionAsks::Work;
				});
				chosen.sleepAsks = asleep != awake;
			}
			if (chosen.sleepAsks) {
				chosen.activities.clear();
				because(Reason::BoundForSleep);
			}
		}

		const std::size_t activitiesBefore = chosen.activities.size();
		if (asks && !chosen.forBed) {
			followActivities(decision, *colony, next, selected->row, chosen);
		}
		const bool lost = std::erase_if(chosen.wearing, [&](EntityID item) {
							  const bool on = hasOn(decision.inventory, item);
							  if (on && ownerOf(*world, item) == decision.entity) {
								  return false;
							  }
							  if (!on && clothesStepFor(*world, decision.entity, ClothesStep::Kind::PutOn, item) != nullptr) {
								  return false;
							  }
							  if (!on && world->isAlive(item)) {
								  chosen.gaveUp.push_back(item);
							  }
							  return true;
						  }) > 0;
		const bool toBed = chosen.forBed && chosen.sleepAsks;
		ChosenClothes::Asked asked = asks ? askedOf(decision, *colony, chosen, toBed, moment)
										  : ChosenClothes::Asked{.revision = colony->revisionOf(decision.entity), .conditions = {}, .amounts = {}, .keptFromThem = {}};
		if (reason == Reason::None && asked != chosen.asked) {
			const bool setup = asked.revision != chosen.asked.revision || asked.keptFromThem != chosen.asked.keptFromThem;
			because(setup ? Reason::Setup : chosen.activities.size() != activitiesBefore ? Reason::Activity : Reason::Conditions);
		}
		// What is on by now settles this whatever else they are about to choose.
		letGoOfReplaced(decision, *colony, chosen);
		if (reason != Reason::None) {
			chosen.gaveUp.clear();
		} else if (lost) {
			because(Reason::GarmentGone);
		} else if (!chosen.forBed && somethingTurnedUp(decision, *colony, chosen)) {
			because(Reason::TurnedUp);
		}
		if (reason == Reason::None) {
			return false;
		}
		chosen.asked = std::move(asked);

		// With nothing asked of them, somebody in their own everyday clothes with nothing bare would only find that out.
		const auto isPlain = [&] {
			outfits::BySlot<bool> covered{};
			for (const ItemStack& stack : decision.inventory.worn) {
				const assets::GarmentDef* garment = clothingOf(*world, stack.uniqueItem);
				if (garment == nullptr) {
					continue;
				}
				if (!garment->everyday || ownerOf(*world, stack.uniqueItem) != decision.entity ||
					world->getComponent<UniqueItem>(stack.uniqueItem)->putOnFor != outfits::PutOnFor{}) {
					return false;
				}
				for (const assets::ClothingSlot slot : garment->wornIn) {
					covered[static_cast<std::size_t>(slot)] = true;
				}
			}
			for (std::size_t slot = 0; slot < covered.size(); ++slot) {
				if (!covered[slot] && clothesWeights->bare[slot] > 0.0F) {
					return false;
				}
			}
			return true;
		};
		const auto* change = world->getComponent<ClothesChange>(decision.entity);
		const bool	changes = change != nullptr && std::ranges::any_of(change->steps, [](const ClothesStep& step) {
			 return !step.laidBy && (step.kind == ClothesStep::Kind::PutOn || step.kind == ClothesStep::Kind::TakeOff);
		 });
		if (!asks && !changes && isPlain()) {
			chosen.lacking = {};
			chosen.wearing.clear();
			for (const ItemStack& stack : decision.inventory.worn) {
				if (clothingOf(*world, stack.uniqueItem) != nullptr) {
					chosen.wearing.push_back(stack.uniqueItem);
				}
			}
			return false;
		}

		// Told to wear it, it is theirs from now, whoever's it was: that one takes it off when they next look.
		const std::vector<outfits::ToldToWear> told = colony->clothingOf(decision.entity).told;
		for (const outfits::ToldToWear& each : told) {
			if (const auto* owner = world->getComponent<Owner>(each.item); owner == nullptr || owner->colonist != decision.entity || !owner->given) {
				giveTo(*world, each.item, decision.entity);
			}
		}
		const std::vector<outfits::Candidate> candidates = garmentsFor(decision, *colony, chosen);
		const outfits::ClothesChoice		  choice = outfits::chooseClothes({
			.colony = *colony,
			.colonist = decision.entity,
			.moment = moment,
			.candidates = candidates,
			.weights = *clothesWeights,
		});
		chosen.reason = reason;
		chosen.chosenAt = decision.now;
		keepSlotAnswers(*world, decision.entity, choice.slots);
		noteLacking(decision, *colony, candidates, choice, chosen);
		changeInto(decision, *colony, candidates, choice, chosen);
		LOG_INFO(
			Engine, "[AI] Entity %llu chose what to wear (%s): %zu garments, %s", static_cast<unsigned long long>(decision.entity),
			clothesReasonName(reason), chosen.wearing.size(), isChanging(*world, decision.entity) ? "changing" : "as they are"
		);
		return isChanging(*world, decision.entity);
	}

} // namespace ecs
