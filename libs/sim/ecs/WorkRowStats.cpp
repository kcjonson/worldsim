#include "WorkRowStats.h"

#include "ColonyMembership.h"
#include "GoalTaskRegistry.h"
#include "GoalWorkRow.h"
#include "InventoryMass.h"
#include "LoosePileIndex.h"
#include "WorkPriorities.h"
#include "World.h"
#include "components/DecisionTrace.h"
#include "components/Inventory.h"
#include "components/Memory.h"
#include "components/PlayerControlled.h"
#include "components/ResourceStack.h"
#include "components/SourceReachMemo.h"
#include "components/StorageConfiguration.h"
#include "components/StructureBlueprint.h"
#include "components/Task.h"
#include "components/WorkQueue.h"
#include "systems/ActionSystem.h"
#include "systems/ColonyStock.h"
#include "systems/GoalSystemHelpers.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>

#include <algorithm>
#include <iterator>
#include <map>
#include <unordered_set>
#include <utility>
#include <variant>

namespace ecs {

	namespace {

		using RowHandle = assets::EntryHandle<assets::WorkRow>;
		using WorkHandle = assets::EntryHandle<assets::WorkEntry>;

		[[nodiscard]] bool bringsGoods(const GoalTask& child) {
			return child.type == GoalType::Haul || child.type == GoalType::Harvest;
		}

		/// The library's entry for each way a goal is worked; not valid for one it has none for, whose work is not counted,
		/// since nobody could do it.
		class WorkKinds {
		  public:
			explicit WorkKinds(const assets::EntryLibrary& entryLibrary)
				: library(entryLibrary) {}

			[[nodiscard]] WorkHandle forGoal(assets::WorkGoal goal) const {
				return first([&](const assets::WorkEntry& work) { return work.goal == goal; });
			}
			[[nodiscard]] WorkHandle forMark(assets::EntryHandle<assets::MarkEntry> kind) const {
				return first([&](const assets::WorkEntry& work) {
					return work.goal == assets::WorkGoal::Marked && work.mark.has_value() && work.mark->handle == kind;
				});
			}
			[[nodiscard]] WorkHandle carriedIn() const {
				return first([](const assets::WorkEntry& work) { return work.sourceCarried; });
			}
			/// A haul from a loose pile, or from a storage container.
			[[nodiscard]] WorkHandle haulFrom(assets::CandidateSource source) const {
				return first([&](const assets::WorkEntry& work) {
					return work.goal == assets::WorkGoal::Haul && work.source.has_value() &&
						   std::ranges::any_of(library.queries[work.source->handle.index].from, [&](const assets::FromRow& row) {
							   return row.source == source;
						   });
				});
			}

		  private:
			template <typename Matches>
			[[nodiscard]] WorkHandle first(Matches&& matches) const {
				const auto found = std::ranges::find_if(library.work, matches);
				return found != library.work.end() ? WorkHandle{static_cast<uint32_t>(found - library.work.begin())} : WorkHandle{};
			}

			const assets::EntryLibrary& library;
		};

		class OpenWorkCounter {
		  public:
			OpenWorkCounter(World& countedWorld, const assets::EntryLibrary& entryLibrary)
				: world(countedWorld),
				  library(entryLibrary),
				  kinds(entryLibrary),
				  reading{.world = countedWorld, .library = entryLibrary, .definitions = definitions, .recipes = assets::RecipeRegistry::Get()} {
				count.open.assign(library.workRows.size(), 0U);
			}

			OpenWorkCount take() {
				gatherCarried();
				gatherStored();
				countMarks();
				countGoals(GoalType::Craft, assets::WorkGoal::Craft);
				countGoals(GoalType::Build, assets::WorkGoal::Build);
				countGoals(GoalType::Deconstruct, assets::WorkGoal::Deconstruct);
				countGoals(GoalType::PlacePackaged, assets::WorkGoal::PlacePackaged);
				// What a craft or a build needs of the stock is theirs before a storage container's.
				for (const GoalTask* goal : rootsOf(GoalType::Haul)) {
					stock(*goal);
				}
				return std::move(count);
			}

		  private:
			struct Stored {
				EntityID container = kInvalidEntity;
				uint8_t	 priority = 0;
				uint32_t units = 0;
			};
			/// Units taken toward a destination, and the haul that brings them.
			struct Taken {
				uint32_t   units = 0;
				WorkHandle work;
			};

			void open(WorkHandle work, const GoalTask& goal, const GoalTask& root, uint32_t item = 0, uint32_t source = 0) {
				if (work.valid()) {
					openIn(goalWorkRow(reading, {.work = work, .goal = goal, .root = root, .item = item, .source = source}), goal, root, item);
				}
			}

			void openIn(RowHandle row, const GoalTask& goal, const GoalTask& root, uint32_t item) {
				count.work.push_back({.row = row, .goalId = goal.id, .rootGoalId = root.id, .item = item});
				for (RowHandle above = row; above.valid(); above = library.workRows[above.index].parent) {
					++count.open[above.index];
				}
			}

			/// The goals of a type with no parent, by id, so goods in stock go to the same ones every time.
			[[nodiscard]] std::vector<const GoalTask*> rootsOf(GoalType type) {
				std::vector<const GoalTask*> roots;
				goals.forEachGoalOfType(type, [&](const GoalTask& goal) {
					if (!goal.parentGoalId.has_value()) {
						roots.push_back(&goal);
					}
				});
				count.reads.goals += static_cast<uint32_t>(roots.size());
				std::ranges::sort(roots, {}, &GoalTask::id);
				return roots;
			}

			void countMarks() {
				struct MarkRow {
					assets::EntryHandle<assets::MarkEntry> kind;
					uint32_t							   defNameId = 0;
					bool								   region = false;
					RowHandle							   row;
				};
				// Marks fall under a row by their kind, their thing, and whether a site asked: a few rows however many marks.
				std::vector<MarkRow> rows;
				goals.forEachGoalOfType(GoalType::Marked, [&](const GoalTask& goal) {
					++count.reads.goals;
					// Nobody knows the thing.
					if (goal.status == GoalStatus::NoSource || !goal.marked.has_value()) {
						return;
					}
					const GoalTask*	 parent = goal.parentGoalId.has_value() ? goals.getGoal(*goal.parentGoalId) : nullptr;
					const GoalTask&	 root = parent != nullptr ? *parent : goal;
					const WorkHandle work = kinds.forMark(goal.marked->kind);
					if (!work.valid()) {
						return;
					}
					const bool region = goal.marked->region.has_value();
					auto	   known = std::ranges::find_if(rows, [&](const MarkRow& each) {
						  return each.kind == goal.marked->kind && each.defNameId == goal.destinationDefNameId && each.region == region;
					  });
					if (known == rows.end()) {
						rows.push_back(
							{.kind = goal.marked->kind,
							 .defNameId = goal.destinationDefNameId,
							 .region = region,
							 .row = goalWorkRow(reading, {.work = work, .goal = goal, .root = root})}
						);
						known = std::prev(rows.end());
					}
					openIn(known->row, goal, root, 0);
				});
			}

			void countGoals(GoalType type, assets::WorkGoal worked) {
				const WorkHandle work = kinds.forGoal(worked);
				for (const GoalTask* goal : rootsOf(type)) {
					// A structure whose last bit of work is done keeps its goal until its system next looks.
					const auto* blueprint = world.getComponent<StructureBlueprint>(goal->destinationEntity);
					const bool	finished = (type == GoalType::Deconstruct && blueprint != nullptr && blueprint->workDone <= 0.0F) ||
										  (type == GoalType::Build && blueprint != nullptr && blueprint->phase == StructureBlueprint::BuildPhase::Complete);
					if (finished) {
						continue;
					}
					open(work, *goal, *goal);
					if (type == GoalType::Craft || type == GoalType::Build) {
						supply(*goal);
					}
				}
			}

			/// What `root`, a station's craft or a build site, is still short of.
			void supply(const GoalTask& root) {
				struct Ways {
					const GoalTask* haul = nullptr;
					const GoalTask* cut = nullptr;
				};
				std::map<uint32_t, Ways> wanted;
				for (const GoalTask* child : goals.getChildGoals(root.id)) {
					++count.reads.goals;
					// Held while the site is cleared: not asked for yet.
					if (!bringsGoods(*child) || child->status == GoalStatus::Blocked || child->acceptedDefNameIds.empty()) {
						continue;
					}
					Ways& ways = wanted[child->acceptedDefNameIds.front()];
					(child->type == GoalType::Haul ? ways.haul : ways.cut) = child;
				}
				for (const auto& [item, ways] : wanted) {
					uint32_t	   need = goals.remainingNeed(world, root.id, item, NeedBasis::Stock);
					const uint32_t inHand = std::min(need, carriedTo(root, item));
					need -= inHand;
					const Taken taken = takeFor(item, need, std::nullopt);
					if (inHand + taken.units > 0) {
						open(taken.units > 0 ? taken.work : kinds.carriedIn(), ways.haul != nullptr ? *ways.haul : root, root, item);
					}
					if (need > taken.units && ways.cut != nullptr) {
						open(kinds.forGoal(assets::WorkGoal::Harvest), *ways.cut, root, item, sourceOf(item));
					}
				}
			}

			/// What the storage container of `root` has room for.
			void stock(const GoalTask& root) {
				std::vector<uint32_t> items = root.acceptedDefNameIds;
				const std::size_t	  named = items.size();
				for (const uint32_t item : looseItems()) {
					const assets::AssetDefinition* definition = definitions.getDefinitionById(item);
					if (definition != nullptr && std::ranges::find(root.acceptedCategories, definition->category) != root.acceptedCategories.end()) {
						items.push_back(item);
					}
				}
				std::map<uint32_t, uint32_t> brought;
				for (std::size_t at = 0; at < items.size(); ++at) {
					const uint32_t item = items[at];
					if (std::find(items.begin(), items.begin() + static_cast<std::ptrdiff_t>(at), item) !=
						items.begin() + static_cast<std::ptrdiff_t>(at)) {
						continue;
					}
					// Only an item one of its rules names is pulled from another container, one of lower priority.
					std::optional<uint8_t> below;
					if (at < named) {
						below = priorityOf(root.destinationEntity, item);
					}
					const uint32_t inHand = carriedTo(root, item);
					if (inHand == 0 && !available(item, below)) {
						continue;
					}
					++count.reads.roomChecks;
					const uint32_t room = goals.remainingNeed(world, root.id, item, NeedBasis::Stock);
					const Taken	   taken = takeFor(item, room - std::min(room, inHand), below.value_or(0));
					if (inHand + taken.units > 0) {
						brought[item] = inHand + taken.units;
						open(taken.units > 0 ? taken.work : kinds.carriedIn(), root, root, item);
					}
				}
				std::vector<const GoalTask*> cuts = goals.getChildGoals(root.id);
				count.reads.goals += static_cast<uint32_t>(cuts.size());
				std::ranges::sort(cuts, {}, &GoalTask::id);
				for (const GoalTask* cut : cuts) {
					if (cut->type != GoalType::Harvest) {
						continue;
					}
					++count.reads.roomChecks;
					const auto found = brought.find(cut->yieldDefNameId);
					if (goals.remainingNeed(world, root.id, cut->yieldDefNameId, NeedBasis::Harvest) > (found != brought.end() ? found->second : 0U)) {
						open(kinds.forGoal(assets::WorkGoal::Harvest), *cut, root, cut->yieldDefNameId, sourceOf(cut->yieldDefNameId));
					}
				}
			}

			/// Goods on their way in a colonist's arms or pack, by the root they are for. A sleeper's are not coming, as the
			/// claims read them.
			void gatherCarried() {
				const auto note = [&](const auto& claims) {
					for (const Claim& claim : claims) {
						if (claim.kind() == ClaimKind::InFlight) {
							carried[{claim.target().goalId(), claim.itemDefNameId()}] +=
								cargoOnClaims(claims, claim.target().goalId(), claim.itemDefNameId());
						}
					}
				};
				for (auto [colonist, task, member] : world.view<Task, ColonyMember>()) {
					note(task.claims);
					if (task.suspended.has_value() && !task.boundForSleep) {
						note(task.suspended->claims);
					}
				}
			}

			[[nodiscard]] uint32_t carriedTo(const GoalTask& root, uint32_t item) const {
				const auto found = carried.find({root.id, item});
				return found != carried.end() ? found->second : 0U;
			}

			void gatherStored() {
				count.reads.storageContainers = static_cast<uint32_t>(world.count<StorageConfiguration>());
				for (const queries::KnownStorageContainer& known : collectFetchableStores(world, definitions)) {
					if (definitions.hasCapability(known.item, assets::CapabilityType::Carryable)) {
						stored[known.item].push_back({.container = known.storageContainer, .priority = known.priority, .units = known.quantity});
					}
				}
			}

			/// The items some member remembers lying loose, by id.
			[[nodiscard]] const std::vector<uint32_t>& looseItems() {
				if (!looseKnown.has_value()) {
					const std::unordered_set<uint32_t> remembered = collectLooseSources(world);
					looseKnown.emplace(remembered.begin(), remembered.end());
					std::ranges::sort(*looseKnown);
				}
				return *looseKnown;
			}

			/// Units of `item` lying in the piles the colony remembers, less what is already spoken for. A pile gone since it was
			/// seen is one unit: the colony still believes in it, and somebody will go to look.
			[[nodiscard]] uint32_t& looseUnits(uint32_t item) {
				const auto [found, asked] = loose.try_emplace(item, 0U);
				if (asked && std::ranges::binary_search(looseItems(), item)) {
					auto*						 actions = world.tryGetSystem<ActionSystem>();
					std::unordered_set<PlaceKey> read;
					for (auto [colonist, memory, member] : colonyMemories(world)) {
						for (const PlaceKey key : memory.worldEntitiesOfDef(item)) {
							if (!read.insert(key).second) {
								continue;
							}
							++count.reads.piles;
							const EntityID pile =
								actions != nullptr ? actions->loosePiles().find(world, item, memory.getWorldEntity(key)->position) : kInvalidEntity;
							found->second += pile != kInvalidEntity ? world.getComponent<ResourceStack>(pile)->quantity : 1U;
						}
					}
				}
				return found->second;
			}

			/// Whether any of `item` is left lying loose, or in a storage container of lower priority than `below`.
			[[nodiscard]] bool available(uint32_t item, std::optional<uint8_t> below) {
				const auto held = stored.find(item);
				return looseUnits(item) > 0 || (below.has_value() && held != stored.end() && std::ranges::any_of(held->second, [&](const Stored& each) {
						   return each.priority < *below && each.units > 0;
					   }));
			}

			/// Speak for up to `wanted` units of `item`: loose ones, then stored ones, of every container or of those with a
			/// priority under `below`.
			[[nodiscard]] Taken takeFor(uint32_t item, uint32_t wanted, std::optional<uint8_t> below) {
				if (wanted == 0) {
					return {};
				}
				uint32_t& lying = looseUnits(item);
				Taken	  taken{.units = std::min(wanted, lying), .work = kinds.haulFrom(assets::CandidateSource::Pile)};
				lying -= taken.units;
				if (const auto held = stored.find(item); held != stored.end()) {
					for (Stored& each : held->second) {
						if (taken.units == wanted || (below.has_value() && each.priority >= *below)) {
							continue;
						}
						if (taken.units == 0 && each.units > 0) {
							taken.work = kinds.haulFrom(assets::CandidateSource::StorageContainer);
						}
						const uint32_t units = std::min(wanted - taken.units, each.units);
						each.units -= units;
						taken.units += units;
					}
				}
				return taken;
			}

			[[nodiscard]] uint8_t priorityOf(EntityID container, uint32_t item) const {
				const auto* config = world.getComponent<StorageConfiguration>(container);
				const auto* definition = definitions.getDefinitionById(item);
				return config != nullptr && definition != nullptr
						   ? static_cast<uint8_t>(config->getPriorityFor(definition->defName, definition->category))
						   : uint8_t{0};
			}

			/// What a cut for `item` would be of, which its row goes by: a harvestable some member can cut, or failing that one a
			/// member knows of; the lowest id of either.
			[[nodiscard]] uint32_t sourceOf(uint32_t item) {
				const auto [found, asked] = sources.try_emplace(item, 0U);
				if (asked) {
					bool cuttable = false;
					for (auto [colonist, memory, member] : colonyMemories(world)) {
						const auto* inventory = world.getComponent<Inventory>(colonist);
						for (const uint32_t source : memory.definitionsWith(assets::CapabilityType::Harvestable)) {
							if (definitions.harvestYieldId(source) != item) {
								continue;
							}
							const bool holds = inventory != nullptr && holdsToolToCut(*inventory, definitions, definitions.getDefinitionById(source));
							if (found->second == 0 || (holds && !cuttable) || (holds == cuttable && source < found->second)) {
								found->second = source;
							}
							cuttable = cuttable || holds;
						}
					}
				}
				return found->second;
			}

			World&						 world;
			const assets::EntryLibrary&	 library;
			const assets::AssetRegistry& definitions = assets::AssetRegistry::Get();
			const GoalTaskRegistry&		 goals = GoalTaskRegistry::Get();
			WorkKinds					 kinds;
			GoalWorkReading				 reading;
			OpenWorkCount				 count;

			std::map<std::pair<uint64_t, uint32_t>, uint32_t> carried;
			std::unordered_map<uint32_t, std::vector<Stored>> stored;
			std::unordered_map<uint32_t, uint32_t>			  loose;
			std::optional<std::vector<uint32_t>>			  looseKnown;
			std::unordered_map<uint32_t, uint32_t>			  sources;
		};

		/// Whether `colonist` knows the marked thing and no route of his has failed to find a way to it.
		[[nodiscard]] bool knowsAWayTo(const World& world, EntityID colonist, const MarkTarget& target) {
			const auto* memory = world.getComponent<Memory>(colonist);
			const auto* reach = world.getComponent<SourceReachMemo>(colonist);
			if (memory == nullptr) {
				return false;
			}
			if (const auto* creature = std::get_if<MoverKey>(&target)) {
				return memory->knowsDynamicEntity(creature->entity) && (reach == nullptr || !reach->hasVerdict(creatureVerdictKey(creature->entity)));
			}
			const PlaceKey& thing = std::get<PlaceKey>(target);
			return memory->getWorldEntity(thing) != nullptr && (reach == nullptr || !reach->hasVerdict(thing));
		}

	} // namespace

	bool isIdle(const World& world, EntityID colonist) {
		const auto* task = world.getComponent<Task>(colonist);
		return task == nullptr || (!task->isActive() && task->reason.empty());
	}

	bool foundNoWork(const World& world, EntityID colonist) {
		if (world.hasComponent<PlayerControlled>(colonist)) {
			return false;
		}
		const auto* task = world.getComponent<Task>(colonist);
		return isIdle(world, colonist) || (task->isActive() && task->chain.entryKind == ChainEntryKind::Idle);
	}

	OpenWorkCount countOpenWork(World& world, const assets::EntryLibrary& library) {
		return OpenWorkCounter(world, library).take();
	}

	std::vector<bool> rowsTakingWork(const assets::EntryLibrary& library) {
		std::vector<bool> taking(library.workRows.size(), false);
		const auto		  take = [&](RowHandle row) {
			   if (row.valid()) {
				   taking[row.index] = true;
			   }
		};
		for (const assets::WorkEntry& work : library.work) {
			take(work.category.handle);
			for (const assets::WorkRowMatch& match : work.rowMatches) {
				take(match.row);
			}
		}
		for (const assets::NeedRowMatch& match : library.needRowMatches) {
			take(match.row);
		}
		return taking;
	}

	WorkStalls::WorkStalls(World& judgedWorld, const assets::EntryLibrary& entryLibrary, const OpenWorkCount& openWork)
		: world(judgedWorld),
		  library(entryLibrary),
		  count(openWork),
		  judged(openWork.work.size()) {}

	WorkStallReason WorkStalls::of(RowHandle row) {
		WorkStallReason	   reason;
		const assets::WorkRow& branch = library.workRows[row.index];
		for (std::size_t index = 0; index < count.work.size(); ++index) {
			const uint32_t under = count.work[index].row.index;
			if (under < row.index || under >= branch.branchEnd) {
				continue;
			}
			const WorkStallReason& piece = judge(index);
			if (piece.stall == WorkStall::EveryoneBusy) {
				return piece;
			}
			if (reason.stall == WorkStall::None || piece.stall < reason.stall) {
				reason = piece;
			} else if (piece.stall == reason.stall) {
				reason.missing.insert(reason.missing.end(), piece.missing.begin(), piece.missing.end());
			}
		}
		std::ranges::sort(reason.missing);
		const auto repeats = std::ranges::unique(reason.missing);
		reason.missing.erase(repeats.begin(), repeats.end());
		return reason;
	}

	const WorkStalls::Allowed& WorkStalls::allowedOn(RowHandle row) {
		const auto [found, added] = allowed.try_emplace(row.index);
		if (added) {
			Allowed& who = found->second;
			world.visitEach<ColonyMember>([&](EntityID colonist, const ColonyMember&) {
				if (!workPriorityOf(world, colonist, row).setting.forbidden) {
					who.colonists.push_back(colonist);
				}
				return true;
			});
			who.harvest = collectHarvestOf(world, assets::AssetRegistry::Get(), who.colonists);
		}
		return found->second;
	}

	const WorkStallReason& WorkStalls::judge(std::size_t index) {
		if (!judged[index].has_value()) {
			judged[index] = reasonFor(count.work[index]);
		}
		return *judged[index];
	}

	WorkStallReason WorkStalls::reasonFor(const OpenWork& work) {
		const auto&		registry = GoalTaskRegistry::Get();
		const auto&		definitions = assets::AssetRegistry::Get();
		const GoalTask* goal = registry.getGoal(work.goalId);
		if (goal == nullptr) {
			return {};
		}
		const Allowed& who = allowedOn(work.row);
		if (who.colonists.empty()) {
			return {.stall = WorkStall::NobodyAllowed};
		}
		const bool blocked = goal->status == GoalStatus::Blocked;
		switch (goal->type) {
			case GoalType::Craft: {
				WorkStallReason	   reason{.stall = WorkStall::Missing};
				const auto*		   queue = world.getComponent<WorkQueue>(goal->destinationEntity);
				const CraftingJob* job = queue != nullptr ? queue->getNextJob() : nullptr;
				const auto*		   recipe = job != nullptr ? assets::RecipeRegistry::Get().getRecipe(job->recipeDefName) : nullptr;
				if (recipe != nullptr) {
					for (const auto& input : recipe->inputs) {
						if (craftStationNeed(world, goal->destinationEntity, input.defNameId) > 0) {
							reason.missing.push_back({.item = input.defNameId});
						}
					}
				}
				if (!reason.missing.empty()) {
					return reason;
				}
				break;
			}
			case GoalType::Build: {
				if (!blocked) {
					break;
				}
				// Its materials are asked for only once its ground is clear and what it stands on is built.
				bool asked = false;
				bool held = false;
				for (const GoalTask* child : registry.getChildGoals(goal->id)) {
					asked = asked || bringsGoods(*child);
					held = held || child->type == GoalType::Marked || child->status == GoalStatus::Blocked;
				}
				WorkStallReason reason{.stall = WorkStall::Missing};
				for (const uint32_t item : goal->acceptedDefNameIds) {
					if (registry.remainingNeed(world, goal->id, item, NeedBasis::Stock) > 0) {
						reason.missing.push_back({.item = item});
					}
				}
				return asked && !held && !reason.missing.empty() ? reason : WorkStallReason{.stall = WorkStall::NotReady};
			}
			case GoalType::Harvest: {
				if (const std::string& tool = who.harvest.missingToolFor(work.item); !tool.empty()) {
					return {.stall = WorkStall::Missing, .missing = {{.tool = tool}}};
				}
				if (!who.harvest.knows(work.item)) {
					return {.stall = WorkStall::Unreachable};
				}
				break;
			}
			case GoalType::Marked: {
				const std::string& tool = toolToCut(definitions.getDefinitionById(goal->destinationDefNameId));
				const bool		   held = std::ranges::any_of(who.colonists, [&](EntityID colonist) {
					const auto* inventory = world.getComponent<Inventory>(colonist);
					return tool.empty() || (inventory != nullptr && inventoryHoldsToolType(*inventory, definitions, tool));
				});
				if (!held) {
					return {.stall = WorkStall::Missing, .missing = {{.tool = tool}}};
				}
				break;
			}
			case GoalType::Haul:
			case GoalType::Deconstruct:
			case GoalType::PlacePackaged: break;
		}
		if (blocked) {
			return {.stall = WorkStall::NotReady};
		}
		const bool reachable = goal->status != GoalStatus::NowhereToStand &&
							   std::ranges::any_of(who.colonists, [&](EntityID colonist) { return canReach(colonist, work); });
		return {.stall = reachable ? WorkStall::EveryoneBusy : WorkStall::Unreachable};
	}

	bool WorkStalls::canReach(EntityID colonist, const OpenWork& work) const {
		const GoalTask* goal = GoalTaskRegistry::Get().getGoal(work.goalId);
		if (goal->marked.has_value() && !knowsAWayTo(world, colonist, goal->marked->key)) {
			return false;
		}
		// His last decision asked about the work it ranked over what he picked, and with nothing picked about all of it. What
		// it found no source for, or no way to, it says so of; what it left out was out of his reach.
		bool offered = false;
		if (const auto* trace = world.getComponent<DecisionTrace>(colonist)) {
			for (const EvaluatedOption& option : trace->options) {
				// Goods in hand are carried in for the root. A mark's option names what its cut gives, which the mark doesn't.
				const bool forIt = option.chainGoalId == work.goalId || (goal->type == GoalType::Haul && option.chainGoalId == work.rootGoalId);
				if (!forIt || (option.chainItem != work.item && !goal->marked.has_value())) {
					continue;
				}
				if (option.status != OptionStatus::NoSource) {
					return true;
				}
				offered = true;
			}
		}
		return !offered && !foundNoWork(world, colonist);
	}

} // namespace ecs
