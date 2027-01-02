#include "GlobalTaskAdapter.h"
#include "CraftingAdapter.h"
#include "TaskRowText.h"
#include "WorkStallText.h"
#include "scenes/game/ui/RelativePlaceText.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <ecs/EntityPosition.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/InventoryMass.h>
#include <ecs/TakeApart.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/components/WorkQueue.h>
#include <ecs/systems/ColonyGoalWork.h>
#include <ecs/systems/ColonyHarvest.h>
#include <ecs/systems/ColonyStock.h>
#include <ecs/systems/MarkSystem.h>
#include <ecs/systems/WorkHistorySystem.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace world_sim::adapters {

	namespace {

		/// A goal type's place in the list (lower = higher in display)
		uint8_t goalTypePriority(ecs::GoalType type) {
			switch (type) {
				case ecs::GoalType::Harvest:
					return 1;
				case ecs::GoalType::Craft:
					return 2;
				case ecs::GoalType::Haul:
					return 3;
				case ecs::GoalType::Build:
					return 4; // reads Cut -> Haul -> Build for a site
				case ecs::GoalType::PlacePackaged:
					return 5;
				case ecs::GoalType::Deconstruct:
					return 6;
				case ecs::GoalType::Marked:
				case ecs::GoalType::Field:
				case ecs::GoalType::Till:
				case ecs::GoalType::Seed:
				case ecs::GoalType::Sow:
				case ecs::GoalType::Reap:
					break; // marks and fields never list here (goalsForDisplay)
			}
			return 255;
		}

		/// A goal type's display prefix (e.g., "Cut", "Haul")
		std::string goalTypePrefix(ecs::GoalType type) {
			switch (type) {
				case ecs::GoalType::Harvest:
					return "Cut";
				case ecs::GoalType::Haul:
					return "Haul";
				case ecs::GoalType::Build:
					return "Build";
				case ecs::GoalType::Craft:
					return "Craft";
				case ecs::GoalType::PlacePackaged:
					return "Place";
				case ecs::GoalType::Deconstruct:
					return "Deconstruct";
				case ecs::GoalType::Marked:
				case ecs::GoalType::Field:
				case ecs::GoalType::Till:
				case ecs::GoalType::Seed:
				case ecs::GoalType::Sow:
				case ecs::GoalType::Reap:
					break; // marks and fields never list here (goalsForDisplay)
			}
			return "";
		}

		/// What a supply goal's root wants its goods for: " (for crafting)", " (for building)", or "" for any other goal.
		std::string getParentContext(const ecs::GoalTaskRegistry& registry, const ecs::GoalTask& goal) {
			if (!goal.parentGoalId.has_value()) {
				return "";
			}

			const auto* parentGoal = registry.getGoal(goal.parentGoalId.value());
			if (parentGoal == nullptr) {
				return "";
			}
			return parentGoal->type == ecs::GoalType::Craft	 ? " (for crafting)"
				   : parentGoal->type == ecs::GoalType::Build ? " (for building)"
															  : "";
		}

		/// Get display label for an asset from its defNameId
		std::string getAssetLabel(uint32_t defNameId) {
			auto&			   registry = assets::AssetRegistry::Get();
			const std::string& defName = registry.getDefName(defNameId);
			if (defName.empty()) {
				return "Unknown";
			}

			return registry.labelOf(defName);
		}

		/// The recipe input a craft's Haul waits on for enough of any one of its items; null for every other goal.
		const assets::RecipeInput* choiceWaitedOn(const ecs::World& world, const ecs::GoalTaskRegistry& registry, const ecs::GoalTask& goal) {
			const ecs::GoalTask* parent = goal.parentGoalId.has_value() ? registry.getGoal(*goal.parentGoalId) : nullptr;
			if (goal.type != ecs::GoalType::Haul || goal.acceptedDefNameIds.size() < 2 || parent == nullptr ||
				parent->type != ecs::GoalType::Craft) {
				return nullptr;
			}
			const auto*				 queue = world.getComponent<ecs::WorkQueue>(parent->destinationEntity);
			const ecs::CraftingJob*	 job = queue != nullptr ? queue->getNextJob() : nullptr;
			const assets::RecipeDef* recipe = job != nullptr ? assets::RecipeRegistry::Get().getRecipe(job->recipeDefName) : nullptr;
			return recipe != nullptr ? recipe->choice() : nullptr;
		}

		/// Build description for a goal based on type and accepted items
		std::string buildGoalDescription(const ecs::World& world, const ecs::GoalTask& goal, const ecs::GoalTaskRegistry& goalRegistry) {
			std::string prefix = goalTypePrefix(goal.type);
			std::string context = getParentContext(goalRegistry, goal);

			// For Harvest goals, describe what's being harvested
			if (goal.type == ecs::GoalType::Harvest) {
				if (goal.yieldDefNameId != 0) {
					// Show what item this harvest yields (e.g., "Cut Tree" for Wood)
					return prefix + " for " + getAssetLabel(goal.yieldDefNameId) + context;
				}
				return prefix + context;
			}

			// A Haul names what it takes: the first items it names, then every category it takes by its label ("Haul
			// Wood", "Haul Stone, Wood +1", "Haul Raw Materials, Food, Clothing"). A storage container's goal also lists goods it
			// pulls for a category, which no rule names and the category's label covers.
			if (goal.type == ecs::GoalType::Haul) {
				if (const assets::RecipeInput* choice = choiceWaitedOn(world, goalRegistry, goal)) {
					return prefix + " " + assets::RecipeRegistry::labelOf(*choice) + context;
				}
				const bool				 hasRules = world.hasComponent<ecs::StorageConfiguration>(goal.destinationEntity);
				std::vector<std::string> accepted;
				for (const uint32_t item : goal.acceptedDefNameIds) {
					if (hasRules && !ecs::isNamedByRule(world, assets::AssetRegistry::Get(), goal.destinationEntity, item)) {
						continue;
					}
					if (std::string label = getAssetLabel(item); std::ranges::find(accepted, label) == accepted.end()) {
						accepted.push_back(std::move(label));
					}
				}
				std::string taken = joinNames(accepted);
				for (const assets::ItemCategory category : goal.acceptedCategories) {
					taken += (taken.empty() ? "" : ", ") + std::string(assets::itemCategoryLabel(category));
				}
				return taken.empty() ? prefix + context : prefix + " " + taken + context;
			}

			// Build umbrella: the whole structure (its children are the Cut/Haul rows).
			if (goal.type == ecs::GoalType::Build) {
				return "Build structure";
			}

			if (goal.type == ecs::GoalType::Deconstruct) {
				const auto* item =
					ecs::isOrderedApart(world, goal.destinationEntity) ? world.getComponent<ecs::Appearance>(goal.destinationEntity) : nullptr;
				return item != nullptr ? prefix + " " + assets::AssetRegistry::Get().labelOf(item->defName) : "Deconstruct structure";
			}

			// For Craft goals, show crafting
			if (goal.type == ecs::GoalType::Craft) {
				return "Craft";
			}

			// For PlacePackaged, show generic placement
			if (goal.type == ecs::GoalType::PlacePackaged) {
				return "Place Item";
			}

			// For destination-based goals, use the destination name
			if (goal.destinationDefNameId != 0) {
				return prefix + " " + getAssetLabel(goal.destinationDefNameId);
			}

			return prefix;
		}

		/// The colonists' names, joined for a row ("Alice, Bob +2").
		std::string colonistNames(ecs::World& world, std::span<const ecs::EntityID> colonists) {
			std::vector<std::string> names;
			names.reserve(colonists.size());
			for (const ecs::EntityID entity : colonists) {
				if (const auto* colonist = world.getComponent<ecs::Colonist>(entity)) {
					names.push_back(colonist->name);
				}
			}
			return joinNames(names);
		}

		/// A Craft goal's materials for its station's next job: the recipe's total inputs, and how many of
		/// them the root no longer needs.
		CraftMaterials craftMaterials(ecs::World& world, const ecs::GoalTask& goal) {
			const auto*				 queue = world.getComponent<ecs::WorkQueue>(goal.destinationEntity);
			const ecs::CraftingJob* job = queue != nullptr ? queue->getNextJob() : nullptr;
			const auto*				 recipe = job != nullptr ? assets::RecipeRegistry::Get().getRecipe(job->recipeDefName) : nullptr;
			if (recipe == nullptr) {
				return {0, 0};
			}
			const auto& registry = ecs::GoalTaskRegistry::Get();
			uint32_t	required = 0;
			uint32_t	missing = 0;
			for (const auto& input : recipe->inputs) {
				required += input.count;
				missing += input.itemOf(job->material()) == 0 ? input.count : 0U;
			}
			for (const assets::RecipeItem& needed : recipe->itemsFor(job->material())) {
				missing += registry.remainingNeed(world, goal.id, needed.item, ecs::NeedBasis::Stock);
			}
			return {.landed = required - std::min(missing, required), .required = required};
		}

		/// The tool type a cut waits on while its root still needs more than is on its way; "" when it waits on none, or on
		/// room to stand first.
		std::string toolAwaited(ecs::World& world, const ecs::ColonyGoalWork& work, const ecs::ColonyHarvest& harvest, const ecs::GoalTask& goal) {
			if (goal.type != ecs::GoalType::Harvest || goal.status == ecs::GoalStatus::NowhereToStand) {
				return {};
			}
			const std::string& tool = harvest.missingToolFor(goal.yieldDefNameId);
			if (tool.empty()) {
				return {};
			}
			const auto count = work.itemCount(world, goal);
			return count.has_value() && count->needed == 0 ? std::string{} : tool;
		}

		/// Whether a cut nobody could have the tool for is passed over: its root's open Haul brings the same item, with more of it
		/// known loose or stored (a pile a colonist knows is gone is neither), or all that is still needed on its way.
		/// Goal status alone can't say so, since a known tree keeps a Haul from reading no source after the last stored goods are lifted. `stock` is read on first need.
		bool haulServesInstead(
			ecs::World& world, const ecs::ColonyGoalWork& work, const ecs::GoalTask& cut, std::optional<std::unordered_set<uint32_t>>& stock
		) {
			if (!cut.parentGoalId.has_value()) {
				return false;
			}
			for (const ecs::GoalTask* way : ecs::GoalTaskRegistry::Get().getChildGoals(*cut.parentGoalId)) {
				if (way->type != ecs::GoalType::Haul || way->status != ecs::GoalStatus::Available ||
					std::ranges::find(way->acceptedDefNameIds, cut.yieldDefNameId) == way->acceptedDefNameIds.end()) {
					continue;
				}
				if (const auto count = work.itemCount(world, *way); count.has_value() && count->needed == 0) {
					return true;
				}
				if (!stock.has_value()) {
					stock = ecs::collectColonyStock(world, assets::AssetRegistry::Get(), ecs::collectKnownGone(world));
				}
				return stock->contains(cut.yieldDefNameId);
			}
			return false;
		}

		/// Why a storage container's short goods wait, in the work table's words; "" for what somebody allowed it has yet
		/// to look at.
		std::string waitText(const ecs::RefillWait& wait) {
			if (!wait.reason.has_value()) {
				return "no known source";
			}
			// A tool, which the row names.
			if (wait.reason->stall == ecs::WorkStall::Missing) {
				return {};
			}
			std::string text = stallText(*wait.reason, wait.someoneIdle);
			if (!text.empty()) {
				text.front() = static_cast<char>(std::tolower(static_cast<unsigned char>(text.front())));
			}
			return text;
		}

		/// Whether somebody is offered, or at, any of what would bring what `wait` is short of.
		bool isComing(const ecs::ColonyGoalWork& work, const ecs::RefillWait& wait) {
			return std::ranges::any_of(wait.ways, [&](const auto& way) { return work.hasWorkOn(way.first, way.second); });
		}

		/// Add to a storage goal's row what its container is short of that nobody is offered. With nobody at any work for the
		/// goal, the row's status is why the first of it waits; what waits for another reason has it beside it.
		void addWaits(TaskRowFacts& facts, const ecs::ColonyGoalWork& work, const ecs::GoalTask& goal, std::span<const ecs::RefillWait> waits) {
			if (goal.type == ecs::GoalType::Harvest) {
				facts.needed = waits.empty() ? 0U : waits.front().units;
			}
			struct Group {
				std::string				 reason;
				std::vector<std::string> items;
			};
			std::vector<Group> groups;
			bool			   ofCategory = false;
			for (const ecs::RefillWait& wait : waits) {
				if (isComing(work, wait)) {
					continue;
				}
				ofCategory = ofCategory || wait.category != assets::ItemCategory::None;
				if (facts.missingTool.empty() && wait.reason.has_value() && !wait.reason->missing.empty()) {
					facts.missingTool = wait.reason->missing.front().tool;
				}
				const std::string reason = waitText(wait);
				auto			  group = std::ranges::find(groups, reason, &Group::reason);
				if (group == groups.end()) {
					group = groups.insert(groups.end(), Group{.reason = reason});
				}
				group->items.push_back(std::format(
					"{} {}", wait.units,
					wait.category != assets::ItemCategory::None ? std::string(assets::itemCategoryLabel(wait.category)) : getAssetLabel(wait.item)
				));
			}
			std::span<const Group> beside = groups;
			if (!work.hasWork(goal) && !groups.empty()) {
				facts.waitsOn = groups.front().reason;
				const bool oneItem = goal.type == ecs::GoalType::Harvest ||
									 (!ofCategory && goal.acceptedDefNameIds.size() == 1 && goal.acceptedCategories.empty());
				if (oneItem) {
					facts.needed = waits.front().units;
				} else {
					facts.neededItems = joinNames(groups.front().items);
				}
				beside = beside.subspan(1);
			}
			for (const Group& group : beside) {
				const std::string needs = "needs " + joinNames(group.items);
				facts.waiting.push_back(group.reason.empty() ? needs : needs + ": " + group.reason);
			}
		}

		/// Convert goal to display data
		GlobalTaskDisplayData goalToDisplayData(
			ecs::World&					 world,
			const ecs::GoalTaskRegistry& goalRegistry,
			const ecs::ColonyGoalWork&	 work,
			const ecs::GoalTask&		 goal,
			std::string					 missingTool,
			std::span<const ecs::RefillWait> waits,
			world::WorldPoint			 referencePosition,
			std::unordered_map<std::string, std::string>& toolOwned
		) {
			GlobalTaskDisplayData data;
			data.id = goal.id;

			// Build description with parent context
			data.description = buildGoalDescription(world, goal, goalRegistry);

			// The destination, from the reference.
			data.position = relativePlaceText(referencePosition, goal.destinationPosition);
			data.distanceValue = ecs::metersApart(referencePosition, goal.destinationPosition);

			TaskRowFacts facts{
				.buildSite = goal.type == ecs::GoalType::Build,
				.teardownSite = goal.type == ecs::GoalType::Deconstruct,
				.blocked = goal.status == ecs::GoalStatus::Blocked,
				.noSource = goal.status == ecs::GoalStatus::NoSource,
				.nowhereToStand = goal.status == ecs::GoalStatus::NowhereToStand,
				.allSourcesClaimed = work.allSourcesClaimed(goal.id),
				.missingTool = std::move(missingTool),
				.distance = data.distanceValue,
				.workers = colonistNames(world, work.workersOf(goal)),
			};
			if (facts.workers.empty()) {
				facts.knownTo = colonistNames(world, work.offeredTo(goal.id));
			}
			// A build or teardown's progress lives on the blueprint's workDone.
			if (const auto* bp = world.getComponent<ecs::StructureBlueprint>(goal.destinationEntity); bp != nullptr) {
				if (facts.buildSite) {
					facts.buildPercent = static_cast<int>(bp->progress() * 100.0F);
					facts.underConstruction = bp->phase == ecs::StructureBlueprint::BuildPhase::UnderConstruction;
					if (const auto awaited = toolsSiteAwaits(world, goal.destinationEntity); !awaited.empty()) {
						facts.missingTool = awaited.begin()->second;
					}
				}
				if (facts.teardownSite) {
					facts.teardownPercent = static_cast<int>(bp->displayProgress(true) * 100.0F);
				}
			}
			if (facts.blocked && goal.type == ecs::GoalType::Craft) {
				facts.materials = craftMaterials(world, goal);
			}
			if (const assets::RecipeInput* choice = facts.noSource ? choiceWaitedOn(world, goalRegistry, goal) : nullptr) {
				const ObtainableMaterials materials = collectObtainableMaterials(world, goal.destinationEntity);
				if (std::ranges::any_of(choice->items, [&](uint32_t item) {
						return isMaterialObtainable(materials, assets::AssetRegistry::Get().getDefName(item), 1);
					})) {
					facts.tooFewOfOne = tooFewOfOneText(choice->group);
				}
			}
			if (const auto count = work.itemCount(world, goal)) {
				facts.needed = count->needed;
				facts.onTheWay = count->onTheWay;
			}
			if (goal.owner == ecs::GoalOwner::StorageGoalSystem) {
				addWaits(facts, work, goal, waits);
			}
			if (!facts.missingTool.empty()) {
				facts.toolOwned = toolOwnedOnce(world, toolOwned, facts.missingTool);
			}
			TaskRowText row = taskRowText(facts);
			data.status = std::move(row.status);
			data.statusDetail = std::move(row.detail);
			data.isBlocked = row.blocked;
			data.isUnassigned = row.unassigned;

			data.taskTypePriority = goalTypePriority(goal.type);

			return data;
		}

		/// Every goal row with something to do, Cut/Haul/Build reading as a chain per site and
		/// Craft/PlacePackaged/Deconstruct rounding it out. Build is the umbrella (the destination holder), so a site
		/// shows its build step, not just its material children; a structure being torn down shows its
		/// Deconstruct goal while it has work left to tear down. A storage container keeps its umbrella while it has rules,
		/// so it and its cut are rows while some colonist is offered work toward them, and while they are what would bring
		/// something the container is short of its minimum of (ecs::refillWaits), with why any of that waits; one that only has
		/// room for more is none, nor is a cut nobody was offered, or could have the tool for, while the known stock would do. A
		/// craft's or a site's cut nobody could have the tool for is left out while its Haul serves instead (haulServesInstead).
		/// With `knownTo`, only the goals that colonist works or its last decision offered work toward. A mark's goal is
		/// never a row: a decision offers only the marks that could be its pick (AIDecisionSystem::offerMarkedWork), so the offers say nothing of the rest of them.
		std::vector<GlobalTaskDisplayData>
		goalsForDisplay(ecs::World& world, ecs::ClaimIndex& claims, world::WorldPoint referencePosition, std::optional<ecs::EntityID> knownTo) {
			auto&							   registry = ecs::GoalTaskRegistry::Get();
			std::vector<GlobalTaskDisplayData> result;
			const ecs::ColonyGoalWork		   work(world, claims);
			const ecs::ColonyHarvest		   harvest = ecs::collectColonyHarvest(world, assets::AssetRegistry::Get());
			std::optional<std::unordered_set<uint32_t>> stock;
			std::optional<ecs::RefillWaits>				waits;
			std::unordered_map<std::string, std::string> toolOwned; // by tool type, for every row
			for (ecs::GoalType type :
				 {ecs::GoalType::Harvest,
				  ecs::GoalType::Haul,
				  ecs::GoalType::Build,
				  ecs::GoalType::Craft,
				  ecs::GoalType::PlacePackaged,
				  ecs::GoalType::Deconstruct}) {
				for (const auto* goal : registry.getGoalsOfType(type)) {
					if (type == ecs::GoalType::Deconstruct) {
						// The goal outlives the last teardown tick until the next construction pass.
						const auto* blueprint = world.getComponent<ecs::StructureBlueprint>(goal->destinationEntity);
						if (blueprint == nullptr || blueprint->workDone <= 0.0F) {
							continue;
						}
					}
					if (type == ecs::GoalType::Harvest && !harvest.missingToolFor(goal->yieldDefNameId).empty() &&
						haulServesInstead(world, work, *goal, stock)) {
						continue;
					}
					const auto workers = work.workersOf(*goal);
					const bool works = knownTo.has_value() && std::ranges::find(workers, *knownTo) != workers.end();
					const auto offered = work.offeredTo(goal->id);
					if (knownTo.has_value() && !works && std::ranges::find(offered, *knownTo) == offered.end()) {
						continue;
					}
					std::string						 missingTool = toolAwaited(world, work, harvest, *goal);
					std::span<const ecs::RefillWait> waiting;
					if (goal->owner == ecs::GoalOwner::StorageGoalSystem) {
						if (!waits.has_value()) {
							waits = world.getSystem<ecs::WorkHistorySystem>().refillWaits(claims);
						}
						if (const auto found = waits->find(goal->id); found != waits->end()) {
							waiting = found->second;
						}
						// What other work toward a category's minimum brings is no reason to list this goal.
						const bool isWaiting = std::ranges::any_of(waiting, [&](const ecs::RefillWait& wait) {
							return wait.category == assets::ItemCategory::None || !isComing(work, wait);
						});
						const bool toolless = !missingTool.empty() && workers.empty();
						if (!isWaiting && (toolless || !work.hasWork(*goal))) {
							continue;
						}
					}
					result.push_back(
						goalToDisplayData(world, registry, work, *goal, std::move(missingTool), waiting, referencePosition, toolOwned)
					);
				}
			}
			return result;
		}

	} // anonymous namespace

	std::map<std::string, std::string> toolsSiteAwaits(const ecs::World& world, ecs::EntityID site) {
		std::map<std::string, std::string> awaited;
		const auto*						   marks = world.tryGetSystem<ecs::MarkSystem>();
		if (marks == nullptr || marks->registry().regionMarkCount(site) == 0) {
			return awaited;
		}
		const auto& registry = assets::AssetRegistry::Get();
		for (const auto& [target, mark] : marks->registry().all()) {
			if (mark.wait == ecs::MarkWait::NeedsTool && std::ranges::find(mark.regions, site) != mark.regions.end()) {
				awaited.emplace(getAssetLabel(mark.defNameId), ecs::toolToCut(registry.getDefinitionById(mark.defNameId)));
			}
		}
		return awaited;
	}

	std::vector<GlobalTaskDisplayData> getGlobalTasks(ecs::World& world, ecs::ClaimIndex& claims, world::WorldPoint referencePosition) {
		return goalsForDisplay(world, claims, referencePosition, std::nullopt);
	}

	std::vector<GlobalTaskDisplayData>
	getKnownTasks(ecs::World& world, ecs::ClaimIndex& claims, ecs::EntityID colonist, world::WorldPoint referencePosition) {
		return goalsForDisplay(world, claims, referencePosition, colonist);
	}

	void sortTasksForDisplay(std::vector<GlobalTaskDisplayData>& tasks) {
		std::sort(tasks.begin(), tasks.end(), [](const GlobalTaskDisplayData& a, const GlobalTaskDisplayData& b) {
			// 1. By task type priority
			if (a.taskTypePriority != b.taskTypePriority) {
				return a.taskTypePriority < b.taskTypePriority;
			}

			// 2. By whole metres as the row shows them (closer first); rows reading the same distance tie
			const long distanceA = std::lround(a.distanceValue);
			const long distanceB = std::lround(b.distanceValue);
			if (distanceA != distanceB) {
				return distanceA < distanceB;
			}

			// 3. Stable sort by ID
			return a.id < b.id;
		});
	}

} // namespace world_sim::adapters
