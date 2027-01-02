// Chain options in the decision: an option for each chain a creature's needs name, for each of its idle rows, for the
// order a colony member holds, and for each work entry, goal, and item the colony's goals offer a colony member, ranked
// and started through ActionSystem::startChain. See /docs/technical/queries-and-chains.md
// (Chains, How the decision offers a chain, Work, Rungs, Idle and player orders).

#include "AIDecisionSystem.h"

#include "ActionSystem.h"
#include "ChainClaims.h"
#include "ColonyStock.h"
#include "CraftMaterials.h"
#include "DeliveryStands.h"
#include "GoalSystemHelpers.h"
#include "MarkSystem.h"
#include "NavigationSystem.h"
#include "PlacedItemSystem.h"
#include "StorageGoalSystem.h"
#include "StripSystem.h"
#include "TimeSystem.h"
#include "ToolSearch.h"
#include "UseRoom.h"

#include "../ActionEntries.h"
#include "../ChainEntries.h"
#include "../ClothesChange.h"
#include "../ColonyMembership.h"
#include "../CutWork.h"
#include "../EntityPosition.h"
#include "../FoodServices.h"
#include "../GoalWorkRow.h"
#include "../InventoryMass.h"
#include "../KeptPlaces.h"
#include "../LoosePileIndex.h"
#include "../Ownership.h"
#include "../PointText.h"
#include "../StoreOrDrop.h"
#include "../TakeApart.h"
#include "../UniqueItems.h"
#include "../WhereItGoes.h"
#include "../WorkPriorities.h"
#include "../WorkServices.h"
#include "../WorkingStation.h"
#include "../components/Action.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/Colonist.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/LaidByPack.h"
#include "../components/Memory.h"
#include "../components/Movement.h"
#include "../components/Needs.h"
#include "../components/Owner.h"
#include "../components/Packaged.h"
#include "../components/PlayerControlled.h"
#include "../components/LowMood.h"
#include "../components/PlayerOrder.h"
#include "../components/ResourceStack.h"
#include "../components/Skills.h"
#include "../components/SourceReachMemo.h"
#include "../components/StorageConfiguration.h"
#include "../components/Structure.h"
#include "../components/StructureBlueprint.h"
#include "../components/Traits.h"
#include "../components/Location.h"
#include "../components/Transform.h"
#include "../components/UniqueItem.h"
#include "../components/WorkQueue.h"

#include <assets/AssetRegistry.h>
#include <assets/MemoryConfig.h>
#include <assets/PriorityConfig.h>
#include <assets/RecipeDef.h>
#include <assets/RecipeRegistry.h>
#include <assets/WorkRows.h>

#include <cedar/utils/Log.h>

#include <algorithm>
#include <functional>
#include <array>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <span>
#include <tuple>

namespace ecs {

	namespace {

		/// An orderRank no idle row reaches (addIdleOptions).
		constexpr uint8_t kAboveIdleRows = std::numeric_limits<uint8_t>::max();

		/// `option` reads as `text` (AIDecisionSystem::WorkChains::Text).
		template <typename Text>
		void readAs(EvaluatedOption& option, const Text& text) {
			option.reason = text.text;
			option.wholeReason = text.whole;
		}

		[[nodiscard]] std::optional<GoalType> goalTypeOf(assets::WorkGoal goal) {
			switch (goal) {
				case assets::WorkGoal::Haul:
					return GoalType::Haul;
				case assets::WorkGoal::Harvest:
					return GoalType::Harvest;
				case assets::WorkGoal::Craft:
					return GoalType::Craft;
				case assets::WorkGoal::Build:
					return GoalType::Build;
				case assets::WorkGoal::Deconstruct:
					return GoalType::Deconstruct;
				case assets::WorkGoal::PlacePackaged:
					return GoalType::PlacePackaged;
				case assets::WorkGoal::Marked:
					return GoalType::Marked;
				case assets::WorkGoal::Till:
					return GoalType::Till;
				case assets::WorkGoal::Seed:
					return GoalType::Seed;
				case assets::WorkGoal::Sow:
					return GoalType::Sow;
				case assets::WorkGoal::Reap:
					return GoalType::Reap;
				case assets::WorkGoal::Root:
				case assets::WorkGoal::Care:
					break;
			}
			return std::nullopt;
		}

		/// The chain the cut `work` runs to leave its goods where they were cut: the one its entry gives for that, or its own
		/// when that ends by dropping them. None for a cut that has neither.
		[[nodiscard]] assets::EntryHandle<assets::ChainEntry>
		leavingChainOf(const assets::EntryLibrary& entries, const assets::WorkEntry& work) {
			if (work.chainWithoutHauling.has_value()) {
				return work.chainWithoutHauling->handle;
			}
			const std::vector<assets::ChainStep>& steps = entries.chains[work.chain.handle.index].steps;
			const auto*							  drop = !steps.empty() ? std::get_if<assets::DropStep>(&steps.back().step) : nullptr;
			return drop != nullptr && drop->toGround ? work.chain.handle : assets::EntryHandle<assets::ChainEntry>{};
		}

		/// A chain target's identity in a refusal (AIDecisionSystem::chainRefusals): a thing's memory key, a storage container's key
		/// and item, a creature or an entity, a builder spot's index, a place's spot.
		[[nodiscard]] RefusedTarget refusalKeyOf(const ChainTarget& target) {
			switch (target.kind()) {
				case ChainTarget::Kind::Thing:
				case ChainTarget::Kind::Mover:
				case ChainTarget::Kind::Entity:
				case ChainTarget::Kind::Strip:
					return {.identity = target.identity};
				case ChainTarget::Kind::StorageContainer:
					return {.identity = target.identity, .item = target.item};
				case ChainTarget::Kind::Place:
					if (target.claimKind == assets::ClaimKind::Slot) {
						return {.identity = target.identity};
					}
					break;
				case ChainTarget::Kind::None:
					break;
			}
			return {.identity = placeKey(target.position, 0)};
		}

		/// A refusal on a place other than a builder spot refuses the chain any place: places are drawn or picked afresh.
		[[nodiscard]] bool isAnyPlace(const ChainTarget& target) {
			return target.kind() == ChainTarget::Kind::Place && target.claimKind != assets::ClaimKind::Slot;
		}

		/// The most any of `trips` toward `root` for `item` is for: what a mark or a priority is spread over as they are ranked.
		template <typename Trip>
		[[nodiscard]] float mostWanted(std::span<const Trip> trips, uint64_t root, uint32_t item) {
			float most = 1.0F;
			for (const Trip& each : trips) {
				if (each.root == root && each.item == item) {
					most = std::max(most, each.trip.wanted);
				}
			}
			return most;
		}

		/// A slot claim, as a bit of assets::ClaimKind.
		constexpr auto kSlotClaim = static_cast<uint8_t>(1U << static_cast<unsigned>(assets::ClaimKind::Slot));

		/// A low-mood behavior's take on its drawn target, as its target's query sizes it: the amount of the first `do` with an
		/// amount after a `go to="target"` in its effect chain or a chain it runs or fetches with, and for a take to full,
		/// what it fills.
		struct TakeOnTarget {
			std::optional<assets::StepAmount> amountOnTarget;
			std::optional<assets::StepFill>	  fill;
		};
		bool readTakeOnTarget(
			const assets::EntryLibrary& library, assets::EntryHandle<assets::ChainEntry> handle, std::size_t depth, TakeOnTarget& read
		) {
			const assets::ChainEntry& chain = library.chains[handle.index];
			for (std::size_t index = 0; index < chain.steps.size(); ++index) {
				const assets::ChainStep& step = chain.steps[index];
				const auto*				 go = std::get_if<assets::GoStep>(&step.step);
				const auto* acting = index + 1 < chain.steps.size() ? std::get_if<assets::DoStep>(&chain.steps[index + 1].step) : nullptr;
				if (go != nullptr && go->to == assets::StepTarget::Target && acting != nullptr && !acting->on && acting->amount) {
					read.amountOnTarget = acting->amount;
					if (acting->amount == assets::StepAmount::Full) {
						read.fill = assets::fillAfter(library, chain, index + 1);
					}
					return true;
				}
				const assets::EntryHandle<assets::ChainEntry> nested = assets::nestedChain(step);
				if (nested.valid() && depth + 1 < ChainProgress::kMaxDepth && readTakeOnTarget(library, nested, depth + 1, read)) {
					return true;
				}
			}
			return false;
		}
		[[nodiscard]] TakeOnTarget takeOnTarget(const assets::EntryLibrary& library, assets::EntryHandle<assets::ChainEntry> effect) {
			TakeOnTarget read;
			readTakeOnTarget(library, effect, 0, read);
			return read;
		}

		/// The claim kinds the steps acting on the option's target `which` name: the `do` after a `go to` it with no `on`,
		/// or a `do on` it, in the chain and the chains it runs; for the source, a slot any `do` names too.
		[[nodiscard]] uint8_t claimsOn(
			const assets::EntryLibrary& library, assets::EntryHandle<assets::ChainEntry> chain, assets::StepTarget which, uint8_t depth
		) {
			uint8_t claims = 0;
			if (!chain.valid() || depth >= ChainProgress::kMaxDepth) {
				return claims;
			}
			const std::vector<assets::ChainStep>& steps = library.chains[chain.index].steps;
			for (std::size_t index = 0; index < steps.size(); ++index) {
				const assets::ChainStep& step = steps[index];
				if (const auto* go = std::get_if<assets::GoStep>(&step.step); go != nullptr && go->to == which) {
					const auto* next = index + 1 < steps.size() ? std::get_if<assets::DoStep>(&steps[index + 1].step) : nullptr;
					claims |= next != nullptr && !next->on ? next->claims : uint8_t{0};
				} else if (const auto* doStep = std::get_if<assets::DoStep>(&step.step)) {
					// A slot is numbered by the option's source (a builder spot), whatever the step acts on.
					claims |= doStep->on == which ? doStep->claims : which == assets::StepTarget::Source ? doStep->claims & kSlotClaim : uint8_t{0};
				} else if (const auto* have = std::get_if<assets::HaveStep>(&step.step)) {
					claims |= claimsOn(library, have->fetch.handle, which, static_cast<uint8_t>(depth + 1));
				} else if (const auto* run = std::get_if<assets::RunStep>(&step.step)) {
					claims |= claimsOn(library, run->chain.handle, which, static_cast<uint8_t>(depth + 1));
				}
			}
			return claims;
		}

		/// A `go` of the chain, or of a chain it runs or fetches with, walks to the option's target `which`.
		[[nodiscard]] bool walksTo(
			const assets::EntryLibrary& library, assets::EntryHandle<assets::ChainEntry> chain, assets::StepTarget which, uint8_t depth
		) {
			if (!chain.valid() || depth >= ChainProgress::kMaxDepth) {
				return false;
			}
			return std::ranges::any_of(library.chains[chain.index].steps, [&](const assets::ChainStep& step) {
				if (const auto* go = std::get_if<assets::GoStep>(&step.step)) {
					return go->to == which;
				}
				if (const auto* have = std::get_if<assets::HaveStep>(&step.step)) {
					return walksTo(library, have->fetch.handle, which, static_cast<uint8_t>(depth + 1));
				}
				const auto* run = std::get_if<assets::RunStep>(&step.step);
				return run != nullptr && walksTo(library, run->chain.handle, which, static_cast<uint8_t>(depth + 1));
			});
		}

		/// Whether the action `action` (any member of a group) writes an effect row of kind `Effect`.
		template <typename Effect>
		[[nodiscard]] bool performs(const assets::EntryLibrary& library, assets::EntryHandle<assets::ActionEntry> action) {
			const assets::ActionEntry& entry = library.actions[action.index];
			if (entry.group) {
				return std::ranges::any_of(entry.members, [&](const auto& member) { return performs<Effect>(library, member.handle); });
			}
			return std::ranges::any_of(entry.effects, [](const assets::EffectRow& row) { return std::holds_alternative<Effect>(row); });
		}

		/// The action `action` works on harvestables (`on="harvestable"`), every member of a group included: it cuts.
		[[nodiscard]] bool worksOnHarvestables(const assets::EntryLibrary& library, assets::EntryHandle<assets::ActionEntry> action) {
			const assets::ActionEntry& entry = library.actions[action.index];
			if (entry.group) {
				return !entry.members.empty() &&
					   std::ranges::all_of(entry.members, [&](const auto& member) { return worksOnHarvestables(library, member.handle); });
			}
			return entry.on.has_value() && entry.on->kind == assets::ActionTarget::Kind::Capability &&
				   entry.on->capability == assets::CapabilityType::Harvestable;
		}

		/// A `do` of the chain, or of a chain it runs or fetches with, is one `matches` accepts.
		template <typename Matches>
		[[nodiscard]] bool anyDoStep(
			const assets::EntryLibrary& library, assets::EntryHandle<assets::ChainEntry> chain, uint8_t depth, const Matches& matches
		) {
			if (!chain.valid() || depth >= ChainProgress::kMaxDepth) {
				return false;
			}
			return std::ranges::any_of(library.chains[chain.index].steps, [&](const assets::ChainStep& step) {
				if (const auto* doStep = std::get_if<assets::DoStep>(&step.step)) {
					return matches(*doStep);
				}
				if (const auto* have = std::get_if<assets::HaveStep>(&step.step)) {
					return anyDoStep(library, have->fetch.handle, static_cast<uint8_t>(depth + 1), matches);
				}
				const auto* run = std::get_if<assets::RunStep>(&step.step);
				return run != nullptr && anyDoStep(library, run->chain.handle, static_cast<uint8_t>(depth + 1), matches);
			});
		}

		/// A `do` of the chain, or of a chain it runs or fetches with, performs an action that installs.
		[[nodiscard]] bool installsIn(const assets::EntryLibrary& library, assets::EntryHandle<assets::ChainEntry> chain) {
			return anyDoStep(library, chain, 0, [&](const assets::DoStep& step) { return performs<assets::InstallEffect>(library, step.action.handle); });
		}

		/// A `do` of the chain, or of a chain it runs or fetches with, names an inbound claim: it brings goods to its goal.
		[[nodiscard]] bool bringsGoodsIn(const assets::EntryLibrary& library, assets::EntryHandle<assets::ChainEntry> chain) {
			constexpr auto kInbound = static_cast<uint8_t>(1U << static_cast<unsigned>(assets::ClaimKind::Inbound));
			return anyDoStep(library, chain, 0, [](const assets::DoStep& step) { return (step.claims & kInbound) != 0; });
		}

		/// The first `<work>` row of a work entry's acting action; none for an entry whose acting action works nothing.
		[[nodiscard]] const assets::WorkEffect* workOf(const assets::EntryLibrary& library, assets::EntryHandle<assets::ActionEntry> acting) {
			if (!acting.valid()) {
				return nullptr;
			}
			for (const assets::EffectRow& row : library.actions[acting.index].effects) {
				if (const auto* works = std::get_if<assets::WorkEffect>(&row)) {
					return works;
				}
			}
			return nullptr;
		}

		/// The guards a `<work>` row starts under (ActionSystem::workMayStart).
		[[nodiscard]] WorkRow guardOf(const assets::WorkEffect& works) {
			return {.skill = works.rate, .down = works.direction == assets::WorkDirection::Down};
		}

		/// The query of the chain's first `go` may draw: a weighted pick, places drawn around, or a
		/// `go` inside another chain, which is not looked into.
		[[nodiscard]] bool firstQueryDraws(const assets::EntryLibrary& library, assets::EntryHandle<assets::ChainEntry> chain) {
			for (const assets::ChainStep& step : library.chains[chain.index].steps) {
				if (std::holds_alternative<assets::HaveStep>(step.step) || std::holds_alternative<assets::RunStep>(step.step)) {
					return true;
				}
				const auto* go = std::get_if<assets::GoStep>(&step.step);
				if (go == nullptr) {
					continue;
				}
				if (!go->query.has_value()) {
					return false;
				}
				const assets::QueryEntry& query = library.queries[go->query->handle.index];
				return query.pick == assets::QueryPick::Weighted || std::ranges::any_of(query.from, [](const assets::FromRow& row) {
						   return row.source == assets::CandidateSource::PlaceAround;
					   });
			}
			return false;
		}

		/// A goal's destination as a chain target: the entity work happens at or goods go to, at the goal's position (a
		/// region's mark's is a point inside its footprint); a place when the goal names no entity.
		[[nodiscard]] ChainTarget destinationOf(const GoalTask& goal) {
			ChainTarget target;
			target.identity =
				goal.destinationEntity != kInvalidEntity ? TargetIdentity{EntityKey{goal.destinationEntity}} : TargetIdentity{PointPlace{}};
			target.defNameId = goal.destinationDefNameId;
			target.position = goal.destinationPosition;
			target.goal = target.position;
			return target;
		}

		/// A place as a chain target.
		[[nodiscard]] ChainTarget placeAt(world::WorldPoint at) {
			ChainTarget target;
			target.identity = PointPlace{};
			target.position = at;
			target.goal = at;
			return target;
		}

		/// How many game hours the goods of `pile` have waited at `now`; 0 for no pile, or what the world put there.
		[[nodiscard]] double hoursWaited(const ResourceStack* pile, double now) {
			return pile != nullptr && pile->waitingSince.has_value() ? (now - *pile->waitingSince) / kSimulationSecondsPerGameHour : 0.0;
		}

		/// Two of a chain's targets are one: both unresolved, the same remembered thing or storage container and the same item of it, the same
		/// creature or entity, or a place within 0.5 m (ActionSystem::kSameSpotMeters) that is the same builder spot. A
		/// builder spot that moved that far (a cut reshaped its floor) is another walk, to where it lies.
		[[nodiscard]] bool sameChainTarget(const ChainTarget& first, const ChainTarget& second) {
			if (!first.resolved() || !second.resolved()) {
				return first.resolved() == second.resolved();
			}
			if (first.kind() != second.kind()) {
				return false;
			}
			switch (first.kind()) {
				case ChainTarget::Kind::Mover:
				case ChainTarget::Kind::Entity:
				case ChainTarget::Kind::Strip:
					return first.identity == second.identity;
				case ChainTarget::Kind::Thing:
				case ChainTarget::Kind::StorageContainer:
					return first.identity == second.identity && first.item == second.item && first.uniqueItem == second.uniqueItem;
				case ChainTarget::Kind::Place: {
					const float apart = metersApart(first.position, second.position);
					if (first.claimKind != second.claimKind) {
						return false;
					}
					return first.claimKind == assets::ClaimKind::Slot
							   ? first.identity == second.identity && apart < ActionSystem::kSameSpotMeters
							   : apart <= ActionSystem::kSameSpotMeters;
				}
				case ChainTarget::Kind::None:
					break;
			}
			return true;
		}

		/// The running chain is at the option's first `go`, a step of its own chain, or at the acting `do` right after it.
		[[nodiscard]] bool atFirstGo(
			const assets::EntryLibrary&				library,
			const ChainProgress&					running,
			assets::EntryHandle<assets::ChainEntry> chain,
			const ActionSystem::ReachedStep&		reached
		) {
			if (running.depth != 1) {
				return false;
			}
			const std::vector<assets::ChainStep>& steps = library.chains[chain.index].steps;
			for (std::size_t index = 0; index < steps.size(); ++index) {
				if (std::get_if<assets::GoStep>(&steps[index].step) == reached.go) {
					const std::size_t step = running.frames[0].step;
					return step == index || (step == index + 1 && reached.acting != nullptr);
				}
			}
			return false;
		}

		/// The query of the `go` the running chain is at, or of the `go` before the acting `do` it is at; none otherwise.
		[[nodiscard]] std::optional<assets::EntryHandle<assets::QueryEntry>> walkedQuery(
			const assets::EntryLibrary& library, const ChainProgress& running
		) {
			const ChainFrame&					  frame = running.frame();
			const std::vector<assets::ChainStep>& steps = library.chains[frame.chain.index].steps;
			if (frame.step >= steps.size()) {
				return std::nullopt;
			}
			const auto* go = std::get_if<assets::GoStep>(&steps[frame.step].step);
			const auto* acting = std::get_if<assets::DoStep>(&steps[frame.step].step);
			if (acting != nullptr && !acting->on && frame.step > 0) {
				go = std::get_if<assets::GoStep>(&steps[frame.step - 1].step);
			}
			return go != nullptr && go->query.has_value() ? std::optional(go->query->handle) : std::nullopt;
		}

		/// A query's pick into `into`; with none, `option`'s status says why (Reserved, Regrowing, else NoSource).
		bool takeQueryPick(const queries::QueryResult& result, ChainTarget& into, EvaluatedOption& option) {
			if (const queries::QueryCandidate* pick = result.target()) {
				into = chainTargetOf(*pick);
				return true;
			}
			if (result.reserved.has_value()) {
				option.status = OptionStatus::Reserved;
				option.reservedBy = result.reservedBy;
				option.targetDefNameId = result.reserved->defNameId;
			} else if (result.outcome == queries::QueryOutcome::AllPassedOver && result.waitingOnReason == queries::PassOverReason::Regrowing) {
				option.status = OptionStatus::Regrowing;
			}
			if (result.waitingOn.has_value()) {
				option.targetDefNameId = result.waitingOn->defNameId;
			}
			return false;
		}

		/// A need's nearest-of round: every ranked survivor from `first` on that is a thing or a storage container, not `refused`, and as
		/// good as the pick apart from distance, which a route request may pick among. The route takes whichever it reaches first, so
		/// a nearer but worse source never races a better one; a better one it can't reach goes into reach memory instead.
		template <typename Refused>
		void keepNearestOf(const queries::QueryResult& result, std::size_t first, ChainOffer& offer, const Refused& refused) {
			offer.choices.clear();
			if (result.ranked.size() < first + 2 ||
				(offer.target.kind() != ChainTarget::Kind::Thing && offer.target.kind() != ChainTarget::Kind::StorageContainer)) {
				return;
			}
			constexpr float kSameScore = 1.0e-4F;
			const float		pickApartFromDistance = result.ranked[first].apartFromDistance;
			for (const queries::QueryCandidate& candidate : result.ranked.subspan(first)) {
				const PlaceKey* sourceKey = placeKeyOf(candidate.identity);
				if (sourceKey == nullptr || refused(candidate) ||
					std::abs(candidate.apartFromDistance - pickApartFromDistance) > kSameScore) {
					continue;
				}
				const bool fromSource = candidate.claimKind == assets::ClaimKind::SourceQuantity;
				offer.choices.push({
					.target = candidate.position,
					.goal = candidate.goal,
					.sourceKey = *sourceKey,
					.storageId = static_cast<uint64_t>(candidate.entity()),
					.itemDefNameId = fromSource || candidate.uniqueItem != kInvalidEntity ? candidate.item : 0U,
					.quantity = candidate.claimQuantity,
					.left = fromSource ? candidate.left : 0U,
					.uniqueItem = candidate.uniqueItem,
				});
			}
		}

		/// Between the ways of meeting one need (the kinds of recreation), the player's favorite scores as it would with
		/// nothing set, and each other one as much less as its priority is worth less, so a number picks the way and never
		/// puts the need ahead of one outside the table. A way the table doesn't list counts as on.
		void favorNeedKinds(const WorkPriorities& priorities, DecisionTrace& trace) {
			const auto offered = [](const EvaluatedOption& option) {
				return option.needSlot != kNoNeedSlot && option.status == OptionStatus::Available;
			};
			const auto pointsOf = [&](const EvaluatedOption& option) {
				return option.row.valid() ? workPriorityPoints(priorities.settings[option.row.index]) : 0.0F;
			};
			for (EvaluatedOption& option : trace.options) {
				if (!offered(option)) {
					continue;
				}
				const float points = pointsOf(option);
				float		most = points;
				for (const EvaluatedOption& other : trace.options) {
					if (offered(other) && other.needSlot == option.needSlot) {
						most = std::max(most, pointsOf(other));
					}
				}
				option.workPriorityBonus = points - most;
			}
		}

	} // namespace

	bool firstGoDrawsAPlace(const assets::EntryLibrary& library, assets::EntryHandle<assets::ChainEntry> chain) {
		const std::vector<assets::ChainStep>& steps = library.chains[chain.index].steps;
		const auto*							  go = steps.empty() ? nullptr : std::get_if<assets::GoStep>(&steps.front().step);
		if (go == nullptr || !go->query.has_value()) {
			return false;
		}
		return library.queries[go->query->handle.index].drawsOnlyAround();
	}

	bool chainMatches(const ChainOffer& offer, const Task& task) {
		const ChainProgress& progress = task.chain;
		if (!progress.active()) {
			return false;
		}
		// An order is identified by its target too, so a second order of the same entry on another spot replaces the first; so
		// is an episode, by the target its behavior drew, and a step of a change of clothes, by its garment and where it is.
		const bool targeted = offer.kind == ChainEntryKind::Order || offer.kind == ChainEntryKind::LowMood || offer.kind == ChainEntryKind::Change;
		const bool sameEntry = progress.entryKind == offer.kind && progress.frames[0].chain == offer.chain && progress.work == offer.work &&
							   progress.order == offer.order && progress.lowMood == offer.lowMood &&
							   progress.goal.uniqueItem == offer.goal.uniqueItem &&
							   (!targeted || sameChainTarget(progress.target, offer.target));
		// A need's chain walking to a remembered thing or storage container is another trip once its query picks another:
		// the one it walks to no longer survives (regrowing, held, gone), as its query asks it first.
		const auto keyed = [](const ChainTarget& target) {
			return target.kind() == ChainTarget::Kind::Thing || target.kind() == ChainTarget::Kind::StorageContainer;
		};
		// A packaged thing's spot is the player's exact pick: moved at all, the trip is another one (a turn alone is not).
		if (offer.exactDestination && progress.destination.position != offer.destination.position) {
			return false;
		}
		const bool needTargetMoved = offer.kind == ChainEntryKind::Need && !offer.onLaterLeg && keyed(offer.first) &&
									 keyed(progress.stepTarget) && !sameChainTarget(offer.first, progress.stepTarget);
		// A bush gives over several cuts, and a pile or a storage container may have more to give once he has taken what he
		// came for. Another take there is the trip's next leg, not the walk in.
		const bool takesOn = progress.goodsTaken && (offer.gatheringLeg == GatheringLeg::Cut || offer.gatheringLeg == GatheringLeg::Pile);
		// Goods left where they are cut are for whoever wants them, so cutting one plant is one trip whichever goal asks.
		const bool sameGoal = offer.leavesGoods || (progress.goal.goalId == offer.goal.goalId && sameChainTarget(progress.destination, offer.destination));
		if (sameEntry && !needTargetMoved && !takesOn && sameGoal && progress.goal.item == offer.goal.item &&
			sameChainTarget(progress.source, offer.source)) {
			return true;
		}
		return offer.carriesIn && progress.entryKind == ChainEntryKind::Work && progress.goodsTaken &&
			   progress.goal.rootGoalId == offer.goal.rootGoalId && progress.goal.item == offer.goal.item &&
			   sameChainTarget(progress.destination, offer.destination);
	}

	NeedMask needsSeenTo(const Task& task) {
		const bool meets = task.chain.active() && !task.chain.searches() && task.navState != NavState::CantFindWayTo;
		return meets ? task.chain.needs : NeedMask{0};
	}

	queries::QueryGoal queryGoalOf(
		World& world, const assets::AssetRegistry& registry, const construction::ConstructionWorld* topology, const GoalTask& goal, uint32_t item,
		bool refills
	) {
		const bool	alive = world.isAlive(goal.destinationEntity);
		const auto* structure = alive && !goal.builderSpots.empty() ? world.getComponent<Structure>(goal.destinationEntity) : nullptr;
		const auto* foundation = topology != nullptr && structure != nullptr ? topology->get(structure->graphId) : nullptr;
		queries::QueryGoal query{
			.goalId = goal.id,
			.destination = goal.destinationEntity,
			.destinationPosition = goal.destinationPosition,
			.item = item,
			.builderSpots = goal.builderSpots,
			.outline = foundation != nullptr ? &foundation->ring : nullptr,
			.outlineHoles = foundation != nullptr ? std::span<const world::PointRing>(foundation->holes) : std::span<const world::PointRing>{},
			.wallStands = goal.wallStands,
			.marked = goal.marked.has_value() ? std::optional<MarkTarget>(goal.marked->key) : std::nullopt,
			.markedClears = goal.marked.has_value() && goal.marked->region.has_value(),
			.nowhereToStand = GoalTaskRegistry::Get().nowhereToStand(goal.id),
		};
		const auto* config = alive ? world.getComponent<StorageConfiguration>(goal.destinationEntity) : nullptr;
		const auto* itemDef = registry.getDefinitionById(item);
		if (config != nullptr) {
			query.destinationRank = itemDef != nullptr ? destinationRank(config->getPriorityFor(itemDef->defName, itemDef->category), refills) : uint8_t{0};
		}
		if (const std::optional<fields::StripWork> work = stripWorkOf(goal.type); auto* strips = work ? world.tryGetSystem<StripSystem>() : nullptr) {
			query.strips = strips->stripsToChoose(goal.destinationEntity, *work);
			query.groundAsks = &strips->groundAsks();
		}
		return query;
	}

	namespace {
		/// What working a field costs its strips by: one with less ground open is charged as if the rest of a whole one took
		/// more like it.
		[[nodiscard]] queries::SupplyReading stripSupply(const World& world, float secondsPerMeter) {
			const auto* strips = world.tryGetSystem<StripSystem>();
			return {
				.secondsPerMeter = secondsPerMeter,
				.wanted = strips != nullptr ? static_cast<uint32_t>(std::ceil(strips->wholeStripSquareMeters())) : 1U,
			};
		}

		/// The strip he holds for the work `offer` is, which its query asks first; none for any other work or goal.
		[[nodiscard]] std::optional<fields::StripKey> heldStrip(const Task& task, const ChainOffer& offer) {
			const ChainProgress& running = task.chain;
			const auto*			 strip = std::get_if<fields::StripKey>(&running.source.identity);
			const bool			 isThisWork = running.active() && running.entryKind == ChainEntryKind::Work && running.work == offer.work &&
									  running.goal.goalId == offer.goal.goalId;
			return strip != nullptr && isThisWork ? std::optional(*strip) : std::nullopt;
		}

		/// The rows of what `store` holds, each `row` with its item: one for an item's shared units, one for each unit owned.
		template <typename PriorityOf>
		void appendRows(
			const World& world, const assets::AssetRegistry& registry, const Inventory& store, queries::KnownStorageContainer row,
			const PriorityOf& priorityOf, std::vector<queries::KnownStorageContainer>& rows
		) {
			const auto first = static_cast<std::ptrdiff_t>(rows.size());
			for (const ItemStack& stack : store.items) {
				const EntityID owner = stack.uniqueItem != kInvalidEntity ? ownerOf(world, stack.uniqueItem) : kInvalidEntity;
				const auto	   same = std::find_if(rows.begin() + first, rows.end(), [&](const queries::KnownStorageContainer& known) {
					return known.owner == kInvalidEntity && registry.getDefName(known.item) == stack.defName;
				});
				if (owner == kInvalidEntity && same != rows.end()) {
					same->quantity += stack.quantity;
					continue;
				}
				row.item = registry.getDefNameId(stack.defName);
				row.quantity = stack.quantity;
				row.uniqueItem = owner != kInvalidEntity ? stack.uniqueItem : kInvalidEntity;
				row.owner = owner;
				const auto* definition = registry.getDefinitionById(row.item);
				row.priority = definition != nullptr ? priorityOf(*definition) : uint8_t{0};
				rows.push_back(row);
			}
		}

		[[nodiscard]] uint64_t stampOf(std::span<const queries::KnownStorageContainer> rows) {
			uint64_t   stamp = 0xCBF29CE484222325ULL;
			const auto mix = [&stamp](uint64_t value) { stamp = (stamp ^ value) * 0x100000001B3ULL; };
			for (const queries::KnownStorageContainer& known : rows) {
				mix(static_cast<uint64_t>(known.storageContainer));
				mix((uint64_t{known.item} << 32) | known.quantity);
				mix(static_cast<uint64_t>(known.uniqueItem));
				mix(static_cast<uint64_t>(known.owner));
				mix((uint64_t{known.priority} << 2) | (known.packaged ? 1U : 0U) | (known.nowhereToStand ? 2U : 0U));
			}
			return stamp;
		}

		/// As listOwnPack lists them.
		uint64_t listPacks(
			const World& world, const assets::AssetRegistry& registry, std::span<const LaidByAt> packs, std::vector<queries::KnownStorageContainer>& rows
		) {
			rows.clear();
			uint64_t stamp = 0;
			for (const LaidByAt& laidBy : packs) {
				const auto* at = laidBy.where.has_value() && laidBy.where->place == ItemPlace::Pile ? world.getComponent<Location>(laidBy.where->holder) : nullptr;
				if (at == nullptr) {
					continue;
				}
				appendRows(
					world, registry, world.getComponent<LaidByPack>(laidBy.pack)->goods,
					{
						.storageContainer = laidBy.where->holder,
						.key = placeKey(at->point, registry.getDefNameId(world.getComponent<UniqueItem>(laidBy.pack)->defName)),
						.position = at->point,
					},
					[](const assets::AssetDefinition&) { return uint8_t{0}; }, rows
				);
				stamp = stamp * 31 + std::hash<world::WorldPoint>{}(at->point);
			}
			return rows.empty() ? 0 : stampOf(rows) ^ stamp;
		}
	} // namespace

	uint64_t listStorageContainers(
		World& world, const assets::AssetRegistry& registry, ColonyStorageKnowledge& knowledge, std::vector<queries::KnownStorageContainer>& containers
	) {
		containers.clear();
		for (auto [container, config, store, at, appearance] : world.view<StorageConfiguration, Inventory, Location, Appearance>()) {
			if (store.items.empty() || !knowledge.knows(world, registry, container)) {
				continue;
			}
			// One name lookup for the storage container, one for each kind of item it holds.
			appendRows(
				world, registry, store,
				{
					.storageContainer = container,
					.key = placeKey(at.point, registry.getDefNameId(appearance.defName)),
					.position = at.point,
					.packaged = world.hasComponent<Packaged>(container),
					.nowhereToStand = nowhereToStand(world, container),
				},
				[&config = config](const assets::AssetDefinition& item) { return static_cast<uint8_t>(config.getPriorityFor(item.defName, item.category)); },
				containers
			);
		}
		return stampOf(containers);
	}

	uint64_t listOwnPack(
		const World& world, const assets::AssetRegistry& registry, EntityID colonist, std::vector<queries::KnownStorageContainer>& rows
	) {
		return listPacks(world, registry, laidByPacks(world, colonist), rows);
	}

	uint64_t listGivenTools(
		const World& world, const assets::AssetRegistry& registry, EntityID colonist, std::vector<queries::KnownStorageContainer>& rows
	) {
		rows.clear();
		uint64_t stamp = 0;
		world.visitEach<Owner>([&](EntityID tool, const Owner& owner) {
			const auto*	   thing = owner.given && (colonist == kInvalidEntity || owner.colonist == colonist) ? world.getComponent<UniqueItem>(tool) : nullptr;
			const uint32_t item = thing != nullptr ? registry.getDefNameId(thing->defName) : 0U;
			if (item == 0 || registry.getToolType(item).empty() || itemIsTwoHand(registry, item)) {
				return true;
			}
			const EntityID holder = holderToTakeFrom(world, owner.colonist, tool);
			const auto*	   at = holder != kInvalidEntity ? world.getComponent<Location>(holder) : nullptr;
			if (at == nullptr) {
				return true;
			}
			const auto* look = world.getComponent<Appearance>(holder);
			rows.push_back({
				.storageContainer = holder,
				.key = placeKey(at->point, look != nullptr ? registry.getDefNameId(look->defName) : 0U),
				.position = at->point,
				.item = item,
				.quantity = 1,
				.uniqueItem = tool,
				.owner = owner.colonist,
			});
			stamp = stamp * 31 + std::hash<world::WorldPoint>{}(at->point);
			return true;
		});
		return rows.empty() ? 0 : stampOf(rows) ^ stamp;
	}

	bool AIDecisionSystem::storageContainersCurrent() {
		bool	   current = knownStorageContainersBuilt;
		const auto keep = [&current](uint64_t& kept, uint64_t now) {
			current = current && kept == now;
			kept = now;
		};
		StorageContainerListInputs& from = knownStorageContainersFrom;
		const auto*					placedItems = world->tryGetSystem<PlacedItemSystem>();
		keep(from.storage, storageRevision);
		keep(from.configurations, world->revisionOf<StorageConfiguration>());
		keep(from.inventories, world->revisionOf<Inventory>());
		keep(from.packaged, world->revisionOf<Packaged>());
		keep(from.placedItems, placedItems != nullptr ? placedItems->items().revision() : 0);
		keep(from.registry, m_registry.generation());
		keep(from.memoriesOfStorageContainers, Memory::storageChanges());
		keep(from.memories, world->revisionOf<Memory>());
		keep(from.members, world->revisionOf<ColonyMember>());
		keep(from.owners, world->revisionOf<Owner>());
		return current;
	}

	std::span<const queries::KnownStorageContainer> AIDecisionSystem::storageContainers(uint64_t& stamp) {
		if (!storageContainersCurrent()) {
			storageContainerKnowledge.invalidate();
			knownStorageContainersStamp = listStorageContainers(*world, m_registry, storageContainerKnowledge, knownStorageContainers);
			knownStorageContainersBuilt = true;
			storageAboveMinimumBuilt = false;
#ifdef DEVELOPMENT_BUILD
			++storageContainerListBuilds;
#endif
		}
		stamp = knownStorageContainersStamp;
		return knownStorageContainers;
	}

	std::span<const queries::KnownStorageContainer> AIDecisionSystem::storageContainersFor(uint64_t rootGoalId, uint64_t& stamp) {
		const std::span<const queries::KnownStorageContainer> known = storageContainers(stamp);
		if (!leavesMinimum(*world, rootGoalId)) {
			return known;
		}
		if (!storageAboveMinimumBuilt) {
			storageAboveMinimum.clear();
			uint64_t   mixed = stamp;
			const auto mix = [&mixed](uint64_t value) { mixed = (mixed ^ value) * 0x100000001B3ULL; };
			// The list runs container by container, so each one's categories are counted once.
			EntityID					  counted = kInvalidEntity;
			std::optional<CategoryTotals> totals;
			for (const queries::KnownStorageContainer& container : known) {
				if (container.owner != kInvalidEntity) {
					continue;
				}
				if (container.storageContainer != counted) {
					counted = container.storageContainer;
					totals.reset();
					// Pulls of its different items share these, so one that waits on another's asks again when they change, though
					// no item has more or less to spare by itself.
					mix(static_cast<uint64_t>(counted));
					for (const StorageLevel& kept : categoriesKept(*world, m_registry, counted, &totals)) {
						mix(static_cast<uint64_t>(kept.category));
						mix((uint64_t{kept.categoryHeld} << 32) | kept.categoryMinimum);
					}
				}
				const uint32_t spare =
					unitsAboveMinimum(*world, m_registry, container.storageContainer, container.item, container.quantity, {}, &totals);
				if (spare == 0) {
					continue;
				}
				storageAboveMinimum.push_back(container);
				storageAboveMinimum.back().quantity = spare;
				mix(static_cast<uint64_t>(container.storageContainer));
				mix((uint64_t{container.item} << 32) | storageAboveMinimum.back().quantity);
			}
			storageAboveMinimumStamp = mixed;
			storageAboveMinimumBuilt = true;
		}
		stamp = storageAboveMinimumStamp;
		return storageAboveMinimum;
	}

	void AIDecisionSystem::setChains(
		const assets::EntryLibrary&		 entries,
		queries::QueryEvaluator&		 queries,
		const conditions::RowConditions& conditions
	) {
		// Conditions of another library would offer rows with a `when` always, or ask the wrong ones.
		if (!conditions.compiledFrom(entries)) {
			LOG_ERROR(Engine, "[AI] The row conditions were not compiled from the behavior library they are wired with");
			std::abort();
		}
		library = &entries;
		evaluator = &queries;
		rowConditions = &conditions;
		creatureChains.clear();
		chainedNeedIds.clear();
		chainNeedSlots.wire(entries.needIds);
		// Refusals, warnings, and widened rounds name chains and queries by their index in the library being replaced.
		chainRefusals.clear();
		warnedFinishedUnmet.clear();
		if (world != nullptr) {
			for (auto [entity, memo] : world->view<SourceReachMemo>()) {
				memo.queryRoundWidening.clear();
			}
			// The player's work table names its rows by index in the library being replaced too, so it goes.
			forgetWorkPriorities(*world);
			// So do a held order, an episode, and what the episodes taught. An episode cut here was interrupted: it rests him
			// for its behavior's cooldown, taken at its pick. His roll's clock, his mood's record, and his cooldown name no
			// entry, so they stay.
			std::vector<EntityID> held;
			for (auto [entity, order] : world->view<PlayerOrder>()) {
				held.push_back(entity);
			}
			for (const EntityID entity : held) {
				world->removeComponent<PlayerOrder>(entity);
			}
			held.clear();
			const double now = world->getSystem<TimeSystem>().simulationSeconds();
			for (auto [entity, episode] : world->view<LowMoodEpisode>()) {
				if (auto* tendencies = world->getComponent<MoodTendencies>(entity)) {
					tendencies->cooldownEndsAt = now + (static_cast<double>(episode.cooldownHours) * kSimulationSecondsPerGameHour);
				}
				held.push_back(entity);
			}
			for (const EntityID entity : held) {
				world->removeComponent<LowMoodEpisode>(entity);
			}
			for (auto [entity, tendencies] : world->view<MoodTendencies>()) {
				tendencies.affinities.clear();
				tendencies.lastRoll.clear();
				tendencies.lastPicked = {};
				tendencies.inARow = 0;
			}
		}
		rollsEpisodes = false;
		std::size_t mostNeedChains = 0;
		for (std::size_t creatureIndex = 0; creatureIndex < entries.creatures.size(); ++creatureIndex) {
			const assets::CreatureEntry& creature = entries.creatures[creatureIndex];
			CreatureChains				 chains;
			chains.name = creature.name;
			for (std::size_t needIndex = 0; needIndex < creature.needs.size(); ++needIndex) {
				const assets::CreatureNeed& need = creature.needs[needIndex];
				for (std::size_t rowIndex = 0; rowIndex < need.satisfiedBy.size(); ++rowIndex) {
					const assets::SatisfiedBy& row = need.satisfiedBy[rowIndex];
					if (!row.chain.has_value()) {
						continue;
					}
					const std::optional<uint32_t> condition = conditions.ofSatisfiedBy(creatureIndex, needIndex, rowIndex);
					assert(condition.has_value() == !row.when.empty() && "the row conditions compiled from this library");
					chains.needChains.push_back({
						.need = need.id,
						.chain = row.chain->handle,
						.label = need.label.c_str(),
						.condition = condition,
						.workRow = assets::needRowOf(entries, need.id, row.chain->handle),
					});
					if (std::ranges::find(chainedNeedIds, need.id) == chainedNeedIds.end()) {
						chainedNeedIds.push_back(need.id);
					}
				}
			}
			for (const assets::EntryHandle<assets::BehaviorEntry> behavior : creature.behaviors) {
				const assets::BehaviorEntry& entry = entries.behaviors[behavior.index];
				if (entry.lowMood) {
					const TakeOnTarget take = takeOnTarget(entries, entry.lowMood->effect.handle);
					chains.lowMood.push_back({
						.behavior = behavior,
						.claimsOnTarget = claimsOn(entries, entry.lowMood->effect.handle, assets::StepTarget::Target, 0),
						.amountOnTarget = take.amountOnTarget,
						.fill = take.fill,
					});
					rollsEpisodes = true;
				}
				if (entry.changeClothes) {
					chains.changeClothes = CreatureChains::ChangeClothes{
						.row = &*entry.changeClothes,
						.label = entry.label.empty() ? entry.id.c_str() : entry.label.c_str(),
					};
				}
				for (std::size_t rowIndex = 0; rowIndex < entry.idle.size(); ++rowIndex) {
					const assets::IdleRow&		  row = entry.idle[rowIndex];
					const std::optional<uint32_t> condition = conditions.ofIdle(behavior.index, rowIndex);
					assert(condition.has_value() == !row.when.empty() && "the row conditions compiled from this library");
					chains.idleChains.push_back({
						.chain = row.chain.handle,
						.label = entry.label.empty() ? entry.id.c_str() : entry.label.c_str(),
						.condition = condition,
						.row = &row,
						.deferred = firstQueryDraws(entries, row.chain.handle) || row.about.has_value(),
						.drawsPlace = firstGoDrawsAPlace(entries, row.chain.handle),
					});
				}
			}
			mostNeedChains = std::max(mostNeedChains, chains.needChains.size());
			creatureChains.push_back(std::move(chains));
		}
		namedChains.reserve(mostNeedChains);
		workChains.clear();
		carryIn = {};
		gathersAny = false;
		for (const assets::WorkEntry& work : entries.work) {
			const WorkChains::Text label = !work.label.empty() ? WorkChains::Text{work.label.c_str(), true}
															   : WorkChains::Text{entries.workRows[work.category.handle.index].label.c_str(), false};
			const std::optional<ActingStep> acting = actingStepOf(entries, work.chain.handle);
			const assets::ActionEntry*		actingEntry = acting.has_value() ? &entries.actions[acting->action.index] : nullptr;
			const assets::WorkEffect*		works = acting.has_value() ? workOf(entries, acting->action) : nullptr;
			const assets::QueryEntry* source = work.source.has_value() ? &entries.queries[work.source->handle.index] : nullptr;
			const bool						weighsTrip =
				source != nullptr && std::ranges::any_of(source->rows, [](const assets::FactRow& row) {
										return row.kind == assets::FactRowKind::Weigh &&
											   (row.fact.fact == queries::fact::kDestinationDistance || row.fact.fact == queries::fact::kTripSeconds);
									});
			const bool takes = acting.has_value() && acting->on == assets::StepTarget::Source && performs<assets::TakeEffect>(entries, acting->action);
			const bool cuts = takes && worksOnHarvestables(entries, acting->action);
			// A source query reading storage containers beside piles may pick either, so it counts as a withdraw.
			const bool withdraws = source != nullptr && std::ranges::any_of(source->from, [](const assets::FromRow& row) {
									   return row.source == assets::CandidateSource::StorageContainer;
								   });
			// The leg of a gathering an entry with `gathers` makes, by its chain's shape: what it acts on first.
			std::optional<GatheringLeg> leg;
			if (work.gathers) {
				leg = work.sourceCarried ? std::optional(GatheringLeg::CarryIn)
					  : cuts			 ? std::optional(GatheringLeg::Cut)
					  : takes			 ? std::optional(GatheringLeg::Pile)
										 : std::nullopt;
			}
			gathersAny = gathersAny || leg.has_value();
			if (leg == GatheringLeg::CarryIn) {
				carryIn = {static_cast<uint32_t>(workChains.size())};
			}
			// Each status's text falls back as WorkChains::Texts says, a `<text>` row's over the entry's.
			const auto given = [](const std::string& text, WorkChains::Text otherwise) {
				return text.empty() ? otherwise : WorkChains::Text{text.c_str(), true};
			};
			const auto textsFor = [&](const assets::WorkRootText* row) {
				WorkChains::Texts texts;
				texts.label = row != nullptr ? given(row->label, label) : label;
				texts.noRoom = given(work.noRoom, texts.label);
				if (row != nullptr) {
					texts.noRoom = given(row->noRoom, texts.noRoom);
				}
				texts.noRoomForCut = given(work.noRoomForCut, texts.noRoom);
				texts.noContainerRoomForCut = given(work.noContainerRoomForCut, texts.noRoom);
				texts.regrowing = given(work.regrowing, texts.label);
				return texts;
			};
			std::array<WorkChains::Texts, assets::kWorkRootKinds + 1> texts;
			for (std::size_t kind = 0; kind < assets::kWorkRootKinds; ++kind) {
				const auto row = std::ranges::find(work.rootTexts, static_cast<assets::WorkRoot>(kind), &assets::WorkRootText::root);
				texts[kind] = textsFor(row != work.rootTexts.end() ? &*row : nullptr);
			}
			texts[assets::kWorkRootKinds] = textsFor(nullptr);
			workChains.push_back({
				.goalType = goalTypeOf(work.goal),
				.claimsOnSource = claimsOn(entries, work.chain.handle, assets::StepTarget::Source, 0),
				.walksToDestination = walksTo(entries, work.chain.handle, assets::StepTarget::Destination, 0),
				.claimsOnTarget = claimsOn(entries, work.chain.handle, assets::StepTarget::Target, 0),
				.holdsDestinationSlot = (claimsOn(entries, work.chain.handle, assets::StepTarget::Destination, 0) & kSlotClaim) != 0 && works == nullptr,
				.crafts = acting.has_value() && performs<assets::CraftEffect>(entries, acting->action),
				.installs = installsIn(entries, work.chain.handle),
				.acting = acting.has_value() ? acting->action : assets::EntryHandle<assets::ActionEntry>{},
				.actingOn = acting.has_value() ? acting->on : std::nullopt,
				.skill = scoredSkillOf(entries, work),
				.cutsSource = cuts,
				.fetches = takes && !cuts,
				.carriesOff = takes && !cuts && work.goal == assets::WorkGoal::Marked,
				.takeSeconds = takes && actingEntry->duration == assets::ActionDuration::Seconds ? actingEntry->seconds : 0.0F,
				.cutSkill = takes && actingEntry->duration == assets::ActionDuration::FromDurability ? &actingEntry->skill : nullptr,
				// Nothing is brought back from a strip.
				.ranksByTrip = weighsTrip && !assets::isWorkedInStrips(work.goal),
				.bringsGoods = bringsGoodsIn(entries, work.chain.handle),
				.gatheringLeg = leg,
				.withdraws = withdraws,
				.leaving = cuts ? leavingChainOf(entries, work) : assets::EntryHandle<assets::ChainEntry>{},
				.texts = texts,
				.carrying = given(work.carrying, label),
				.awaiting = given(work.awaiting, label),
				.unexplored = given(work.unexplored, label),
			});
		}
		offersChains = !workChains.empty() || !entries.orders.empty() || rollsEpisodes ||
					   std::ranges::any_of(creatureChains, [](const CreatureChains& chains) {
						   return !chains.needChains.empty() || !chains.idleChains.empty() || chains.changeClothes.has_value();
					   });
	}

	const AIDecisionSystem::CreatureChains* AIDecisionSystem::creatureOf(EntityID entity) const {
		const auto* appearance = world->getComponent<Appearance>(entity);
		if (appearance == nullptr) {
			return nullptr;
		}
		// By name: a creature's definition need not be registered with the asset registry to have its chains.
		for (const CreatureChains& chains : creatureChains) {
			if (chains.name == appearance->defName) {
				return &chains;
			}
		}
		return nullptr;
	}

	const WorkPriorities* AIDecisionSystem::prioritiesOf(EntityID entity) const {
		const auto* priorities = world->getComponent<WorkPriorities>(entity);
		return priorities != nullptr && !priorities->settings.empty() && isColonyMember(*world, entity) ? priorities : nullptr;
	}

	NeedMask AIDecisionSystem::chainedNeedsOf(EntityID entity, const NeedsComponent& needs) const {
		NeedMask chained = 0;
		for (const assets::NeedId need : chainedNeedIds) {
			// The need is the chains' to meet whether or not a row's condition holds now.
			if (const uint8_t slot = chainNeedSlots.slotOf(needs, need); slot != kNoNeedSlot) {
				chained = static_cast<NeedMask>(chained | slotBit(slot));
			}
		}
		return static_cast<NeedMask>(chained & ~forbiddenNeedsOf(entity, needs));
	}

	NeedMask AIDecisionSystem::forbiddenNeedsOf(EntityID entity, const NeedsComponent& needs) const {
		const WorkPriorities* priorities = prioritiesOf(entity);
		const CreatureChains* creature = priorities != nullptr ? creatureOf(entity) : nullptr;
		if (creature == nullptr) {
			return 0;
		}
		NeedMask allowed = 0;
		NeedMask forbidden = 0;
		for (const CreatureChains::NeedChain& row : creature->needChains) {
			if (const uint8_t slot = chainNeedSlots.slotOf(needs, row.need); slot != kNoNeedSlot) {
				NeedMask& needsOf = row.workRow.valid() && priorities->settings[row.workRow.index].forbidden ? forbidden : allowed;
				needsOf = static_cast<NeedMask>(needsOf | slotBit(slot));
			}
		}
		return static_cast<NeedMask>(forbidden & ~allowed);
	}

	void AIDecisionSystem::noteForbiddenNeeds(EntityID entity, const NeedsComponent& needs, DecisionTrace& trace) const {
		trace.needsOff = {.needs = forbiddenNeedsOf(entity, needs), .tableRevision = workPrioritiesRevision(*world)};
	}

	std::uint8_t* AIDecisionSystem::roundWideningOf(SourceReachMemo& memo, const Task& task) const {
		if (task.chain.needs == 0 || task.chain.idleRow != nullptr || !task.chain.active() || library == nullptr) {
			return nullptr;
		}
		// The route is the running `go`'s, the one the option's round was asked for (resolveChainTarget), nested in a `<run>`
		// or an unmet `<have>` included.
		const ChainFrame&			 frame = task.chain.frame();
		const assets::ChainEntry&	 chain = library->chains[frame.chain.index];
		const assets::GoStep* const go = frame.step < chain.steps.size() ? std::get_if<assets::GoStep>(&chain.steps[frame.step].step) : nullptr;
		return go != nullptr && go->query ? &memo.queryWideningOf(go->query->handle.index) : nullptr;
	}

	bool AIDecisionSystem::actsOn(EntityID entity, std::size_t slot) const {
		const auto* needs = world->getComponent<NeedsComponent>(entity);
		if (needs == nullptr || slot >= needs->all().size()) {
			return false;
		}
		const CreatureChains* creature = creatureOf(entity);
		return creature != nullptr && std::ranges::any_of(creature->needChains, [&](const CreatureChains::NeedChain& row) {
				   return chainNeedSlots.slotOf(*needs, row.need) == slot;
			   });
	}

	void AIDecisionSystem::addChainOptions(ChainDecision& decision, DecisionTrace& trace) {
		// A library that offers no chain costs the decision nothing.
		if (!offersChains || library == nullptr || evaluator == nullptr) {
			return;
		}
		decision.actions = world->tryGetSystem<ActionSystem>();
		if (decision.actions == nullptr) {
			return;
		}
		decision.now = world->getSystem<TimeSystem>().simulationSeconds();
		// Walking runs in real seconds and work in game seconds. One pinned where he stands (speed 0) weighs his walks as
		// anyone does.
		const auto* walker = world->getComponent<MovementTarget>(decision.entity);
		const float metersPerSecond = walker != nullptr && walker->speed > 0.0F ? walker->speed : MovementTarget{}.speed;
		decision.secondsPerMeter = kClockRate / metersPerSecond;
		decision.priorities = prioritiesOf(decision.entity);
		std::vector<LaidByAt> packs = laidByPacks(*world, decision.entity);
		decision.ownPackStamp = listPacks(*world, m_registry, packs, decision.ownPack);
		decision.givenToolsStamp = listGivenTools(*world, m_registry, decision.entity, decision.givenTools);
		// hasWayToPack, by the routes this decision keeps.
		std::erase_if(packs, [&](const LaidByAt& laidBy) {
			const std::optional<ChainTarget> target = targetOfItem(*world, m_registry, decision.entity, laidBy.pack, laidBy.where);
			return target.has_value() && !chainRouteEnd(decision, *target).has_value();
		});
		decision.dressed = withPacksOn(*world, decision.inventory, packs);
		const CreatureChains* creature = creatureOf(decision.entity);
		if (creature != nullptr) {
			addNeedOptions(decision, *creature, trace);
			addSearchOptions(decision, *creature, trace);
		}
		if (isColonyMember(*world, decision.entity)) {
			addLowMoodOption(decision, trace);
			addOrderOption(decision, trace);
			addWorkOptions(decision, trace);
		} else {
			if (world->hasComponent<PlayerOrder>(decision.entity)) {
				dropOrder(decision.entity, "he is no colony member");
			}
			if (world->hasComponent<LowMoodEpisode>(decision.entity)) {
				endEpisode(decision.entity, "he is no colony member");
			}
		}
		if (creature != nullptr) {
			addChangeOption(decision, *creature, trace);
			addIdleOptions(decision, *creature, trace);
		}
	}

	bool AIDecisionSystem::resolveDeferredChain(const ChainDecision& decision, EvaluatedOption& option) {
		if (option.chainOffer >= chainOffers.size() || !chainOffers[option.chainOffer].deferred) {
			return false;
		}
		ChainOffer& offer = chainOffers[option.chainOffer];
		offer.deferred = false;
		resolveChainTarget(decision, offer, option);
		settleChainOption(decision, offer, option);
		return true;
	}

	void AIDecisionSystem::settleChainOption(const ChainDecision& decision, const ChainOffer& offer, EvaluatedOption& option) {
		// Only a need's or an idle row's option has anything settled here.
		if (offer.kind != ChainEntryKind::Need && offer.kind != ChainEntryKind::Idle) {
			return;
		}
		const ChainTarget& first = offer.first;
		const bool		   takes = option.status == OptionStatus::Available && offer.takes;
		const auto*		   firstDef = first.kind() == ChainTarget::Kind::Thing ? m_registry.getDefinitionById(first.defNameId) : nullptr;
		const bool		   cuts = firstDef != nullptr && firstDef->capabilities.harvestable.has_value();

		// A take that is not a meal (a meal makes its room) lifts nothing without room for a cut's yield, and would come back
		// to the same source.
		if (takes && cuts && !offer.takesMealAmount &&
			pickupUnitsThatFit(decision.inventory, m_registry, m_registry.harvestYieldId(first.defNameId), carriedCargoMassKg(decision.inventory, m_registry)) == 0) {
			option.status = OptionStatus::NoRoom;
		}

		// A need's option says where what it uses comes from: the pack, a cut, a pile, or a storage container.
		if (offer.kind == ChainEntryKind::Need && option.status == OptionStatus::Available) {
			if (offer.eatsCarried) {
				option.fromWhere = "from inventory";
			} else if (takes) {
				option.fromWhere = first.kind() == ChainTarget::Kind::StorageContainer ? (world->hasComponent<StorageConfiguration>(first.entity()) ? "from storage" : "from the pack") : cuts ? "harvest" : "from a pile";
			}
		}

		// An idle row's own text for its status, when it gives one.
		if (offer.idleRow != nullptr) {
			const assets::IdleRow& row = *offer.idleRow;
			const std::string*	   text = nullptr;
			switch (option.status) {
				case OptionStatus::Available:
				case OptionStatus::Selected:
					text = &row.label;
					break;
				case OptionStatus::NoRoom:
					text = &row.noRoom;
					break;
				case OptionStatus::Reserved:
					text = &row.reserved;
					break;
				case OptionStatus::Regrowing:
					text = &row.regrowing;
					break;
				case OptionStatus::NoSource:
					text = &row.noSource;
					break;
				case OptionStatus::NoRowApplies:
				case OptionStatus::Satisfied:
					break;
			}
			if (text != nullptr && !text->empty()) {
				option.reason = text->c_str();
				option.wholeReason = true;
			}
		}
	}

	bool AIDecisionSystem::chainRefused(EntityID entity, const ChainOffer& offer, const ChainTarget& first) const {
		return chainRefused(entity, offer.chain, offer.goal.goalId, first);
	}

	bool
	AIDecisionSystem::chainRefused(EntityID entity, assets::EntryHandle<assets::ChainEntry> chain, uint64_t goalId, const ChainTarget& first) const {
		// Refusals past their time went at the start of this update, so every one left still holds.
		const RefusedTarget target = refusalKeyOf(first);
		return std::ranges::any_of(chainRefusals, [&](const ChainRefusal& refusal) {
			return refusal.creature == entity && refusal.chain == chain.index && refusal.goalId == goalId &&
				   refusal.kind == first.kind() && (isAnyPlace(first) || refusal.target == target);
		});
	}

	bool AIDecisionSystem::toolRefused(EntityID entity, assets::EntryHandle<assets::ChainEntry> fetch, const ChainTarget& tool) const {
		const RefusedTarget target = refusalKeyOf(tool);
		return std::ranges::any_of(chainRefusals, [&](const ChainRefusal& refusal) {
			const assets::HaveStep* step = assets::toolStepOf(*library, {refusal.chain});
			return step != nullptr && step->fetch.handle == fetch && refusal.creature == entity && refusal.kind == tool.kind() &&
				   refusal.target == target;
		});
	}

	void AIDecisionSystem::fileChainOffer(ChainOffer&& offer, EvaluatedOption& option, uint64_t stableKey) {
		const auto index = static_cast<uint16_t>(chainOffers.size());
		option.chainOffer = index;
		option.chain = offer.chain;
		// The offer's index keeps two chain options apart; a need option tied with one ranks by its need (higherPriority).
		option.tiebreakId = (stableKey << 16) | index;
		chainOffers.push_back(std::move(offer));
	}

	void AIDecisionSystem::offerChain(
		const ChainDecision& decision, ChainOffer&& offer, EvaluatedOption option, uint64_t stableKey, DecisionTrace& trace
	) {
		fileChainOffer(std::move(offer), option, stableKey);
		if (chainOffers.back().deferred) {
			option.status = OptionStatus::Available;
		} else {
			resolveChainTarget(decision, chainOffers.back(), option);
		}
		settleChainOption(decision, chainOffers.back(), option);
		trace.options.push_back(option);
	}

	float AIDecisionSystem::rowSeekLevel(const WorkPriorities* priorities, const CreatureChains::NeedChain& row, const Need& need) {
		return priorities != nullptr && row.workRow.valid() ? seekLevelOf(need, priorities->settings[row.workRow.index]) : need.seekThreshold;
	}

	uint8_t AIDecisionSystem::rungOf(const Need& need) const {
		if (need.isCritical()) {
			return m_rungs.criticalNeed;
		}
		return need.isUrgent() ? m_rungs.urgentNeed : m_rungs.ordinaryNeed;
	}

	void AIDecisionSystem::addNeedOptions(
		const ChainDecision& decision, const CreatureChains& creature, DecisionTrace& trace, const ChainProgress* arriving
	) {
		// One option per chain the creature's seeking needs name through rows that apply, serving every one of them.
		const conditions::ConditionContext asked{.world = *world, .colonist = decision.entity};
		// Each row's need in the deciding colonist's list, and the level he goes by the row below; a need the colonist lacks
		// offers nothing.
		// A sleeper goes by no level above the need's own: his number for a need is no reason to wake him, and the need, on
		// offer, would outscore one that is.
		const auto* action = world->getComponent<Action>(decision.entity);
		const bool	asleep = action != nullptr && action->asleep();
		needChainSlots.clear();
		needChainLevels.clear();
		for (const CreatureChains::NeedChain& row : creature.needChains) {
			const uint8_t slot = chainNeedSlots.slotOf(decision.needs, row.need);
			needChainSlots.push_back(slot);
			float level = slot != kNoNeedSlot ? rowSeekLevel(decision.priorities, row, decision.needs.at(slot)) : 0.0F;
			if (asleep && slot != kNoNeedSlot) {
				level = std::min(level, decision.needs.at(slot).seekThreshold);
			}
			needChainLevels.push_back(level);
		}
		namedChains.clear();
		NeedMask seekingNeeds = 0;
		NeedMask offeredNeeds = 0;
		for (std::size_t index = 0; index < creature.needChains.size(); ++index) {
			const CreatureChains::NeedChain& row = creature.needChains[index];
			const uint8_t					 slot = needChainSlots[index];
			if (slot == kNoNeedSlot || decision.needs.at(slot).value >= needChainLevels[index]) {
				continue;
			}
			seekingNeeds = static_cast<NeedMask>(seekingNeeds | slotBit(slot));
			if (row.condition.has_value() && !rowConditions->holds(*row.condition, asked)) {
				continue;
			}
			offeredNeeds = static_cast<NeedMask>(offeredNeeds | slotBit(slot));
			const auto existing = std::ranges::find(namedChains, row.chain, &NamedChain::chain);
			if (existing != namedChains.end()) {
				existing->needs = static_cast<NeedMask>(existing->needs | slotBit(slot));
			} else {
				namedChains.push_back({.chain = row.chain, .needs = slotBit(slot)});
			}
		}
		for (const NamedChain& served : namedChains) {
			if (arriving != nullptr && served.chain != arriving->frames[0].chain && (served.needs & arriving->needs) == 0) {
				continue;
			}
			// On the rung of the most pressing need it serves, and shown by the need that set that rung: a critical need
			// before an urgent one, an urgent one before any other, the earliest in the creature's list within that (as two
			// tied need options rank).
			const Need* shown = nullptr;
			std::size_t shownSlot = 0;
			const char* label = "";
			float		level = 0.0F;
			assets::EntryHandle<assets::WorkRow> workRow;
			// A need served has a row that applies, so its other rows naming the chain change nothing here.
			for (std::size_t index = 0; index < creature.needChains.size(); ++index) {
				const CreatureChains::NeedChain& row = creature.needChains[index];
				const uint8_t					 slot = needChainSlots[index];
				if (slot == kNoNeedSlot || (served.needs & slotBit(slot)) == 0 || row.chain != served.chain) {
					continue;
				}
				const Need& need = decision.needs.at(slot);
				const bool	presses =
					 shown == nullptr || need.level() > shown->level() || (need.level() == shown->level() && slot < shownSlot);
				if (presses) {
					shown = &need;
					shownSlot = slot;
					label = row.label;
					level = needChainLevels[index];
					workRow = row.workRow;
				}
			}
			EvaluatedOption option;
			option.needSlot = static_cast<uint8_t>(shownSlot);
			option.needValue = shown->value;
			option.threshold = level;
			option.critical = shown->isCritical();
			option.tier = rungOf(*shown);
			option.needsServed = static_cast<uint8_t>(std::popcount(served.needs));
			option.reason = label;
			option.row = workRow;
			offerChain(decision, {.chain = served.chain, .kind = ChainEntryKind::Need, .needs = served.needs}, option, served.chain.index, trace);
		}
		if (decision.priorities != nullptr) {
			favorNeedKinds(*decision.priorities, trace);
		}
		// A seeking need no row of which applies offers nothing; its trace row says so, so it is not a need silently
		// left unmet. A met need has a satisfied row on the idle rung, asking no query.
		auto unmet = static_cast<NeedMask>(seekingNeeds & ~offeredNeeds);
		NeedMask shown = 0;
		for (std::size_t index = 0; index < creature.needChains.size(); ++index) {
			const CreatureChains::NeedChain& row = creature.needChains[index];
			const uint8_t					 slot = needChainSlots[index];
			if (slot == kNoNeedSlot || (shown & slotBit(slot)) != 0) {
				continue;
			}
			const bool met = (seekingNeeds & slotBit(slot)) == 0;
			if (!met && (unmet & slotBit(slot)) == 0) {
				continue;
			}
			shown = static_cast<NeedMask>(shown | slotBit(slot));
			const Need&		need = decision.needs.at(slot);
			EvaluatedOption option;
			option.needSlot = slot;
			option.needValue = need.value;
			option.threshold = 0.0F;
			for (std::size_t other = index; other < creature.needChains.size(); ++other) {
				if (needChainSlots[other] == slot) {
					option.threshold = std::max(option.threshold, needChainLevels[other]);
				}
			}
			option.reason = row.label;
			if (met) {
				option.tier = m_rungs.idle;
				option.status = OptionStatus::Satisfied;
			} else {
				option.critical = need.isCritical();
				option.tier = rungOf(need);
				option.needsServed = 1;
				option.status = OptionStatus::NoRowApplies;
			}
			trace.options.push_back(option);
		}
	}

	void AIDecisionSystem::addSearchOptions(const ChainDecision& decision, const CreatureChains& creature, DecisionTrace& trace) {
		// A source he knows of but can't use now, held by another, regrowing, or just refused him, is not one to look for.
		NeedMask known = 0;
		NeedMask unknown = 0;
		for (const EvaluatedOption& option : trace.options) {
			const ChainOffer* offer = option.chainOffer < chainOffers.size() ? &chainOffers[option.chainOffer] : nullptr;
			const bool		  none = (option.status == OptionStatus::NoSource || option.status == OptionStatus::NoRowApplies) &&
							  (offer == nullptr || !offer->refused);
			NeedMask& into = none ? unknown : known;
			into = static_cast<NeedMask>(into | (offer != nullptr ? offer->needs : slotBit(option.needSlot)));
		}
		unknown = static_cast<NeedMask>(unknown & ~known);
		const Task& task = decision.currentTask;
		const auto	urgentServed = static_cast<NeedMask>(needsSeenTo(task) & task.urgentNeedsAtDecision);
		const bool	givenUp = decisionClock.now() < task.searchAgainAt;
		for (std::size_t row = 0; row < creature.idleChains.size(); ++row) {
			NeedMask	missing = 0;
			const Need* pressing = nullptr;
			for (const assets::NeedId need : creature.idleChains[row].row->searchesFor) {
				const uint8_t slot = chainNeedSlots.slotOf(decision.needs, need);
				if (slot == kNoNeedSlot || (unknown & slotBit(slot)) == 0 || !decision.needs.at(slot).isUrgent()) {
					continue;
				}
				missing = static_cast<NeedMask>(missing | slotBit(slot));
				if (pressing == nullptr || decision.needs.at(slot).level() > pressing->level()) {
					pressing = &decision.needs.at(slot);
				}
			}
			trace.needsWithNoSource = static_cast<NeedMask>(trace.needsWithNoSource | missing);
			if (pressing != nullptr && !givenUp && (urgentServed & ~missing) == 0) {
				offerIdleRow(decision, creature, row, rungOf(*pressing), missing, trace);
			}
		}
	}

	void AIDecisionSystem::addIdleOptions(const ChainDecision& decision, const CreatureChains& creature, DecisionTrace& trace) {
		for (std::size_t row = 0; row < creature.idleChains.size(); ++row) {
			if (creature.idleChains[row].row->searchesFor.empty()) {
				offerIdleRow(decision, creature, row, m_rungs.idle, 0, trace);
			}
		}
	}

	void AIDecisionSystem::offerIdleRow(
		const ChainDecision& decision, const CreatureChains& creature, std::size_t row, uint8_t tier, NeedMask searchedNeeds, DecisionTrace& trace
	) {
		// Ranked in the creature's order ahead of any score, so where its target lies never moves it among the options;
		// a target that may be drawn (`place="around"`) waits for the selection to reach it
		// (resolveDeferredChain), and any other is resolved now, so the row reads its status. A row whose condition does
		// not hold is not offered, and keeps its place in the order. With a nav system but no mesh yet nothing tells where
		// a drawn place is walkable, so a row walking to one is not offered; with no nav system every place is.
		const CreatureChains::IdleChain& idle = creature.idleChains[row];
		if (idle.condition.has_value() && !rowConditions->holds(*idle.condition, {.world = *world, .colonist = decision.entity})) {
			return;
		}
		if (idle.drawsPlace && m_navSystem != nullptr && !decision.haveMesh) {
			return;
		}
		// A search meets no need itself, so it counts none served and any option that does ranks first on its rung.
		EvaluatedOption option;
		option.tier = tier;
		option.orderRank = static_cast<uint8_t>(kAboveIdleRows - 1 - std::min<std::size_t>(row, kAboveIdleRows - 2));
		option.reason = idle.label;
		offerChain(
			decision,
			{.chain = idle.chain,
			 .kind = searchedNeeds != 0 ? ChainEntryKind::Need : ChainEntryKind::Idle,
			 .needs = searchedNeeds,
			 .deferred = idle.deferred,
			 .drawsPlace = idle.drawsPlace,
			 .idleRow = idle.row},
			option, idle.chain.index, trace
		);
	}

	AIDecisionSystem::StepOutlook
	AIDecisionSystem::outlookOnFetching(
		const ChainDecision& decision, const ClothesStep& step, const std::optional<ItemWhere>& where, bool last, ChainOffer& offer
	) {
		constexpr StepOutlook kOver{StepOutlook::Kind::Over};
		constexpr StepOutlook kNotNow{StepOutlook::Kind::NotNow};
		constexpr StepOutlook kOnItsWay{.kind = StepOutlook::Kind::NotNow, .onItsWay = true};
		const ChainProgress&  running = decision.currentTask.chain;
		const bool			  has = holdsItem(decision.inventory, step.item);
		// Once he has it, the running chain goes on from there, wherever it took it from.
		if (has && running.active() && running.entryKind == ChainEntryKind::Change && running.takenUniqueItem == step.item) {
			offer.target = running.target;
			return {StepOutlook::Kind::Offered};
		}
		if (!world->isAlive(step.item)) {
			return {.givenUp = "it is gone"};
		}
		const bool onAnother = where.has_value() && where->holder != decision.entity && world->hasComponent<Colonist>(where->holder);
		const std::optional<ClaimHolder> claimant = m_claims.useHolder(ClaimTarget::entity(step.item), {.colonist = decision.entity});
		const EntityID					 mover = onAnother ? where->holder : claimant.has_value() ? claimant->colonist : kInvalidEntity;
		const bool						 isMoving = isMovingThing(*world, mover, step.item);
		if (!mayTake(*world, decision.entity, step.item) || (onAnother && !isMoving)) {
			return {.givenUp = "it is somebody else's now"};
		}
		if ((where.has_value() && where->holder == decision.entity && where->place == ItemPlace::Worn) || (has && step.kind == ClothesStep::Kind::TakeBack)) {
			return kOver;
		}
		if (claimant.has_value() && !isMoving) {
			return kNotNow;
		}
		// One somebody carries is fetched, as any is, from where it will be.
		const std::optional<ItemWhere> rests =
			onAnother ? std::optional(ItemWhere{.holder = world->getComponent<Task>(mover)->chain.destination.entity(), .place = ItemPlace::Pack}) : where;
		const std::optional<ChainTarget> target = targetOfItem(*world, m_registry, decision.entity, step.item, rests);
		// On its way between two places, or to no storage container.
		if (!target.has_value()) {
			return isMoving ? kOnItsWay : kNotNow;
		}
		offer.target = *target;
		if (has) {
			return {StepOutlook::Kind::Offered};
		}
		if (itemIsTwoHand(m_registry, target->item)) {
			return {.givenUp = "it takes both hands to carry"};
		}
		if (!roomForTool(decision.inventory, m_registry, target->item)) {
			// For a garment something makes way (ActionSystem::makeRoomForGarment); what made way has to wait for the room.
			const bool makesWay = step.kind != ClothesStep::Kind::TakeBack && (thingToSetDown(*world, decision.entity) != kInvalidEntity ||
																			  slotToMakeWay(decision.inventory, m_registry).has_value());
			if (!makesWay) {
				return last ? StepOutlook{.givenUp = "there is no room for it on them"} : kNotNow;
			}
		}
		// Where his own things are he knows (startChainOption); a shared one he has to have seen, or the storage container it is in.
		const PlaceKey* key = placeKeyOf(target->identity);
		if (key != nullptr && ownerOf(*world, step.item) != decision.entity && decision.memory.getWorldEntity(*key) == nullptr) {
			return {.givenUp = "they don't know where it is"};
		}
		if (!chainRouteEnd(decision, *target).has_value()) {
			// What was laid by to sleep goes back on before anything else does, so it waits for a way.
			return step.laidBy || !knowsNoWay(decision, *target) ? kNotNow : StepOutlook{.givenUp = "there is no way to it"};
		}
		return isMoving ? kOnItsWay : StepOutlook{StepOutlook::Kind::Offered};
	}

	AIDecisionSystem::StepOutlook AIDecisionSystem::outlookOnPutAway(
		ChainDecision& decision, const ClothesStep& step, const assets::ChangeClothesRow& row, bool last, ChainOffer& offer
	) {
		const std::optional<ItemWhere> where = findItem(*world, step.item);
		if (where.has_value() && where->holder != decision.entity && world->hasComponent<Inventory>(where->holder)) {
			return {}; // it is in storage
		}
		const StepOutlook fetching = outlookOnFetching(decision, step, where, last, offer);
		if (fetching.kind != StepOutlook::Kind::Offered) {
			return fetching;
		}
		const auto placeOf = [this](EntityID container) {
			const auto*	at = world->getComponent<Location>(container);
			const auto*	appearance = world->getComponent<Appearance>(container);
			ChainTarget target;
			target.identity = EntityKey{container};
			target.defNameId = appearance != nullptr ? m_registry.getDefNameId(appearance->defName) : 0U;
			target.position = at->point;
			target.goal = at->point;
			return target;
		};
		// The best one waits for word of the way there, and nothing worse is taken in its place.
		EntityID   awaited = kInvalidEntity;
		const auto reaches = [&](EntityID container) {
			if (nowhereToStand(*world, container)) {
				return false;
			}
			const ChainTarget there = placeOf(container);
			const bool		  hasWay = chainRouteEnd(decision, there).has_value();
			awaited = hasWay || knowsNoWay(decision, there) ? kInvalidEntity : container;
			return hasWay || awaited != kInvalidEntity;
		};
		// The one he is walking to stays his pick while it takes it, or two at like distances would turn him back and forth.
		const ChainProgress& running = decision.currentTask.chain;
		const EntityID heading = running.active() && running.entryKind == ChainEntryKind::Change && running.target.uniqueItem == step.item
									 ? running.destination.entity()
									 : kInvalidEntity;
		const PutAwayPlace	 place = heading != kInvalidEntity && containerTakes(*world, heading, step.item) && reaches(heading)
										 ? PutAwayPlace{.kind = PutAwayPlace::Kind::Container, .container = heading}
										 : whereItGoes(*world, decision.entity, step.item, row.putAwayWithin, reaches);
		if (awaited != kInvalidEntity) {
			return {StepOutlook::Kind::NotNow};
		}
		if (place.kind == PutAwayPlace::Kind::Container) {
			offer.chain = row.putAway.handle;
			offer.destination = placeOf(place.container);
			offer.goal.uniqueItem = step.item;
			return {StepOutlook::Kind::Offered};
		}
		// No storage container for it any more. What lies beside him he takes back while there is room, and what he has is
		// settled once he has decided.
		if (holdsItem(decision.inventory, step.item)) {
			decision.garmentsToSettle.push_back(step.item);
			return {StepOutlook::Kind::NotNow};
		}
		offer.chain = row.takeBack.handle;
		return {place.kind == PutAwayPlace::Kind::OnThem ? StepOutlook::Kind::Offered : StepOutlook::Kind::Over};
	}

	bool AIDecisionSystem::settleGarments(const ChainDecision& decision, Inventory& inventory) {
		for (const EntityID item : decision.garmentsToSettle) {
			endClothesStep(*world, decision.entity, ClothesStep::Kind::PutAway, item);
			Goods garment = takeItem(inventory, item);
			if (ownerOf(*world, item) == decision.entity) {
				garment = inventory.stowToBelt(inventory.addItem(std::move(garment)));
			}
			ecs::storeOrDrop(*world, std::move(garment), decision.position, onDropResource, [this](EntityID container) { storageContainerChanged(container); });
		}
		return !decision.garmentsToSettle.empty();
	}

	std::optional<uint8_t> AIDecisionSystem::sleepRung(const ChainDecision& decision, const DecisionTrace& trace) const {
		const Task&			   task = decision.currentTask;
		std::optional<uint8_t> sleep = task.chain.active() && task.boundForSleep ? std::optional(task.rankedTier(m_rungs.idle)) : std::nullopt;
		for (const EvaluatedOption& option : trace.options) {
			if (isSleepOnOffer(decision, option)) {
				sleep = std::min(sleep.value_or(option.tier), option.tier);
			}
		}
		return sleep;
	}

	const EvaluatedOption* AIDecisionSystem::jobToDressFor(const ChainDecision& decision, DecisionTrace& trace, bool holdsOne) {
		const EvaluatedOption* selected = trace.getSelected();
		const ChainOffer*	   next = selected != nullptr ? &chainOffers[selected->chainOffer] : nullptr;
		if (next != nullptr && next->kind == ChainEntryKind::Work && (holdsOne || isPutDownForWork(decision.currentTask, *next))) {
			return selected;
		}
		if (next == nullptr || next->kind != ChainEntryKind::Change) {
			return nullptr;
		}
		const std::optional<uint8_t> sleep = sleepRung(decision, trace);
		if (!sleep.has_value() && !holdsOne) {
			return nullptr;
		}
		for (std::size_t at = 0; at < trace.options.size(); ++at) {
			const EvaluatedOption& option = trace.options[at];
			if (option.status == OptionStatus::Available && option.tier < sleep.value_or(m_rungs.idle) &&
				option.chainOffer < chainOffers.size() && chainOffers[option.chainOffer].kind == ChainEntryKind::Work && checkRow(decision, trace, at) == RowCheck::Takeable) {
				return &trace.options[at];
			}
		}
		return nullptr;
	}

	AIDecisionSystem::HeldJob AIDecisionSystem::heldBy(EntityID colonist, const EvaluatedOption& job) const {
		const ChainOffer& offer = chainOffers[job.chainOffer];
		const WorkChains& chains = workChains[offer.work.index];
		HeldJob			  held{.colonist = colonist, .claims = {}};
		const auto		  hold = [&](const Claim& claim) {
			   [[maybe_unused]] const bool fits = held.claims.claims.push(claim);
			   assert(fits && "a job's claims fit a task");
		};
		const auto holdTarget = [&](const ChainTarget& target, uint8_t kinds) {
			constexpr uint8_t kShare = 1U << static_cast<unsigned>(assets::ClaimKind::SourceQuantity);
			constexpr uint8_t kUse = 1U << static_cast<unsigned>(assets::ClaimKind::Use);
			const std::optional<ClaimTarget> on = target.resolved() ? target.claimedTarget() : std::nullopt;
			if ((kinds & (kShare | kUse)) == 0 || !on.has_value()) {
				return;
			}
			if (target.uniqueItem != kInvalidEntity) {
				hold(Claim::use(target.uniqueItem, target.item));
				return;
			}
			const auto holdPlace = [&](const auto& place) {
				hold((kinds & kShare) != 0 ? Claim::sourceQuantity(place, target.item, std::max(target.claimQuantity, 1U)) : Claim::use(place));
			};
			on->match(
				[&](const PlaceKey& place) { holdPlace(place); }, [&](EntityID entity) { holdPlace(entity); }, [](const GoalId&) {},
				[&](const AnimalKey& animal) { hold(Claim::use(animal)); }, [&](const fields::StripKey& strip) { hold(Claim::use(strip)); }
			);
		};
		// What he carries nobody can take.
		if (!offer.carriesIn) {
			holdTarget(offer.source, chains.claimsOnSource);
			holdTarget(offer.target, chains.claimsOnTarget);
		}
		const EntityID destination = offer.destination.entity();
		if (const auto* spot = std::get_if<SpotIndex>(&offer.source.identity); spot != nullptr && destination != kInvalidEntity) {
			hold(Claim::slot(destination, static_cast<uint16_t>(spot->value)));
		} else if (chains.holdsDestinationSlot && destination != kInvalidEntity) {
			hold(Claim::slot(destination));
		}
		// The goods it would bring, or another bringing as many would leave it nothing to do.
		const bool	   cuts = offer.goal.expectedYield > 0;
		const uint32_t brings = cuts ? offer.goal.expectedYield : offer.goal.quantity;
		if (chains.bringsGoods && !offer.carriesIn && !offer.leavesGoods && offer.goal.item != 0 && brings > 0) {
			hold(Claim::inFlight(offer.goal.rootGoalId, offer.goal.item, brings));
			if (!cuts && destination != kInvalidEntity) {
				hold(Claim::inbound(destination, offer.goal.item, brings));
			}
		}
		held.claims.priorityTier = job.tier;
		return held;
	}

	void AIDecisionSystem::holdJob(HeldJob held) {
		held.claims.instanceId = held.claims.claimSeq = GoalTaskRegistry::Get().allocateClaimSeq();
		m_claims.append(held.colonist, held.claims);
		heldJobs.push_back(std::move(held));
	}

	bool AIDecisionSystem::letGoOfHeldJob(EntityID colonist) {
		const auto held = std::ranges::find(heldJobs, colonist, &HeldJob::colonist);
		if (held == heldJobs.end()) {
			return false;
		}
		m_claims.retire(held->claims.instanceId);
		heldJobs.erase(held);
		return true;
	}

	bool AIDecisionSystem::staysForSleep(const ChainDecision& decision, DecisionTrace& trace) {
		const std::optional<uint8_t> sleep = sleepRung(decision, trace);
		if (!sleep.has_value()) {
			return false;
		}
		// Work counts once it is known he can take it, as the selection finds out: dressed for work he can't get to, he would
		// only lie down again.
		for (std::size_t at = 0; at < trace.options.size();) {
			const EvaluatedOption& option = trace.options[at];
			const bool			   outranks = option.status == OptionStatus::Available && option.tier < *sleep && option.chainOffer < chainOffers.size() &&
								  chainOffers[option.chainOffer].kind == ChainEntryKind::Work;
			const RowCheck check = outranks ? checkRow(decision, trace, at) : RowCheck::Passed;
			if (check == RowCheck::Takeable) {
				return false;
			}
			at += check == RowCheck::Passed ? 1 : 0;
		}
		return true;
	}

	void AIDecisionSystem::addChangeOption(ChainDecision& decision, const CreatureChains& creature, DecisionTrace& trace) {
		auto* change = world->getComponent<ClothesChange>(decision.entity);
		if (change == nullptr || !creature.changeClothes.has_value()) {
			return;
		}
		const CreatureChains::ChangeClothes& changing = *creature.changeClothes;
		const assets::ChangeClothesRow&		 row = *changing.row;
		const Task&							 task = decision.currentTask;
		const ChainEntryKind				 at = task.chain.active() ? task.chain.entryKind : ChainEntryKind::None;
		const bool between = at == ChainEntryKind::None || at == ChainEntryKind::Idle || at == ChainEntryKind::Change || task.boundForSleep;
		// Goods still on their way somewhere, or a crate, are seen to first, but by somebody with their pack on.
		// Goods whose claims ended count as such while bringing them in is what he would do next, and not once he is changing.
		const bool holdsGoods = !task.load.empty() || !task.abandoned.empty();
		const std::optional<EvaluatedOption> next = holdsGoods && at != ChainEntryKind::Change ? bestOption(decision, trace) : std::nullopt;
		const bool midJob = isMidJob(decision, next.has_value() && next->chainOffer < chainOffers.size() && chainOffers[next->chainOffer].carriesIn);
		// What they put on for the night goes on ahead of the sleep it is for, whatever job that sleep takes them off.
		std::optional<uint8_t> bedtime;
		if (std::ranges::any_of(change->steps, &ClothesStep::beforeBed) && !task.boundForSleep && !midJob) {
			bedtime = sleepComesFirst(decision, trace);
			bedtime = bedtime > m_rungs.criticalNeed ? bedtime : std::nullopt;
		}
		if (world->hasComponent<PlayerOrder>(decision.entity) || (!bedtime.has_value() && (!between || staysForSleep(decision, trace)))) {
			return;
		}
		for (std::size_t index = 0; index < change->steps.size();) {
			const ClothesStep& step = change->steps[index];
			if (step.beforeBed != bedtime.has_value()) {
				++index;
				continue;
			}
			const bool		   last = index + 1 == change->steps.size();
			ChainOffer		   offer{.kind = ChainEntryKind::Change};
			StepOutlook		   outlook;
			switch (step.kind) {
				case ClothesStep::Kind::PutOn:
					offer.chain = row.putOn.handle;
					outlook = outlookOnFetching(decision, step, findItem(*world, step.item), last, offer);
					break;
				case ClothesStep::Kind::TakeOff:
					offer.chain = row.takeOff.handle;
					if (std::ranges::find(decision.inventory.worn, step.item, &ItemStack::uniqueItem) != decision.inventory.worn.end()) {
						offer.target.identity = EntityKey{step.item};
						offer.target.uniqueItem = step.item;
						offer.target.item = m_registry.getDefNameId(world->getComponent<UniqueItem>(step.item)->defName);
						offer.target.defNameId = offer.target.item;
						offer.target.position = decision.position;
						offer.target.goal = decision.position;
						outlook.kind = StepOutlook::Kind::Offered;
					}
					break;
				case ClothesStep::Kind::PutAway:
					outlook = outlookOnPutAway(decision, step, row, last, offer);
					break;
				case ClothesStep::Kind::TakeBack:
					offer.chain = row.takeBack.handle;
					outlook = outlookOnFetching(decision, step, findItem(*world, step.item), last, offer);
					break;
			}
			if (outlook.kind == StepOutlook::Kind::Over) {
				if (outlook.givenUp != nullptr) {
					LOG_INFO(
						Engine, "[AI] Entity %llu: a change of clothes ends without item %llu (%s)", static_cast<unsigned long long>(decision.entity),
						static_cast<unsigned long long>(step.item), outlook.givenUp
					);
				}
				change->steps.erase(change->steps.begin() + static_cast<std::ptrdiff_t>(index));
				continue;
			}
			++index;
			if (outlook.kind == StepOutlook::Kind::NotNow) {
				continue;
			}
			const auto		stableKey = static_cast<uint64_t>(offer.target.uniqueItem);
			const bool		waits = midJob && !step.laidBy;
			EvaluatedOption option;
			option.tier = waits ? m_rungs.idle : bedtime.value_or(row.rung);
			option.beforeSleep = bedtime.has_value();
			option.orderRank = waits ? kAboveIdleRows : uint8_t{0};
			option.reason = changing.label;
			offerChain(decision, std::move(offer), option, stableKey, trace);
			if (trace.options.back().status == OptionStatus::Available) {
				return;
			}
			// A start that failed a moment ago, say: the next step may do, and only the one he would take is shown.
			trace.options.pop_back();
			chainOffers.pop_back();
		}
		if (change->steps.empty()) {
			world->removeComponent<ClothesChange>(decision.entity);
		}
	}

	void AIDecisionSystem::addOrderOption(const ChainDecision& decision, DecisionTrace& trace) {
		auto* held = world->getComponent<PlayerOrder>(decision.entity);
		if (held == nullptr) {
			return;
		}
		const Task&				  task = decision.currentTask;
		const assets::OrderEntry& entry = library->orders[held->order.index];
		const bool				  runs = task.chain.active() && task.chain.entryKind == ChainEntryKind::Order &&
							task.chain.order == held->order && sameChainTarget(task.chain.target, held->target);
		// Once its chain has run, the order ends with it, finished or taken over by anything but a need: a need puts it
		// down (putOrderDown), so it waits for him.
		if (held->stage == OrderStage::Running && !runs) {
			dropOrder(decision.entity, "its chain ended");
			return;
		}
		if (runs) {
			held->stage = OrderStage::Running;
		}
		// A person told to do a job starts it however hungry he is, and takes a meal break partway through a long one: the
		// order goes ahead of an urgent need until the work it does can be put down, and is his unfinished work from then.
		// The needs already urgent when it went under way wait for it (urgentAtWork) until they are met.
		const Action* action = world->getComponent<Action>(decision.entity);
		const bool working = runs && task.state == TaskState::Arrived && action != nullptr && action->isActive() && action->interruptable;
		if (!held->underWay && working) {
			held->underWay = true;
			held->urgentAtWork = task.urgentNeedsAtDecision;
		}
		held->urgentAtWork &= task.urgentNeedsAtDecision;
		if (runs && task.navState == NavState::CantFindWayTo) {
			dropOrder(decision.entity, "he can't find a way to its target");
			return;
		}
		EvaluatedOption option;
		option.tier = held->underWay ? m_rungs.ownUnfinishedWork : m_rungs.playerOrder;
		option.reason = entry.label.c_str();
		offerChain(
			decision, {.chain = entry.chain.handle, .kind = ChainEntryKind::Order, .order = held->order, .target = held->target}, option,
			entry.chain.handle.index, trace
		);
		// A running one that cannot be done now is not offered again at every decision: the player gives it again. One
		// waiting is settled once the selection shows whether it was what he would do (settleUnstartedOrder).
		if (held->stage == OrderStage::Running && trace.options.back().status != OptionStatus::Available) {
			dropOrder(decision.entity, "it cannot be done");
		}
	}

	void AIDecisionSystem::settleUnstartedOrder(EntityID colonist, const DecisionTrace& trace, const EvaluatedOption* selected) {
		const auto* held = world->getComponent<PlayerOrder>(colonist);
		if (held == nullptr || held->stage == OrderStage::Running) {
			return;
		}
		const auto order = std::ranges::find_if(trace.options, [this](const EvaluatedOption& option) {
			return option.chainOffer < chainOffers.size() &&
				   chainOffers[option.chainOffer].kind == ChainEntryKind::Order;
		});
		if (order == trace.options.end() || order->status == OptionStatus::Available || order->status == OptionStatus::Selected) {
			return;
		}
		// Behind a higher rung he could not have taken it anyway, and what keeps it from him (a route verdict, where he
		// stands, a need he is seeing to) may pass by the time that rung lets him go: it waits.
		if (selected == nullptr || selected->tier >= order->tier) {
			dropOrder(colonist, "it cannot be done");
		}
	}

	bool AIDecisionSystem::runsWhatIsNoLongerHeld(EntityID colonist, const Task& task) const {
		if (!task.chain.active()) {
			return false;
		}
		if (task.chain.entryKind == ChainEntryKind::LowMood) {
			const auto* episode = world->getComponent<LowMoodEpisode>(colonist);
			return episode == nullptr || episode->behavior != task.chain.lowMood;
		}
		if (task.chain.entryKind == ChainEntryKind::Change) {
			const CreatureChains* creature = creatureOf(colonist);
			const auto*			  change = world->getComponent<ClothesChange>(colonist);
			if (creature == nullptr || !creature->changeClothes.has_value() || change == nullptr) {
				return true;
			}
			const assets::ChangeClothesRow& row = *creature->changeClothes->row;
			const auto						chain = task.chain.frames[0].chain;
			return std::ranges::none_of(change->steps, [&](const ClothesStep& step) {
				const bool runs = (step.kind == ClothesStep::Kind::PutOn && chain == row.putOn.handle) ||
								  (step.kind == ClothesStep::Kind::TakeOff && chain == row.takeOff.handle) ||
								  (step.kind == ClothesStep::Kind::PutAway && (chain == row.putAway.handle || chain == row.takeBack.handle)) ||
								  (step.kind == ClothesStep::Kind::TakeBack && chain == row.takeBack.handle);
				return runs && step.item == task.chain.target.uniqueItem;
			});
		}
		if (task.chain.entryKind != ChainEntryKind::Order) {
			return false;
		}
		const auto* held = world->getComponent<PlayerOrder>(colonist);
		return held == nullptr || held->order != task.chain.order || !sameChainTarget(held->target, task.chain.target);
	}

	void AIDecisionSystem::dropOrder(EntityID colonist, const char* why) {
		const auto* held = world->getComponent<PlayerOrder>(colonist);
		if (held == nullptr) {
			return;
		}
		LOG_INFO(
			Engine, "[AI] Entity %llu: order %s ends (%s)", static_cast<unsigned long long>(colonist),
			library != nullptr && held->order.index < library->orders.size() ? library->orders[held->order.index].id.c_str() : "an order", why
		);
		world->removeComponent<PlayerOrder>(colonist);
	}

	void AIDecisionSystem::putOrderDown(EntityID colonist, const Task& task, const EvaluatedOption& selected) {
		auto* held = world->getComponent<PlayerOrder>(colonist);
		// A task whose target another took is ended, and its order with it (Task claims, Bumping).
		if (held == nullptr || held->stage != OrderStage::Running || task.bumpedBy != kInvalidEntity || !runsHeldOrder(colonist, task) ||
			chainOffers[selected.chainOffer].kind != ChainEntryKind::Need) {
			return;
		}
		held->stage = OrderStage::PutDown;
		LOG_INFO(
			Engine, "[AI] Entity %llu: order %s put down for %s", static_cast<unsigned long long>(colonist),
			library->orders[held->order.index].id.c_str(), selected.reason
		);
	}

	bool AIDecisionSystem::runsHeldOrder(EntityID colonist, const Task& task) const {
		return task.chain.active() && task.chain.entryKind == ChainEntryKind::Order && !runsWhatIsNoLongerHeld(colonist, task);
	}

	bool AIDecisionSystem::workUnderWay(EntityID colonist, const Task& task, const Action& action) const {
		if (!action.interruptable || !task.chain.active()) {
			return false;
		}
		if (task.chain.entryKind == ChainEntryKind::Work) {
			return action.hasCraftAtStation() || action.workedStrip() != nullptr;
		}
		const auto* held = world->getComponent<PlayerOrder>(colonist);
		return held != nullptr && held->underWay && runsHeldOrder(colonist, task);
	}

	bool AIDecisionSystem::urgentBeforeTheWork(EntityID colonist, const Task& task, const EvaluatedOption& selected) const {
		const auto* held = world->getComponent<PlayerOrder>(colonist);
		if (held == nullptr || !held->underWay || selected.tier != m_rungs.urgentNeed || !runsHeldOrder(colonist, task)) {
			return false;
		}
		const ChainOffer& offer = chainOffers[selected.chainOffer];
		return offer.kind == ChainEntryKind::Need && (offer.needs & ~held->urgentAtWork) == 0;
	}

	AIDecisionSystem::OrderRefusal
	AIDecisionSystem::issueOrder(EntityID colonist, assets::EntryHandle<assets::OrderEntry> order, const ChainTarget& target) {
		if (library == nullptr || !order.valid() || order.index >= library->orders.size()) {
			return OrderRefusal::NoSuchOrder;
		}
		if (!isColonyMember(*world, colonist)) {
			return OrderRefusal::NotAMember;
		}
		if (world->hasComponent<PlayerControlled>(colonist)) {
			return OrderRefusal::UnderDirectControl;
		}
		if (world->hasComponent<LowMoodEpisode>(colonist)) {
			return OrderRefusal::InEpisode;
		}
		// An order on the ground takes a place; one on a capability, a thing he remembers, by its memory key, whose
		// definition has it.
		const assets::OrderTarget& on = library->orders[order.index].on;
		const auto*				   memory = world->getComponent<Memory>(colonist);
		const KnownWorldEntity* known = target.thing() != nullptr && memory != nullptr ? memory->getWorldEntity(*target.thing()) : nullptr;
		const bool				fits =
			 on.kind == assets::OrderTarget::Kind::Ground
							 ? target.kind() == ChainTarget::Kind::Place
							 : known != nullptr && (m_registry.getCapabilityMask(known->defNameId) & (1U << static_cast<unsigned>(on.capability))) != 0;
		if (!fits) {
			return OrderRefusal::WrongTarget;
		}
		// No queue of player commands: a second order replaces the first.
		if (auto* held = world->getComponent<PlayerOrder>(colonist)) {
			*held = PlayerOrder{.order = order, .target = target};
		} else {
			world->addComponent<PlayerOrder>(colonist, PlayerOrder{.order = order, .target = target});
		}
		if (auto* task = world->getComponent<Task>(colonist)) {
			requestDecision(*task, DecisionCause::Order);
		}
		LOG_INFO(
			Engine, "[AI] Entity %llu: ordered %s at %s", static_cast<unsigned long long>(colonist), library->orders[order.index].id.c_str(),
			pointText(target.position).c_str()
		);
		return OrderRefusal::None;
	}

	const std::string* AIDecisionSystem::orderLabelOf(const Task& task) const {
		const assets::EntryHandle<assets::OrderEntry> order = task.chain.order;
		if (!task.chain.active() || library == nullptr || !order.valid() || order.index >= library->orders.size()) {
			return nullptr;
		}
		return &library->orders[order.index].label;
	}

	const std::string* AIDecisionSystem::changeLabelOf(const Task& task) const {
		if (!task.chain.active() || task.chain.entryKind != ChainEntryKind::Change || library == nullptr) {
			return nullptr;
		}
		const auto runs = [&](const assets::BehaviorEntry& behavior) {
			if (!behavior.changeClothes.has_value()) {
				return false;
			}
			const assets::ChangeClothesRow& row = *behavior.changeClothes;
			const auto						steps = {row.putOn.handle, row.takeOff.handle, row.putAway.handle, row.takeBack.handle};
			return std::ranges::find(steps, task.chain.frames.front().chain) != steps.end();
		};
		const auto behavior = std::ranges::find_if(library->behaviors, runs);
		return behavior != library->behaviors.end() ? &behavior->label : nullptr;
	}

	const std::string* AIDecisionSystem::idleCardOf(const Task& task) const {
		const assets::IdleRow* row = task.chain.idleRow;
		if (!task.chain.active() || row == nullptr || row->card.empty()) {
			return nullptr;
		}
		return &row->card;
	}

	bool AIDecisionSystem::installsWork(const Task& task) const {
		const assets::EntryHandle<assets::WorkEntry> work = task.chain.work;
		return task.chain.active() && task.chain.entryKind == ChainEntryKind::Work && work.valid() && work.index < workChains.size() &&
			   workChains[work.index].installs;
	}

	bool AIDecisionSystem::workRefused(const Task& task) const {
		const assets::EntryHandle<assets::WorkEntry> work = task.chain.work;
		if (!task.chain.active() || task.chain.entryKind != ChainEntryKind::Work || library == nullptr || !work.valid() ||
			work.index >= workChains.size()) {
			return false;
		}
		const WorkChains&		  resolved = workChains[work.index];
		const assets::WorkEffect* works = workOf(*library, resolved.acting);
		if (works == nullptr || !resolved.actingOn.has_value() || *resolved.actingOn == assets::StepTarget::Source) {
			return false;
		}
		const ChainTarget& worked = *resolved.actingOn == assets::StepTarget::Destination ? task.chain.destination : task.chain.target;
		const bool		   alive = worked.entity() != kInvalidEntity && world->isAlive(worked.entity());
		const auto*		   blueprint = alive ? world->getComponent<StructureBlueprint>(worked.entity()) : nullptr;
		return blueprint == nullptr || !ActionSystem::workMayStart(guardOf(*works), *blueprint) ||
			   ActionSystem::builderSpotLeft(*world, m_constructionWorld, task);
	}

	bool AIDecisionSystem::runsGathering(const Task& task) const {
		const assets::EntryHandle<assets::WorkEntry> work = task.chain.work;
		return task.chain.active() && task.chain.entryKind == ChainEntryKind::Work && work.valid() && work.index < workChains.size() &&
			   task.chain.goal.uniqueItem == kInvalidEntity && !leavesItsGoods(task) &&
			   gatheringLegToward(work.index, GoalTaskRegistry::Get().getGoal(task.chain.goal.rootGoalId)).has_value();
	}

	bool AIDecisionSystem::leavesItsGoods(const Task& task) const {
		const assets::EntryHandle<assets::WorkEntry> work = task.chain.work;
		return task.chain.active() && task.chain.entryKind == ChainEntryKind::Work && work.valid() && work.index < workChains.size() &&
			   workChains[work.index].leaving.valid() && task.chain.frames[0].chain == workChains[work.index].leaving;
	}

	bool AIDecisionSystem::carriesOff(const Task& task) const {
		const assets::EntryHandle<assets::WorkEntry> work = task.chain.work;
		return task.chain.active() && task.chain.entryKind == ChainEntryKind::Work && work.valid() && work.index < workChains.size() &&
			   (workChains[work.index].carriesOff || task.chain.goal.uniqueItem != kInvalidEntity);
	}

	bool AIDecisionSystem::carryingForbiddenSince(EntityID colonist, const Task& task) const {
		const assets::EntryHandle<assets::WorkEntry> work = task.chain.work;
		if (!task.chain.active() || task.chain.entryKind != ChainEntryKind::Work || !work.valid() || work.index >= workChains.size() ||
			!workChains[work.index].leaving.valid() || leavesItsGoods(task) || task.chain.goal.cargo > 0) {
			return false;
		}
		const GoalTask* root = GoalTaskRegistry::Get().getGoal(task.chain.goal.rootGoalId);
		return root != nullptr && takesGoods(*root) &&
			   carryingForbidden(world->getComponent<WorkPriorities>(colonist), *root, task.chain.goal.item);
	}

	std::vector<AIDecisionSystem::StorageRequest> AIDecisionSystem::storageRequests(
		EntityID									   colonist,
		uint32_t									   item,
		std::span<const GoalTask* const>			   roots,
		StorageContainerRoomCache&					   rooms,
		RemainingNeedCache*							   needs,
		const std::function<bool(const ChainTarget&)>& hasWay
	) const {
		const ClaimExclusion		  self{.colonist = colonist};
		const assets::PriorityConfig& tuning = assets::PriorityConfig::Get();
		const auto*					  priorities = world->getComponent<WorkPriorities>(colonist);
		std::vector<StorageRequest>	  requests;
		for (const GoalTask* root : roots) {
			const EntityID container = root->destinationEntity;
			if (root->parentGoalId.has_value() || root->status == GoalStatus::NowhereToStand || world->hasComponent<Packaged>(container) ||
				ownerOf(*world, container) != kInvalidEntity || carryingForbidden(priorities, *root, item)) {
				continue;
			}
#ifdef DEVELOPMENT_BUILD
			++storageRequestsRead;
#endif
			const StorageLevel level = needs != nullptr ? needs->of(*world, root->id, item).storage.value_or(StorageLevel{})
														: storageLevelOf(*world, m_registry, container, item);
			if (!level.takes) {
				continue;
			}
			const Moving   arriving = arrivingAt(m_claims, m_registry, level, root->id, item, self);
			const uint32_t room = std::min(level.room(arriving), rooms.roomNetOfInbound(*world, m_registry, m_claims, self, container, item));
			// Room there keeps goods for it, so it is none that no decision would offer him to carry them in to.
			const ChainTarget there = destinationOf(*root);
			if (room > 0 && ((carryIn.valid() && chainRefused(colonist, library->work[carryIn.index].chain.handle, root->id, there)) || !hasWay(there))) {
				continue;
			}
			const uint32_t shortage = level.shortage(arriving);
			const auto	   priority = rooms.priority(*world, m_registry, container, item).value_or(StoragePriority::Low);
			requests.push_back({
				.root = root->id,
				.container = container,
				.at = root->destinationPosition,
				.levelPoints = static_cast<float>(static_cast<int>(priority) * tuning.getStoragePriorityWeight()),
				.fillPoints = shortage > 0 ? tuning.calculateBelowMinimumBonus(level.missingShare(arriving)) : 0.0F,
				.shortage = shortage,
				.room = room,
				.names = isNamedByRule(*world, m_registry, container, item),
			});
		}
		return requests;
	}

	const std::vector<AIDecisionSystem::StorageRequest>& AIDecisionSystem::requestsNow(const ChainDecision& decision, uint32_t item) {
		const auto known = std::ranges::find(requestsRead, item, &RequestsRead::item);
		if (known != requestsRead.end()) {
			return known->requests;
		}
		std::vector<const GoalTask*> roots;
		for (const uint64_t goalId : storageRoots) {
			roots.push_back(GoalTaskRegistry::Get().getGoal(goalId));
		}
		requestsRead.push_back(
			{.item = item,
			 .requests = storageRequests(decision.entity, item, roots, m_storageContainerRooms, &m_needs, [&](const ChainTarget& there) {
				 return chainRouteEnd(decision, there).has_value();
			 })}
		);
		return requestsRead.back().requests;
	}

	uint32_t AIDecisionSystem::unitsElsewhere(std::span<const StorageRequest> requests, const StorageRequest& here, const Rest& rest) {
		uint32_t units = 0;
		for (const StorageRequest& other : requests) {
			const float meters = metersApart(rest.at, other.at);
			if (other.root == here.root || other.container == rest.pulledFrom || meters > kWorkDistanceLimitMeters) {
				continue;
			}
			const float stores = other.levelPoints + assets::PriorityConfig::Get().calculateDistanceFactor(meters);
			if (stores > here.levelPoints && (other.names || !rest.wasStored) && isInHaulingReach(meters, false)) {
				units += other.room;
			} else if (other.shortage > 0 && stores + other.fillPoints > here.levelPoints) {
				units += std::min(other.shortage, other.room);
			}
		}
		return units;
	}

	std::optional<uint32_t> AIDecisionSystem::mostToPutIn(EntityID colonist, const Task& task, uint32_t held) const {
		const ChainGoal& goal = task.chain.goal;
		const auto*		 at = world->getComponent<Location>(colonist);
		if (!goal.stocks || at == nullptr || goal.uniqueItem != kInvalidEntity ||
			carriedAsOwn(m_registry.getDefinitionById(goal.item))) {
			return std::nullopt;
		}
		std::vector<const GoalTask*> roots = GoalTaskRegistry::Get().getGoalsByOwner(GoalOwner::StorageGoalSystem);
		std::erase_if(roots, [&](const GoalTask* root) { return metersApart(at->point, root->destinationPosition) > kWorkDistanceLimitMeters; });
		// Read afresh, as others may have put down since the decision.
		StorageContainerRoomCache		  rooms;
		const std::vector<StorageRequest> requests = storageRequests(colonist, goal.item, roots, rooms, nullptr, [&](const ChainTarget& there) {
			return hasWayTo(colonist, there);
		});
		const auto						  here = std::ranges::find(requests, goal.rootGoalId, &StorageRequest::root);
		if (here == requests.end()) {
			return std::nullopt;
		}
		const uint32_t elsewhere =
			unitsElsewhere(requests, *here, {.at = at->point, .pulledFrom = task.pulledFrom, .wasStored = task.pulledFrom != kInvalidEntity});
		return std::min(here->room, std::max(here->shortage, held - std::min(held, elsewhere)));
	}

	std::optional<GatheringLeg> AIDecisionSystem::gatheringLegToward(std::size_t workIndex, const GoalTask* root) const {
		const WorkChains& resolved = workChains[workIndex];
		// A pull between storage containers neither tops a trip up nor is weighed against a cut.
		return pullsToward(workIndex, root) ? std::nullopt : resolved.gatheringLeg;
	}

	bool AIDecisionSystem::pullsToward(std::size_t workIndex, const GoalTask* root) const {
		return workChains[workIndex].withdraws && (root == nullptr || root->owner == GoalOwner::StorageGoalSystem);
	}

	bool AIDecisionSystem::pulls(const Task& task) const {
		const assets::EntryHandle<assets::WorkEntry> work = task.chain.work;
		return task.chain.active() && task.chain.entryKind == ChainEntryKind::Work && work.valid() && work.index < workChains.size() &&
			   pullsToward(work.index, GoalTaskRegistry::Get().getGoal(task.chain.goal.rootGoalId));
	}

	bool AIDecisionSystem::handsCargoOn(const Task& task) const {
		return runsGathering(task) || onWorkDelivery(task);
	}

	const SuspendedWork* AIDecisionSystem::adoptedBy(const ChainOffer& offer, const Task& task) {
		// A pile only while he gathers for it, as with the goods of his chain.
		const bool adopts = offer.gatheringLeg.has_value() &&
							(offer.gatheringLeg != GatheringLeg::Pile || gathersFor(task, offer.goal.rootGoalId, offer.goal.item));
		return adopts ? recordToAdopt(task, offer.goal, offer.destination.entity()) : nullptr;
	}

	uint32_t AIDecisionSystem::gatheringCargo(const ChainOffer& offer, const Task& task) const {
		const uint64_t root = offer.goal.rootGoalId;
		const uint32_t item = offer.goal.item;
		const bool	   cuts = offer.gatheringLeg == GatheringLeg::Cut;
		// A cut takes on what a gathering's chain, or work on its delivery, carries toward the root; a pile only while he
		// gathers for it (its rank).
		if (handsCargoOn(task) && (cuts || (offer.gatheringLeg == GatheringLeg::Pile && gathersFor(task, root, item)))) {
			return cargoOnClaims(task.claims, root, item);
		}
		const SuspendedWork* record = adoptedBy(offer, task);
		return record != nullptr && !offer.carriesIn ? record->cargo() : 0U;
	}

	bool AIDecisionSystem::cutsYield(const EvaluatedOption& option, uint32_t item) const {
		if (option.chainOffer >= chainOffers.size()) {
			return false;
		}
		const ChainOffer&  offer = chainOffers[option.chainOffer];
		const ChainTarget& cut = offer.source;
		return offer.kind == ChainEntryKind::Work && offer.takes && cut.kind() == ChainTarget::Kind::Thing && cut.item == item &&
			   m_registry.hasCapability(cut.defNameId, assets::CapabilityType::Harvestable);
	}

	const std::string* AIDecisionSystem::workCardOf(const Task& task) const {
		const assets::EntryHandle<assets::WorkEntry> handle = task.chain.work;
		if (!task.chain.active() || task.chain.entryKind != ChainEntryKind::Work || library == nullptr ||
			!handle.valid() || handle.index >= library->work.size()) {
			return nullptr;
		}
		// Once a take has lifted the goal's goods, the card reads the entry's `deliveringCard` where it gives one.
		const assets::WorkEntry& work = library->work[handle.index];
		const std::string&		 card = task.chain.goodsTaken && !work.deliveringCard.empty() ? work.deliveringCard : work.card;
		return card.empty() ? nullptr : &card;
	}

	void AIDecisionSystem::addWorkOptions(const ChainDecision& decision, DecisionTrace& trace) {
		// Each work entry once per goal of its type and, for goals that take items, per item the goal still wants, in goal
		// id order: an available goal, and a root waiting on its materials for work that brings goods to it or crafts (the
		// craft's row reads its station). A child goal waiting is not worked for, and nothing is worked for a goal whose
		// root has nowhere to stand. Only goals within kWorkDistanceLimitMeters of him are read, and the goal of the work
		// chain he runs and its root wherever they are, so a chain whose source is far from its site keeps its row. The marks
		// are left out of these: work on them reads the ones nearest him first (offerMarkedWork).
		const GoalTaskRegistry& goals = GoalTaskRegistry::Get();
		const std::size_t		firstOffer = chainOffers.size();
		nearGoals.clear();
		goals.goalsBesidesMarksWithin(decision.position, kWorkDistanceLimitMeters, nearGoals);
		if (const ChainProgress& running = decision.currentTask.chain; running.active() && running.entryKind == ChainEntryKind::Work) {
			for (const uint64_t goalId : {running.goal.goalId, running.goal.rootGoalId}) {
				if (goalId != 0) {
					nearGoals.push_back(goalId);
				}
			}
		}
		std::ranges::sort(nearGoals);
		nearGoals.erase(std::ranges::unique(nearGoals).begin(), nearGoals.end());
		storageRoots.clear();
		readGathered(decision.currentTask);
		m_needs.goodsAbout.clear();
		for (auto [cutter, member, task] : world->view<ColonyMember, Task>()) {
			const bool lands = leavesItsGoods(task) && task.navState != NavState::CantFindWayTo && task.bumpedBy == kInvalidEntity;
			const assets::AssetDefinition* source = lands ? m_registry.getDefinitionById(task.chain.source.defNameId) : nullptr;
			if (source != nullptr && source->capabilities.harvestable.has_value()) {
				m_needs.goodsAbout.cutsLeft.push_back(
					{.cutter = cutter,
					 .item = m_registry.harvestYieldId(task.chain.source.defNameId),
					 .most = source->capabilities.harvestable->amountMax}
				);
			}
		}
		std::ranges::copy_if(nearGoals, std::back_inserter(storageRoots), [&](uint64_t goalId) {
			const GoalTask* goal = goals.getGoal(goalId);
			return goal != nullptr && goal->owner == GoalOwner::StorageGoalSystem && !goal->parentGoalId.has_value() &&
				   goal->status != GoalStatus::NowhereToStand;
		});
		for (std::size_t workIndex = 0; workIndex < library->work.size(); ++workIndex) {
			const assets::WorkEntry& work = library->work[workIndex];
			const WorkChains&		 resolved = workChains[workIndex];
			const bool				 roots = work.goal == assets::WorkGoal::Root;
			if (!roots && !resolved.goalType.has_value()) {
				continue;
			}
			if (!roots && *resolved.goalType == GoalType::Marked) {
				offerMarkedWork(decision, workIndex, trace);
				continue;
			}
			goalOrder.clear();
			for (const uint64_t goalId : nearGoals) {
				const GoalTask* goal = goals.getGoal(goalId);
				// Work for any root serves a build site, a crafting station, or a storage container (takesGoods).
				if (goal != nullptr &&
					(roots ? !goal->parentGoalId.has_value() && takesGoods(*goal) : goal->type == *resolved.goalType)) {
					goalOrder.push_back(goalId);
				}
			}
			for (const uint64_t goalId : goalOrder) {
				if (const GoalTask* goal = goals.getGoal(goalId)) {
					offerWorkFor(decision, workIndex, *goal, trace);
				}
			}
		}
		for (const EvaluatedOption& option : trace.options) {
			if (option.status != OptionStatus::Available || option.chainOffer >= chainOffers.size()) {
				continue;
			}
			const ChainOffer& offer = chainOffers[option.chainOffer];
			if (!offer.goal.stocks || !offer.carriesIn || claimedCargo(decision.currentTask, offer.goal.rootGoalId, offer.goal.item) == 0) {
				continue;
			}
			// One load goes to one storage container, whichever of its goods it is read by.
			loadWalk = LoadWalk{.to = offer.destination.position, .meters = metersApart(decision.position, offer.destination.position)};
			break;
		}
		for (std::size_t workIndex = 0; workIndex < library->work.size(); ++workIndex) {
			const WorkChains& resolved = workChains[workIndex];
			if (library->work[workIndex].goal != assets::WorkGoal::Root && resolved.goalType == GoalType::Haul && resolved.fetches) {
				offerOwnedHauls(decision, workIndex, trace);
			}
		}
		rankGatheringLegs(decision, firstOffer, trace);
		rankToolHauls(decision, firstOffer, trace);
	}

	assets::EntryHandle<assets::WorkRow> AIDecisionSystem::workRowOf(const GoalWork& work) const {
		return goalWorkRow({.world = *world, .library = *library, .definitions = m_registry, .recipes = m_recipeRegistry}, work);
	}

	void AIDecisionSystem::readMarkGroups(const ChainDecision& decision, std::size_t workIndex) {
		const GoalTaskRegistry& goals = GoalTaskRegistry::Get();
		markGroups.clear();
		const assets::EntryHandle<assets::ChainEntry> chain = library->work[workIndex].chain.handle;
		const assets::HaveStep*						  toolStep = assets::toolStepOf(*library, chain);
		goals.forEachMarkedPlaceGroup(library->work[workIndex].mark->handle, [&](MarkedPlaceGroup group, const GoalTask& one) {
			if (one.destinationEntity == kInvalidEntity ? decision.memory.worldEntitiesOfDef(group.defNameId).empty() : decision.memory.knownCrates.empty()) {
				return;
			}
			std::optional<std::size_t> tool;
			if (const auto* definition = m_registry.getDefinitionById(group.defNameId);
				workChains[workIndex].cutsSource && !holdsOwnToolToCut(*world, decision.entity, decision.inventory, decision.currentTask, m_registry, definition)) {
				if (toolStep != nullptr) {
					chooseTool(decision, workIndex, *toolStep, group.defNameId);
				}
				const ToolToGet* first = toolFirst(decision, workIndex, chain, definition);
				if (first == nullptr) {
					return;
				}
				tool = static_cast<std::size_t>(first - toolsToGet.data());
			}
			float priority = 0.0F;
			if (decision.priorities != nullptr) {
				const GoalTask& root = *goals.getGoal(goals.rootOf(one.id));
				const auto		row = workRowOf({.work = {static_cast<uint32_t>(workIndex)}, .goal = one, .root = root});
				if (decision.priorities->settings[row.index].forbidden) {
					return;
				}
				priority = workPriorityPoints(decision.priorities->settings[row.index]);
			}
			markGroups.push_back({.group = group, .markBonus = static_cast<float>(markBonusOf(one)), .priority = priority, .tool = tool});
		});
		std::ranges::sort(markGroups, [](const TakenMarkGroup& first, const TakenMarkGroup& second) {
			const float firstAdds = first.markBonus + first.priority;
			const float secondAdds = second.markBonus + second.priority;
			return firstAdds != secondAdds ? firstAdds > secondAdds : std::tie(first.priority, first.tool) < std::tie(second.priority, second.tool);
		});
	}

	bool AIDecisionSystem::switchedOff(
		const ChainDecision& decision, std::size_t workIndex, const GoalTask& goal, const GoalTask& root, uint32_t item
	) const {
		if (decision.priorities == nullptr) {
			return false;
		}
		const assets::WorkEntry& work = library->work[workIndex];
		const bool delivers = (work.sourceCarried && claimedCargo(decision.currentTask, root.id, item) > 0) ||
							  (!goal.marked.has_value() && decision.inventory.carryingPackagedEntity == static_cast<uint64_t>(goal.destinationEntity));
		if (delivers) {
			return false;
		}
		const auto off = [&](assets::EntryHandle<assets::WorkRow> row) { return decision.priorities->settings[row.index].forbidden; };
		if (workChains[workIndex].cutsSource && !goal.marked.has_value()) {
			return off(work.category.handle) && std::ranges::all_of(work.rowMatches, off, &assets::WorkRowMatch::row);
		}
		return off(workRowOf({.work = {static_cast<uint32_t>(workIndex)}, .goal = goal, .root = root, .item = item}));
	}

	bool AIDecisionSystem::runsSwitchedOffWork(EntityID colonist, const Task& task) const {
		return task.chain.active() && task.chain.entryKind == ChainEntryKind::Work && task.chain.row.valid() &&
			   workPriorityOf(*world, colonist, task.chain.row).setting.forbidden;
	}

	bool AIDecisionSystem::carryingForbidden(const WorkPriorities* priorities, const GoalTask& root, uint32_t item) const {
		return priorities != nullptr && !priorities->settings.empty() && carryIn.valid() &&
			   priorities->settings[workRowOf({.work = carryIn, .goal = root, .root = root, .item = item}).index].forbidden;
	}

	bool AIDecisionSystem::mayCarry(const WorkPriorities& priorities, uint32_t item) const {
		if (library == nullptr || !carryIn.valid()) {
			return true;
		}
		const assets::AssetDefinition* carried = m_registry.getDefinitionById(item);
		assets::WorkTask			   task{.work = carryIn, .item = item};
		if (carried != nullptr && carried->category != assets::ItemCategory::None) {
			task.itemCategory = carried->category;
		}
		const auto allowed = [&] { return !priorities.settings[assets::workRowOf(*library, task).index].forbidden; };
		for (std::size_t kind = 0; kind < assets::kWorkRootKinds; ++kind) {
			task.root = static_cast<assets::WorkRoot>(kind);
			if (takesGoods(*task.root) && allowed()) {
				return true;
			}
		}
		// A station's own row may be on under a row for stations that is off.
		return std::ranges::any_of(library->work[carryIn.index].rowMatches, [&](const assets::WorkRowMatch& match) {
			task.root = match.root;
			task.station = match.station;
			return match.station.has_value() && allowed();
		});
	}

	void AIDecisionSystem::listFetchers(uint32_t item, std::vector<Fetcher>& listed) const {
		listed.clear();
		const bool haveMesh = m_navSystem != nullptr && m_navSystem->hasMesh();
		for (auto [colonist, reach, memory, member, location] : world->view<SourceReachMemo, Memory, ColonyMember, Location>()) {
			const auto* priorities = world->getComponent<WorkPriorities>(colonist);
			if (priorities == nullptr || priorities->settings.empty() || mayCarry(*priorities, item)) {
				const auto* radius = world->getComponent<AgentRadius>(colonist);
				listed.push_back({
					.colonist = colonist,
					.position = location.point,
					.reach = &reach,
					.memory = &memory,
					.label = haveMesh ? m_navSystem->componentAt(location.point) : geometry::nav::kNoComponent,
					.radius = radius != nullptr ? radius->radiusMeters : AgentRadius{}.radiusMeters,
				});
			}
		}
	}

	void AIDecisionSystem::findFetchers(const ChainDecision& decision, uint32_t item) {
		if (fetchedItem == item) {
			return;
		}
		fetchedItem = item;
		listFetchers(item, fetchers);
		if (fetchers.empty() && decision.haveMesh) {
			fetchers.push_back({
				.colonist = decision.entity,
				.position = decision.position,
				.reach = &decision.sourceReach,
				.memory = &decision.memory,
				.label = decision.hisLabel,
				.radius = decision.agentRadius,
			});
		}
	}

	void AIDecisionSystem::listWhoCanSupply(EntityID destination, world::WorldPoint at, std::vector<EntityID>& listed) const {
		listed.clear();
		struct Ground {
			geometry::nav::ComponentLabel label = geometry::nav::kNoComponent;
			float						  radius = 0.0F;
			bool						  stands = false;
		};
		std::vector<Ground> grounds; // a colony stands on one or two, so each is asked about once
		const bool			haveMesh = m_navSystem != nullptr && m_navSystem->hasMesh();
		const auto			isOnWorkForIt = [&](EntityID colonist) {
			 const auto* task = world->getComponent<Task>(colonist);
			 const auto	 isForIt = [&](uint64_t rootGoalId) {
				 const GoalTask* root = GoalTaskRegistry::Get().getGoal(rootGoalId);
				 return root != nullptr && root->destinationEntity == destination;
			 };
			 return task != nullptr && ((task->chain.active() && isForIt(task->chain.goal.rootGoalId)) ||
										std::ranges::any_of(task->load, isForIt, &SuspendedWork::rootGoalId));
		};
		const auto standsBeside = [&](geometry::nav::ComponentLabel label, float radius) {
			const auto asked = std::ranges::find_if(grounds, [&](const Ground& ground) { return ground.label == label && ground.radius == radius; });
			return asked != grounds.end()
					   ? asked->stands
					   : grounds.emplace_back(Ground{.label = label, .radius = radius, .stands = standsBesideGoods(label, radius, at, true)}).stands;
		};
		for (auto [colonist, member, location] : world->view<ColonyMember, Location>()) {
			if (metersApart(location.point, at) > kWorkDistanceLimitMeters && !isOnWorkForIt(colonist)) {
				continue;
			}
			if (haveMesh) {
				const auto* reach = world->getComponent<SourceReachMemo>(colonist);
				const auto* radius = world->getComponent<AgentRadius>(colonist);
				const Deliverer who{
					.position = location.point,
					.label = m_navSystem->componentAt(location.point),
					.radiusMeters = radius != nullptr ? radius->radiusMeters : AgentRadius{}.radiusMeters,
				};
				if ((reach != nullptr && knowsNoWayTo(*world, *reach, m_navSystem, EntityKey{destination}, at)) ||
					(!standsBeside(who.label, who.radiusMeters) &&
					 !sitesReached.nearestStand(*world, m_constructionWorld, *m_navSystem, destination, at, who).has_value())) {
					continue;
				}
			}
			listed.push_back(colonist);
		}
		std::ranges::sort(listed);
	}

	bool AIDecisionSystem::hasWayTo(EntityID colonist, const ChainTarget& target) const {
		const auto* at = world->getComponent<Location>(colonist);
		if (m_navSystem == nullptr || !m_navSystem->hasMesh() || at == nullptr) {
			return true;
		}
		const auto* reach = world->getComponent<SourceReachMemo>(colonist);
		if (reach != nullptr && (knowsNoWayTo(*world, *reach, m_navSystem, target.identity, target.position) ||
								 reach->hasWayToProve(verdictKeyOf(target.identity, target.position)))) {
			return false;
		}
		const auto* radius = world->getComponent<AgentRadius>(colonist);
		return target.position == at->point ||
			   askRouteEnd(
				   at->point, m_navSystem->componentAt(at->point), radius != nullptr ? radius->radiusMeters : AgentRadius{}.radiusMeters, target.position
			   ).has_value();
	}

	bool AIDecisionSystem::someoneCanFetch(std::span<const Fetcher> listed, const PlaceKey& goods, world::WorldPoint at, bool stored) const {
		if (m_navSystem == nullptr || !m_navSystem->hasMesh()) {
			return true;
		}
		const bool toldNoWay = std::ranges::any_of(listed, [&goods](const Fetcher& each) { return each.reach->hasVerdict(goods); });
		return std::ranges::any_of(listed, [&](const Fetcher& fetcher) {
			if (knowsNoWayTo(*fetcher.reach, m_navSystem, goods) ||
				(!stored && fetcher.memory->getWorldEntity(goods) == nullptr && toldNoWay)) {
				return false;
			}
			return standsBesideGoods(fetcher.label, fetcher.radius, at, stored);
		});
	}

	AIDecisionSystem::StoredUnits AIDecisionSystem::countStored(const ChainDecision& decision, uint32_t item) {
		const ClaimExclusion self{.colonist = decision.entity};
		const ItemsClaimed	 byId{.index = &m_claims, .self = self};
		StoredUnits			 stored;
		uint64_t			 stamp = 0;
		for (const queries::KnownStorageContainer& container : storageContainers(stamp)) {
			if (container.item != item || container.owner != kInvalidEntity || container.packaged || container.nowhereToStand ||
				metersApart(decision.position, container.position) > kWorkDistanceLimitMeters) {
				continue;
			}
			const uint32_t claimed = m_claims.sourceClaimed(ClaimTarget::entity(container.storageContainer), item, self);
			const uint32_t held =
				sharedQuantity(*world, *world->getComponent<Inventory>(container.storageContainer), m_registry.getDefName(item), byId);
			if (held > claimed && someoneCanFetch(fetchers, container.key, container.position, true)) {
				const uint32_t unclaimed = held - claimed;
				stored.all += unclaimed;
				if (ownerOf(*world, container.storageContainer) != kInvalidEntity) {
					stored.spare += unclaimed;
					continue;
				}
				// Its level is read once an update, with its goal's need; one with no goal yet is read here.
				const GoalTask*	   root = GoalTaskRegistry::Get().getGoalByDestination(container.storageContainer);
				const auto		   read = root != nullptr ? m_needs.of(*world, root->id, item).storage : std::nullopt;
				const StorageLevel level = read.has_value() ? *read : storageLevelOf(*world, m_registry, container.storageContainer, item);
				stored.spare += std::min(
					unclaimed, level.spare(leavingFrom(*world, m_registry, m_claims, level, container.storageContainer, item, self).units)
				);
			}
		}
		return stored;
	}

	uint32_t AIDecisionSystem::comingFromCutsLeft(const ChainDecision& decision, uint32_t item) const {
		uint32_t coming = 0;
		for (const GoodsAbout::CutLeft& cut : m_needs.goodsAbout.cutsLeft) {
			coming += cut.item == item && cut.cutter != decision.entity ? cut.most : 0U;
		}
		return coming;
	}

	AIDecisionSystem::CutShortfall& AIDecisionSystem::cutShortfallOf(const ChainDecision& decision, uint32_t item) {
		if (const auto counted = std::ranges::find(cutShortfalls, item, &CutShortfall::item); counted != cutShortfalls.end()) {
			return *counted;
		}
#ifdef DEVELOPMENT_BUILD
		++cutShortfallsCounted;
#endif
		CutShortfall		 shortfall{.item = item};
		const ClaimExclusion self{.colonist = decision.entity};
		shortfall.coming = comingFromCutsLeft(decision, item);
		findFetchers(decision, item);
		StoredUnits stored = countStored(decision, item);
		for (const uint64_t goalId : nearGoals) {
			const GoalTask* root = GoalTaskRegistry::Get().getGoal(goalId);
			if (root == nullptr || root->parentGoalId.has_value() || !workRootOf(*root).has_value() ||
				root->status == GoalStatus::NowhereToStand) {
				continue;
			}
			if (root->owner != GoalOwner::StorageGoalSystem) {
				shortfall.supplying += m_needs.left(*world, m_claims, goalId, item, NeedBasis::Stock, self);
				continue;
			}
			shortfall.stocking += m_needs.left(*world, m_claims, goalId, item, NeedBasis::Harvest, self);
			// Goods a colonist is taking to storage are as good as stored there: a hauler lifting a pile makes nobody short.
			const auto*	   store = world->isAlive(root->destinationEntity) ? world->getComponent<Inventory>(root->destinationEntity) : nullptr;
			const uint32_t arriving = store != nullptr ? m_claims.inFlight(goalId, item, self) : 0U;
			if (arriving > 0) {
				const uint32_t held = sharedQuantity(*world, *store, m_registry.getDefName(item));
				const auto	   level = m_needs.of(*world, goalId, item).storage; // none of somebody's own, which keeps no minimum
				stored.all += arriving;
				stored.spare += !level.has_value() ? arriving
												   : std::min(held + arriving, level->with(arriving).spare()) - std::min(held, level->spare());
			}
		}
		// Crafts and sites have what is stored first, and may take the last unit. A storage container short of its minimum may
		// draw on any other, whatever their levels, for what that one has to spare.
		stored.spare -= std::min(stored.spare, shortfall.supplying);
		shortfall.stocking -= std::min(shortfall.stocking, stored.spare);
		shortfall.supplying -= std::min(shortfall.supplying, stored.all);
		cutShortfalls.push_back(shortfall);
		return cutShortfalls.back();
	}

	uint32_t AIDecisionSystem::countLying(const ChainDecision& decision, const CutShortfall& shortfall) {
		const uint32_t	   item = shortfall.item;
		const std::string& name = m_registry.getDefName(item);
		const uint32_t	   wanted = shortfall.supplying + shortfall.stocking;
		uint32_t		   lying = 0;
		const auto		   covered = [&] { return shortfall.coming + lying >= wanted; };
		const auto		   armfulOf = [&](const Inventory& inventory) {
			return holdsArmful(inventory) && inventory.leftHand->defName == name ? sharedQuantity(*world, inventory, name) : 0U;
		};
		lying += armfulOf(decision.inventory);
		for (auto [other, task, inventory, member, location] : world->view<Task, Inventory, ColonyMember, Location>()) {
			const uint32_t held = other != decision.entity ? armfulOf(inventory) : 0U;
			if (held > 0 && metersApart(decision.position, location.point) <= kWorkDistanceLimitMeters) {
				lying += held - std::min(held, cargoClaimed(task, item));
			}
		}
		if (m_loosePiles == nullptr || covered()) {
			return lying;
		}
		findFetchers(decision, item);
		// What lies where he can get to it himself is enough though no hauler can, or he would cut for ever beside it.
		struct OwnPile {
			PlaceKey		  key;
			world::WorldPoint at;
			uint32_t		  units = 0;
			float			  meters = 0.0F;
			OwnWayAsked		  last;
		};
		std::vector<OwnPile> ownPiles;
		const auto mayHaveWayHimself = [&](const PlaceKey& key, world::WorldPoint at) {
			return decision.memory.getWorldEntity(key) != nullptr && standsBesideGoods(decision.hisLabel, decision.agentRadius, at, false) &&
				   !knowsNoWayTo(decision.sourceReach, m_navSystem, key);
		};
		const auto isRefusedToSomebody = [&](const PlaceKey& key) {
			for (auto [colonist, reach, member] : world->view<SourceReachMemo, ColonyMember>()) {
				if (reach.hasVerdict(key)) {
					return true;
				}
			}
			return false;
		};
		const ClaimExclusion self{.colonist = decision.entity};
		countedPiles.clear();
		for (auto [colonist, memory, member] : colonyMemories(*world)) {
			for (const PlaceKey& key : memory.worldEntitiesOfDef(item)) {
				if (!countedPiles.insert(key).second) {
					continue;
				}
				// Not the middle of its key's cell: that can lie in the next one, where no pile is found.
				const world::WorldPoint at = memory.getWorldEntity(key)->position;
				const EntityID			pile = m_loosePiles->find(*world, item, at, kInvalidEntity, {.index = &m_claims, .self = self});
				const float				meters = metersApart(decision.position, at);
				if (pile == kInvalidEntity || meters > kWorkDistanceLimitMeters) {
					continue;
				}
				const uint32_t units = world->getComponent<ResourceStack>(pile)->quantity;
				const uint32_t claimed = m_claims.sourceClaimed(ClaimTarget::worldKey(key), item, self);
				if (units <= claimed) {
					continue;
				}
				const bool canFetch = someoneCanFetch(fetchers, key, at, false);
				if (!canFetch && !mayHaveWayHimself(key, at)) {
					continue;
				}
				if (canFetch || !isRefusedToSomebody(key)) {
					lying += units - claimed;
					if (covered()) {
						return lying;
					}
				} else {
					ownPiles.push_back({.key = key, .at = at, .units = units - claimed, .meters = meters});
				}
			}
		}
		std::erase_if(ownWaysAsked, [this](const auto& asked) { return !world->isAlive(asked.first.first); });
		if (ownPiles.empty()) {
			ownWaysAsked.erase({decision.entity, item});
			return lying;
		}
		// Those he had a way to last time come first, as a short walk tells of them; then whichever was asked about longest ago,
		// so that those the steps don't reach at one count have their turn at another; and of those the nearest.
		auto& asked = ownWaysAsked[{decision.entity, item}];
		for (OwnPile& pile : ownPiles) {
			if (const auto last = asked.find(pile.key); last != asked.end()) {
				pile.last = last->second;
			}
		}
		std::ranges::sort(ownPiles, [](const OwnPile& one, const OwnPile& other) {
			return std::tuple(!one.last.hadWay, one.last.count, one.meters, one.key) <
				   std::tuple(!other.last.hadWay, other.last.count, other.meters, other.key);
		});
		asked.clear();
		for (const OwnPile& pile : ownPiles) {
			asked.emplace(pile.key, pile.last);
		}
		// One who found no way may have been walled off from the pile and him both, so his own is looked for, past the walls
		// he knows and past those each of them knows, by the doors he knows himself. The walk over his own ground is kept from one
		// pile to the next.
		std::size_t									   walkSteps = kOwnWaySteps;
		std::vector<std::pair<const Memory*, WayLook>> looks;
		const auto									   hasWalk = [&](const Memory& knowsWalls, world::WorldPoint at) -> std::optional<bool> {
			auto look = std::ranges::find(looks, &knowsWalls, &std::pair<const Memory*, WayLook>::first);
			if (look == looks.end()) {
				look = looks.emplace(looks.end(), &knowsWalls, waysFrom(decision.position, decision.entity));
			}
			look->second.lookFor({at});
			switch (look->second.goOn({&knowsWalls.knownSegments, &decision.memory.knownOpenings}, decision.position, walkSteps)) {
				case WayLook::Progress::Looking:
					return std::nullopt;
				case WayLook::Progress::Done:
					return look->second.noWayTo().empty();
				default:
					return false;
			}
		};
		// None when the steps are too few to tell.
		const auto hasWayHimself = [&](const OwnPile& pile) -> std::optional<bool> {
			bool isOwnFound = false;
			for (auto [colonist, reach, memory, member] : world->view<SourceReachMemo, Memory, ColonyMember>()) {
				if (!reach.hasVerdict(pile.key)) {
					continue;
				}
				if (!isOwnFound) {
					if (const std::optional<bool> own = hasWalk(decision.memory, pile.at); own != true) {
						return own;
					}
					isOwnFound = true;
				}
				if (const std::optional<bool> theirs = hasWalk(memory, pile.at); theirs != true) {
					return theirs;
				}
			}
			return true;
		};
		++ownWayCounts;
		bool isOtherAsked = false; // of those he had no way to last time
		for (const OwnPile& pile : ownPiles) {
			// Too few steps to tell leave the pile out for now: counted, one he can't get to would stop the cutting for good.
			const std::optional<bool> hasWay = hasWayHimself(pile);
			// One that had none left to it keeps its turn. The first of the others has had its turn even so.
			if (hasWay.has_value() || pile.last.hadWay || !isOtherAsked) {
				asked[pile.key] = {.hadWay = hasWay.value_or(false), .count = ownWayCounts};
			}
			isOtherAsked = isOtherAsked || !pile.last.hadWay;
			if (!hasWay.has_value()) {
				break;
			}
			if (*hasWay) {
				lying += pile.units;
				if (covered()) {
					break;
				}
			}
		}
		return lying;
	}

	uint32_t AIDecisionSystem::stillToCut(const ChainDecision& decision, const GoalTask& root, uint32_t item, bool leaves) {
		std::optional<StorageLevel> level;
		if (root.owner == GoalOwner::StorageGoalSystem) {
			level = m_needs.of(*world, root.id, item).storage;
		}
		// What is cut for a category's minimum may be any of its items: whatever there is of the others meets it too, whether or
		// not anything is left that yields them.
		const bool ofCategory = level.has_value() && level->categoryMinimum > 0;
		const auto isOther = [&](uint32_t each) {
			const auto* definition = ofCategory && each != item ? m_registry.getDefinitionById(each) : nullptr;
			return definition != nullptr && definition->category == level->category;
		};
		GoodsAbout& about = m_needs.goodsAbout;
		if (!leaves && std::ranges::none_of(about.cutsLeft, [&](const GoodsAbout::CutLeft& cut) {
				return cut.cutter != decision.entity && (cut.item == item || isOther(cut.item));
			})) {
			return std::numeric_limits<uint32_t>::max();
		}
		// Read by value: asking for another item moves the shortfalls. Crafts and sites have what there is first, as work for
		// them outranks stocking.
		struct Reading {
			uint32_t supplying = 0;
			uint32_t stocking = 0;
		};
		const auto stillShort = [&](uint32_t each) {
			CutShortfall& shortfall = cutShortfallOf(decision, each);
			if (leaves && !shortfall.lying.has_value()) {
				shortfall.lying = countLying(decision, shortfall);
			}
			const uint32_t there = shortfall.coming + (leaves ? *shortfall.lying : 0U);
			const uint32_t left = there - std::min(there, shortfall.supplying);
			return Reading{
				.supplying = shortfall.supplying - std::min(shortfall.supplying, there),
				.stocking = shortfall.stocking - std::min(shortfall.stocking, left)
			};
		};
		const Reading its = stillShort(item);
		if (root.owner != GoalOwner::StorageGoalSystem) {
			return its.supplying;
		}
		if (!ofCategory) {
			return its.stocking;
		}
		const ClaimExclusion self{.colonist = decision.entity};
		// By place, as counting another moves them.
		const auto supplyOf = [&](uint32_t each) {
			const auto counted = std::ranges::find_if(about.supplies, [&](const GoodsAbout::Supply& supply) {
				return supply.item == each && supply.withLoose == leaves;
			});
			if (counted != about.supplies.end()) {
				return static_cast<std::size_t>(counted - about.supplies.begin());
			}
#ifdef DEVELOPMENT_BUILD
			++about.suppliesCounted;
#endif
			GoodsAbout::Supply supply{.item = each, .withLoose = leaves};
			uint32_t		   asked = 0;
			for (const uint64_t goalId : storageRoots) {
				supply.asked.push_back(m_needs.left(*world, m_claims, goalId, each, NeedBasis::Harvest, self));
				asked += supply.asked.back();
				if (const auto near = m_needs.of(*world, goalId, each).storage; near.has_value()) {
					supply.ownAsked += near->ownShortage(arrivingAt(m_claims, m_registry, *near, goalId, each, self));
				}
			}
			supply.met = asked > 0 ? asked - std::min(asked, stillShort(each).stocking) : 0U;
			about.supplies.push_back(std::move(supply));
			return about.supplies.size() - 1;
		};
		const auto itemsAbout = [&] {
			std::vector<uint32_t> found;
			const auto			  add = [&found](uint32_t each) {
				if (std::ranges::find(found, each) == found.end()) {
					found.push_back(each);
				}
			};
			for (const GoodsAbout::CutLeft& cut : about.cutsLeft) {
				add(cut.item);
			}
			uint64_t stamp = 0;
			for (const queries::KnownStorageContainer& stored : storageContainers(stamp)) {
				add(stored.item);
			}
			for (const uint64_t goalId : storageRoots) {
				m_claims.forEachItemInFlight(goalId, self, add);
			}
			if (leaves) {
				for (auto [holder, inventory, member] : world->view<Inventory, ColonyMember>()) {
					if (holdsArmful(inventory)) {
						add(m_registry.getDefNameId(inventory.leftHand->defName));
					}
				}
				for (auto [colonist, memory, member] : colonyMemories(*world)) {
					std::ranges::for_each(memory.definitionsWith(assets::CapabilityType::Carryable), add);
				}
			}
			return found;
		};
		const std::size_t own = supplyOf(item);
		if (!about.supplies[own].metByOthers.has_value()) {
			std::optional<std::vector<uint32_t>>& items = about.items[leaves ? 1 : 0];
			if (!items.has_value()) {
				items = itemsAbout();
			}
			uint32_t metByOthers = 0;
			for (const uint32_t other : *items) {
				if (!isOther(other)) {
					continue;
				}
				const GoodsAbout::Supply& supply = about.supplies[supplyOf(other)];
				// What a storage container wants of the other and not of this one has those goods first.
				uint32_t elsewhere = 0;
				for (std::size_t at = 0; at < storageRoots.size(); ++at) {
					elsewhere += supply.asked[at] - std::min(supply.asked[at], about.supplies[own].asked[at]);
				}
				metByOthers += supply.met - std::min(supply.met, elsewhere);
			}
			about.supplies[own].metByOthers = metByOthers;
		}
		// The item's own minimum only the item meets, and what there is of it meets those of all the roots together once.
		const uint32_t ownShort = std::min(
			level->ownShortage(arrivingAt(m_claims, m_registry, *level, root.id, item, self, &decision.currentTask)),
			netOfOwnCargo(about.supplies[own].ownAsked, about.supplies[own].met)
		);
		return std::max(std::min(ownShort, its.stocking), netOfOwnCargo(its.stocking, *about.supplies[own].metByOthers));
	}

	void AIDecisionSystem::offerWorkFor(const ChainDecision& decision, std::size_t workIndex, const GoalTask& goal, DecisionTrace& trace) {
		const assets::WorkEntry& work = library->work[workIndex];
		const WorkChains&		 resolved = workChains[workIndex];
		const bool				 offered = goal.status == GoalStatus::Available ||
								 ((resolved.bringsGoods || resolved.crafts) && goal.status == GoalStatus::Blocked && !goal.parentGoalId.has_value());
		// Work that goes first is none of his while he has goods to deliver, in hand or put aside for a need.
		if (!offered || (work.goesFirst && (taskCargo(decision.currentTask) > 0 || !decision.currentTask.load.empty()))) {
			return;
		}
		const GoalTaskRegistry& goals = GoalTaskRegistry::Get();
		const GoalTask*			root = goals.getGoal(goals.rootOf(goal.id));
		if (root == nullptr || root->status == GoalStatus::NowhereToStand) {
			return;
		}
		// Marked work works the marks of its own kind.
		if (work.mark.has_value() && (!goal.marked.has_value() || goal.marked->kind != work.mark->handle)) {
			return;
		}
		const auto offerFor = [&](uint32_t item) {
			const std::size_t first = trace.options.size();
			offerWork(decision, workIndex, goal, *root, item, trace);
			settleWorkRows(decision, first, goal, *root, item, trace);
		};
		const bool stocking = goal.owner == GoalOwner::StorageGoalSystem;
		if (!work.sourceCarried && !stocking && goal.acceptedDefNameIds.empty()) {
			// A pile pickup or a withdraw for a goal naming no item has nothing to fetch.
			const bool fetchesItems = resolved.withdraws || resolved.gatheringLeg == GatheringLeg::Pile;
			if (fetchesItems && goal.yieldDefNameId == 0) {
				return;
			}
			offerFor(goal.yieldDefNameId);
			return;
		}
		collectWorkItems(decision, resolved, work.sourceCarried, goal);
		for (const uint32_t item : workItems) {
			offerFor(item);
		}
	}

	void AIDecisionSystem::settleWorkRows(
		const ChainDecision& decision,
		std::size_t			 firstOption,
		const GoalTask&		 goal,
		const GoalTask&		 root,
		uint32_t			 item,
		DecisionTrace&		 trace
	) {
		for (EvaluatedOption& option : std::span(trace.options).subspan(firstOption)) {
			settleWorkRow(decision, goal, root, item, option);
		}
	}

	void AIDecisionSystem::settleWorkRow(
		const ChainDecision& decision, const GoalTask& goal, const GoalTask& root, uint32_t item, EvaluatedOption& option
	) {
		ChainOffer& offer = chainOffers[option.chainOffer];
		option.row = workRowOf(
			{.work = offer.work,
			 .goal = goal,
			 .root = root,
			 .item = item,
			 .source = offer.source.resolved() ? offer.source.defNameId : option.targetDefNameId.value_or(0U)}
		);
		// What he carries is still offered with its row off, but no longer goes first.
		offer.goesFirst = library->work[offer.work.index].goesFirst &&
						  !(decision.priorities != nullptr && decision.priorities->settings[option.row.index].forbidden);
		if (decision.priorities != nullptr) {
			option.workPriorityBonus = priorityPointsOf(decision, offer, option.row);
		}
	}

	void AIDecisionSystem::offerOwnedHauls(const ChainDecision& decision, std::size_t workIndex, DecisionTrace& trace) {
		const auto* storage = world->tryGetSystem<StorageGoalSystem>();
		if (storage == nullptr || storage->ownedHauls().empty()) {
			return;
		}
		const assets::WorkEntry& work = library->work[workIndex];
		const WorkChains&		 resolved = workChains[workIndex];
		const ClaimExclusion	 self{.colonist = decision.entity};
		const ChainGoal&		 running = decision.currentTask.chain.goal;
		OpenStorage				 open(*world, m_registry, m_storageContainerRooms, m_claims, self, &running);
		struct Haul {
			ChainTarget					  source;
			EntityID					  owner = kInvalidEntity;
			std::vector<OpenStorage::Way> ways;
			float						  score = 0.0F;
			double						  waitedHours = 0.0;
		};
		// Brings storageContainerKnowledge up to date.
		uint64_t stamp = 0;
		(void)storageContainers(stamp);
		const auto&		  tuning = assets::PriorityConfig::Get();
		std::vector<Haul> hauls;
		for (const OwnedHaul& each : storage->ownedHauls()) {
			const bool loose = each.from.place == ItemPlace::Pile;
			// The list is as old as the last poll, so what it says is asked again.
			if (loose == resolved.withdraws || !isStillToHaul(*world, each) ||
				m_claims.useHolder(ClaimTarget::entity(each.item), self).has_value()) {
				continue;
			}
			const EntityID					 owner = ownerOf(*world, each.item);
			const std::optional<ChainTarget> source = targetOfItem(*world, m_registry, owner, each.item, each.from);
			if (!source.has_value() || metersApart(decision.position, source->position) > kWorkDistanceLimitMeters) {
				continue;
			}
			const uint32_t item = source->item;
			const bool	   known = loose ? decision.memory.getWorldEntity(*source->thing()) != nullptr
										 : isKnownAt(*world, m_registry, storageContainerKnowledge, each.from, item);
			if (!known || liftForWork(decision, item) == 0) {
				continue;
			}
			std::vector<OpenStorage::Way> ways = open.waysFor(each.item, loose ? kInvalidEntity : each.from.holder, each.choices);
			std::erase_if(ways, [&](const OpenStorage::Way& way) {
				return !isInHaulingReach(way.choice.meters, way.choice.isShort) || switchedOff(decision, workIndex, *way.root, *way.root, item);
			});
			if (ways.empty()) {
				continue;
			}
			const StorageChoice& best = ways.front().choice;
			const auto			 level = m_storageContainerRooms.priority(*world, m_registry, best.container, item);
			const double		 waited = loose ? hoursWaited(world->getComponent<ResourceStack>(each.from.holder), decision.now) : 0.0;
			const float trip = metersApart(decision.position, source->position) + best.meters;
			const float walk = loadWalk.has_value() ? loadWalk->addedBy(trip, destinationOf(*ways.front().root).position) : trip;
			// What its option scores, so that the one offered is the one he would pick of them all.
			const float score = static_cast<float>(static_cast<int>(level.value_or(StoragePriority::Low)) * tuning.getStoragePriorityWeight()) +
								(best.isShort ? tuning.calculateBelowMinimumBonus(best.missingShare) : 0.0F) + tuning.calculateWaitingBonus(waited) +
								tuning.calculateDistanceFactor(walk);
			hauls.push_back({.source = *source, .owner = owner, .ways = std::move(ways), .score = score, .waitedHours = waited});
		}
		std::ranges::sort(hauls, {}, [](const Haul& haul) { return std::tuple(-haul.score, haul.source.uniqueItem); });
		bool found = false;
		for (const Haul& haul : hauls) {
			const bool his = running.uniqueItem == haul.source.uniqueItem;
			// With no way to the thing no container is any help.
			if (!his && (found || !chainRouteEnd(decision, haul.source).has_value())) {
				continue;
			}
			const uint32_t item = haul.source.item;
			for (const OpenStorage::Way& way : haul.ways) {
				ChainOffer offer{.chain = work.chain.handle, .kind = ChainEntryKind::Work, .work = {static_cast<uint32_t>(workIndex)}};
				offer.missingShare = way.choice.missingShare;
				offer.waitedHours = haul.waitedHours;
				offer.source = haul.source;
				offer.destination = destinationOf(*way.root);
				offer.goal = {
					.goalId = way.root->id,
					.rootGoalId = way.root->id,
					.item = item,
					.quantity = 1,
					.refills = way.choice.isShort,
					.stocks = true,
					.uniqueItem = haul.source.uniqueItem,
					.owner = haul.owner,
				};
				EvaluatedOption option;
				option.chainGoalId = way.root->id;
				option.chainItem = item;
				option.namesSource = true;
				option.tier = work.rung;
				readAs(option, resolved.texts[static_cast<std::size_t>(*workRootOf(*way.root))].label);
				offerChain(decision, std::move(offer), option, way.root->id, trace);
				if (trace.options.back().status != OptionStatus::Available) {
					trace.options.pop_back();
					chainOffers.pop_back();
					continue;
				}
				found = true;
				settleWorkRows(decision, trace.options.size() - 1, *way.root, *way.root, item, trace);
				break;
			}
		}
	}

	void AIDecisionSystem::offerMarkedWork(const ChainDecision& decision, std::size_t workIndex, DecisionTrace& trace) {
		// The marks are read nearest first and the walk stops once no mark farther could outrank the best option found
		// (markScoreCeiling), so of thousands he offers the few that could be his pick. A tie is offered, the pick among equal
		// scores being the lower goal id (higherPriority). The running mark and the creatures, who walk, are offered first, and
		// a part-cut mark, which the ceiling leaves out, before the walk that would come to it. No mark past
		// kWorkDistanceLimitMeters of him is offered but the running one.
		const assets::WorkEntry& work = library->work[workIndex];
		const WorkChains&		 resolved = workChains[workIndex];
		const GoalTaskRegistry&	 goals = GoalTaskRegistry::Get();
		assert(work.mark.has_value() && "the loader gives every marked entry its kind");
		const float skill = resolved.skill != nullptr ? static_cast<float>(SkillBonus::of(world->getComponent<Skills>(decision.entity), *resolved.skill).bonus)
													  : 0.0F;
		// A mark's tier is its work's rung, or committed_work under a build or craft root: the higher of the two bounds it.
		const uint8_t highestTier = std::min(work.rung, m_rungs.committedWork);

		struct Best {
			uint8_t	 tier = 0;
			float	 score = 0.0F;
			uint64_t goalId = 0;
		};
		std::optional<Best> best;
		const auto			offer = [&](const GoalTask& goal) {
			   const std::size_t first = trace.options.size();
			   offerWorkFor(decision, workIndex, goal, trace);
			   // Only a row selection takes without another test can stand for the best (checkRow). Ranking it here ranks it
			   // as the decision will.
			   for (std::size_t index = first; index < trace.options.size(); ++index) {
				   EvaluatedOption& option = trace.options[index];
				   if (option.status != OptionStatus::Available || !option.targetReachable) {
					   continue;
				   }
				   rankChainOption(option, decision.currentTask);
				   if (!best.has_value() || option.tier < best->tier ||
					   (option.tier == best->tier && (option.score > best->score || (option.score == best->score && goal.id < best->goalId)))) {
					   best = Best{.tier = option.tier, .score = option.score, .goalId = goal.id};
				   }
			   }
		};
		// Whether a mark that scores at most `most` loses to the best; `goalId` breaks an equal score, 0 for none.
		const auto outranked = [&](float most, uint64_t goalId) {
			return best.has_value() && (best->tier < highestTier || (best->tier == highestTier && (most < best->score || (most == best->score && goalId != 0 && best->goalId < goalId))));
		};
		// The query reads only a thing he remembers as what the work takes (QueryEvaluator's considerMarked).
		const uint32_t taken = 1U << static_cast<uint32_t>(resolved.carriesOff ? assets::CapabilityType::Carryable : assets::CapabilityType::Harvestable);
		const auto	   canTake = [&](const GoalTask& goal) {
			// A crate, which its goal names, is for the work that looks for no source, once he has seen it there.
			if (goal.destinationEntity != kInvalidEntity) {
				return !work.source.has_value() && decision.memory.knowsCrate(goal.destinationEntity, std::get<PlaceKey>(goal.marked->key));
			}
			const KnownWorldEntity* known = decision.memory.getWorldEntity(std::get<PlaceKey>(goal.marked->key));
			return known != nullptr && (known->capabilityMask & taken) != 0;
		};

		uint64_t			 running = 0;
		const ChainProgress& progress = decision.currentTask.chain;
		if (progress.active() && progress.entryKind == ChainEntryKind::Work && progress.work.valid() && progress.work.index == workIndex) {
			if (const GoalTask* goal = goals.getGoal(progress.goal.goalId); goal != nullptr && goal->type == GoalType::Marked) {
				running = goal->id;
				const auto* creature = std::get_if<AnimalKey>(&goal->marked->key);
				if (creature == nullptr || world->liveAnimals().find(*creature) != kInvalidEntity) {
					offer(*goal);
				}
			}
		}
		goals.forEachMarkedCreature(work.mark->handle, [&](const GoalTask& goal) {
			// None for one not simulated, which is offered to nobody.
			const world::WorldPoint creature = placeOf(*world, world->liveAnimals().find(std::get<AnimalKey>(goal.marked->key)));
			if (goal.id != running && creature.isSomewhere() && metersApart(decision.position, creature) <= kWorkDistanceLimitMeters) {
				offer(goal);
			}
		});
		std::vector<const GoalTask*> begun;
		if (const auto* marks = cutWork != nullptr ? world->tryGetSystem<MarkSystem>() : nullptr) {
			for (const auto& [thing, done] : cutWork->all()) {
				const Mark*		mark = marks->registry().find(thing);
				const GoalTask* goal = mark != nullptr ? goals.getGoal(mark->goalId) : nullptr;
				if (goal != nullptr && goal->id != running && goal->marked->kind == work.mark->handle && canTake(*goal)) {
					begun.push_back(goal);
				}
			}
		}
		// One walk for each mark bonus and priority among them, what they add most to first, so what he favors sets the score
		// the rest must reach; and of one pair, a walk from where he stands and one from each tool he would go for first.
		readMarkGroups(decision, workIndex);
		for (auto first = markGroups.cbegin(); first != markGroups.cend();) {
			const float						 markBonus = first->markBonus;
			const float						 priority = first->priority;
			const std::optional<std::size_t> tool = first->tool;
			const queries::WayPoint			 from = tool.has_value() ? toolsToGet[*tool].through : queries::WayPoint{.position = decision.position};
			const auto last = std::find_if(first, markGroups.cend(), [&](const TakenMarkGroup& each) {
				return each.markBonus != markBonus || each.priority != priority || each.tool != tool;
			});
			const auto takes = [&](MarkedPlaceGroup group) { return std::find(first, last, TakenMarkGroup{group, markBonus, priority, tool}) != last; };
			for (const GoalTask* goal : begun) {
				const world::WorldPoint at = placeKeyCentre(std::get<PlaceKey>(goal->marked->key));
				if (takes(*MarkedPlaceGroup::of(*goal)) && from.meters + metersApart(from.position, at) <= kWorkDistanceLimitMeters) {
					offer(*goal);
				}
			}
			goals.forEachMarkedPlaceNearestFirst(work.mark->handle, from.position, takes, [&](const GoalTask& goal, float metersFrom) {
				const float meters = from.meters + metersFrom;
				const float most = markScoreCeiling(skill, meters, markBonus, priority);
				if (meters > kWorkDistanceLimitMeters || outranked(most, 0)) {
					return false;
				}
#ifdef DEVELOPMENT_BUILD
				++marksRead;
#endif
				// What he carries off is scored by the way on to its spot too, which a mark farther off may have less of: it
				// passes this mark over, and never ends the walk.
				const float metersOn = leastMetersOn(resolved, goal);
				const float itsMost = metersOn > 0.0F ? markScoreCeiling(skill, meters + metersOn, markBonus, priority) : most;
				if (goal.id != running && std::ranges::find(begun, &goal) == begun.end() && !outranked(itsMost, goal.id) && canTake(goal)) {
					offer(goal);
				}
				return true;
			});
			first = last;
		}
	}

	void AIDecisionSystem::collectWorkItems(const ChainDecision& decision, const WorkChains& resolved, bool carriesIn, const GoalTask& goal) {
		workItems.clear();
		// Work that fetches goods fetches only what can be carried.
		const auto take = [&](uint32_t item) {
			if (item != 0 && std::ranges::find(workItems, item) == workItems.end() &&
				(!resolved.fetches || m_registry.hasCapability(item, assets::CapabilityType::Carryable))) {
				workItems.push_back(item);
			}
		};
		// A carry-in is offered for each shared item he carries, in item id order, whatever the goal names (a craft's goal names no
		// item: its station's recipe says what it still needs); the root's need decides whether it wants it.
		if (carriesIn) {
			const auto note = [&](const ItemStack& stack) {
				if (stack.quantity > 0 && mayTake(*world, kInvalidEntity, stack.uniqueItem)) {
					take(m_registry.getDefNameId(stack.defName));
				}
			};
			for (const std::optional<ItemStack>& hand : {decision.inventory.leftHand, decision.inventory.rightHand}) {
				if (hand.has_value()) {
					note(*hand);
				}
			}
			for (const ItemStack& stack : decision.inventory.items) {
				note(stack);
			}
			std::ranges::sort(workItems);
			return;
		}
		for (const uint32_t item : goal.acceptedDefNameIds) {
			take(item);
		}
		// A storage container's category rules take any item of their categories: a pickup fetches each item he remembers
		// loose of any of them, in item id order, so the walk is over what he knows lies about, never every item a category
		// could hold. A withdraw from another storage container fetches what the goal lists alone, which is what its rules name
		// and what a category short of its minimum could draw from storage.
		if (goal.owner != GoalOwner::StorageGoalSystem || goal.acceptedCategories.empty() || resolved.withdraws || !resolved.fetches) {
			return;
		}
		const std::size_t named = workItems.size();
		for (const uint32_t item : decision.memory.definitionsWith(assets::CapabilityType::Carryable)) {
			const assets::AssetDefinition* definition = m_registry.getDefinitionById(item);
			if (definition != nullptr && std::ranges::find(goal.acceptedCategories, definition->category) != goal.acceptedCategories.end()) {
				take(item);
			}
		}
		std::sort(workItems.begin() + static_cast<std::ptrdiff_t>(named), workItems.end());
	}

	void AIDecisionSystem::readGathered(const Task& task) {
		gathered = {};
		const auto read = [&](const auto& claims) {
			for (const Claim& claim : claims) {
				if (claim.kind() != ClaimKind::InFlight || std::ranges::find(gathered.kinds, claim.itemDefNameId()) != gathered.kinds.end() ||
					!gathersFor(task, claim.target().goalId(), claim.itemDefNameId())) {
					continue;
				}
				const GoalTask* root = GoalTaskRegistry::Get().getGoal(claim.target().goalId());
				if (root != nullptr && root->owner == GoalOwner::StorageGoalSystem) {
					gathered.root = root->id;
					gathered.kinds.push_back(claim.itemDefNameId());
				}
			}
		};
		read(task.claims);
		for (const SuspendedWork& record : task.load) {
			read(record.claims);
		}
	}

	float AIDecisionSystem::coveredShare(const ChainDecision& decision, const GoalTask& root, uint32_t item) {
		const ClaimExclusion self{.colonist = decision.entity};
		float				 share = 0.0F;
		const auto			 covers = [&](uint32_t kind) {
			  const StorageLevel level = m_needs.of(*world, root.id, kind).storage.value_or(StorageLevel{});
			  const uint32_t	 left = level.shortage(arrivingAt(m_claims, m_registry, level, root.id, kind, self, &decision.currentTask));
			  if (netOfOwnCargo(left, carriedToward(*world, decision.currentTask, decision.inventory, m_registry, root.id, kind)) > 0) {
				  return false;
			  }
			  share = std::max(share, level.missingShare(arrivingAt(m_claims, m_registry, level, root.id, kind, self)));
			  return true;
		};
		return covers(item) && std::ranges::all_of(gathered.kinds, covers) ? share : 0.0F;
	}

	void AIDecisionSystem::rankGatheringLegs(const ChainDecision& decision, std::size_t firstOffer, DecisionTrace& trace) {
		if (!gathersAny) {
			return;
		}
		const Task& task = decision.currentTask;
		const float margin = keepMarginMeters() * decision.secondsPerMeter;
		// As much of the source now as he would with his load down.
		const auto liftsAllHeWould = [&](const ChainOffer& offer) {
			const uint32_t all = offer.quantityBeforeLift.value_or(offer.goal.quantity);
			return offer.goal.quantity >= all ||
				   (addsToLoad(offer) && offer.goal.quantity >= liftOnceDelivered(decision, gathered.kinds.front(), offer.goal.item));
		};
		std::optional<std::pair<uint64_t, uint32_t>> walksToPileOf; // root and item
		supplyLegs.clear();
		for (std::size_t at = 0; at < trace.options.size(); ++at) {
			EvaluatedOption& option = trace.options[at];
			if (option.chainOffer >= chainOffers.size() || option.chainOffer < firstOffer || !chainOffers[option.chainOffer].gatheringLeg) {
				continue;
			}
			const ChainOffer& offer = chainOffers[option.chainOffer];
			const uint64_t	  root = offer.goal.rootGoalId;
			const uint32_t	  item = offer.goal.item;
			if (offer.gatheringLeg == GatheringLeg::CarryIn) {
				const EntityID					into = offer.destination.entity();
				const std::optional<GoodsBound> bound = offer.goal.stocks ? boundForStorage(task, item) : std::nullopt;
				// While what others bring covers its minimum, the rest of a load shared out there is none of its own.
				const bool pulledForIt = bound.has_value() && bound->pulledFrom != kInvalidEntity && bound->boundFor == into &&
										 (offer.missingShare > 0.0F || storageLevelOf(*world, m_registry, into, item).shortage() == 0);
				option.gatheringRank = gatheringRank(
					GatheringLeg::CarryIn,
					{.deliveryChosen = pulledForIt || (deliveringTo(task, root, item) &&
													   (deliveryDestination(task) == static_cast<uint64_t>(into) ||
														recordToAdopt(task, offer.goal, into) != nullptr))}
				);
			} else if (option.status == OptionStatus::Available && offer.trip.has_value()) {
				// The leg he is on holds unless another beats it by more than the in-progress margin, as the cut his query
				// keeps does.
				const bool	headingThere = chainMatches(offer, task) && !task.chain.goodsTaken;
				const float nearer = headingThere ? margin : 0.0F;
				const float mayAdd = headingThere ? offer.supply->keptMarginSeconds : 0.0F;
				if (headingThere && offer.gatheringLeg == GatheringLeg::Pile) {
					walksToPileOf = std::pair(root, item);
				}
				supplyLegs.push_back({
					.root = root,
					.item = item,
					.trip = *offer.trip,
					.secondsPerUnit = tripCostPerUnit(*offer.trip, nearer),
					.joins = joinsLoad(*offer.trip, mayAdd) && liftsAllHeWould(offer),
					.cuts = offer.gatheringLeg == GatheringLeg::Cut,
					.option = at,
				});
			}
		}
		// Several kinds go in together: one that another storage container would score better for still goes where the rest do.
		if (gathered.kinds.size() > 1) {
			for (const uint32_t kind : gathered.kinds) {
				const auto goesWithTheRest = [&](const EvaluatedOption& option) {
					return bringsToStorage(option, kind) && addsToLoad(chainOffers[option.chainOffer]);
				};
				if (std::ranges::none_of(trace.options, goesWithTheRest)) {
					continue;
				}
				for (EvaluatedOption& option : trace.options) {
					if (bringsToStorage(option, kind) && !addsToLoad(chainOffers[option.chainOffer])) {
						option.gatheringRank = kGatheringRankDearerSource;
					}
				}
			}
		}
		const auto rootAndItem = [](const SupplyLeg& leg) { return std::pair(leg.root, leg.item); };
		std::ranges::sort(supplyLegs, {}, rootAndItem);
		for (std::size_t first = 0; first < supplyLegs.size();) {
			const auto		 rest = std::span(supplyLegs).subspan(first);
			const auto		 legs = std::span(rest.begin(), std::ranges::upper_bound(rest, rootAndItem(rest.front()), {}, rootAndItem));
			const float		 most = mostWanted<SupplyLeg>(legs, legs.front().root, legs.front().item);
			for (SupplyLeg& leg : legs) {
				leg.weighedPerUnit = weighedCostPerUnit(leg.trip, leg.secondsPerUnit, most);
			}
			// The cheapest first, with goods in hand after those that add no more than they may to the walk in; of two that cost
			// the same, goods already harvested, then the one offered first.
			std::ranges::sort(legs, {}, [](const SupplyLeg& leg) { return std::tuple(!leg.joins, leg.weighedPerUnit, leg.cuts, leg.option); });
			const SupplyLeg& cheapest = legs.front();
			const bool		 hasSome = gathersFor(task, cheapest.root, cheapest.item);
			const bool		 gathering = hasSome || addsToLoad(chainOffers[trace.options[cheapest.option].chainOffer]);
			// With goods in hand he adds more only from a source that adds little enough to his walk in, and costs no more now than
			// coming back for it would. While he walks to another pile, a source of what he holds is taken as the in-progress
			// margin farther off: a step toward the pile may be one toward that source too, and would turn him.
			const bool	turnsHim = hasSome && walksToPileOf.has_value() && *walksToPileOf != rootAndItem(cheapest);
			const float nowPerUnit = turnsHim ? tripCostPerUnit(cheapest.trip, -margin) : cheapest.secondsPerUnit;
			const bool	worthIt =
				!gathering ||
				(cheapest.joins && (!turnsHim || joinsLoad(cheapest.trip, -margin)) &&
				 queries::costsNoMore(nowPerUnit, returnTripPerUnit(decision, cheapest.root, cheapest.item, firstOffer, trace)));
			for (std::size_t at = 0; at < legs.size(); ++at) {
				// Another kind he had better come back for is still work to weigh against what he could add.
				const bool		 taken = at == 0 && (worthIt || !hasSome);
				EvaluatedOption& option = trace.options[legs[at].option];
				// Setting out, a cut whose row he puts before every cheaper source's is weighed against them by score, as any two
				// kinds of work are.
				const auto cheaperLegs = legs.first(at);
				const bool putFirst = !hasSome && legs[at].cuts && std::ranges::all_of(cheaperLegs, [&](const SupplyLeg& cheaper) {
					return option.workPriorityBonus > trace.options[cheaper.option].workPriorityBonus;
				});
				option.gatheringRank =
					gatheringRank(*chainOffers[option.chainOffer].gatheringLeg, {.topsUp = at == 0 && worthIt && gathering, .dearer = !taken && !putFirst});
			}
			first += legs.size();
		}

		// A category short of its minimum is filled by any of its items: by one short of its own minimum before the rest, and
		// else by whichever costs him least. What one item's sources cost against each other is settled above.
		struct CategoryLeg {
			uint64_t			 root = 0;
			assets::ItemCategory category = assets::ItemCategory::None;
			bool				 itemShort = false; // of its own minimum
			bool				 hasSome = false;	// in the load he gathers, its sources ranked above
			bool				 joins = false;		// the load he gathers
			bool				 cuts = false;
			std::optional<float> weighedPerUnit; // none for a pull or more of what he has, weighed against nothing else here
			float				 secondsPerUnit = 0.0F;
			std::size_t			 option = 0;
		};
		std::vector<CategoryLeg> categoryLegs;
		const ClaimExclusion	 self{.colonist = decision.entity};
		for (std::size_t at = 0; at < trace.options.size(); ++at) {
			const EvaluatedOption& option = trace.options[at];
			if (option.status != OptionStatus::Available || option.chainOffer >= chainOffers.size() || option.chainOffer < firstOffer) {
				continue;
			}
			const ChainOffer& offer = chainOffers[option.chainOffer];
			const ChainGoal&  goal = offer.goal;
			if (!goal.refills || goal.carried || goal.uniqueItem != kInvalidEntity) {
				continue;
			}
			const bool onIt = chainMatches(offer, task);
			const bool hasSome = gathersFor(task, goal.rootGoalId, goal.item);
			if ((onIt && task.chain.goodsTaken) || (option.gatheringRank == kGatheringRankDearerSource && !hasSome)) {
				continue;
			}
			const auto level = m_needs.of(*world, goal.rootGoalId, goal.item).storage;
			if (!level.has_value() || level->categoryMinimum == 0) {
				continue;
			}
			const Moving arriving = arrivingAt(m_claims, m_registry, *level, goal.rootGoalId, goal.item, self, &task);
			CategoryLeg	 leg{
				 .root = goal.rootGoalId,
				 .category = level->category,
				 .itemShort = level->ownShortage(arriving) > claimedCargo(task, goal.rootGoalId, goal.item),
				 .hasSome = hasSome,
				 .joins = option.gatheringRank == kGatheringRankTopUp,
				 .cuts = workChains[offer.work.index].cutsSource,
				 .option = at
			 };
			if (offer.trip.has_value() && !workChains[offer.work.index].withdraws && !hasSome) {
				leg.secondsPerUnit = tripCostPerUnit(*offer.trip, onIt ? margin : 0.0F);
				leg.weighedPerUnit = leg.secondsPerUnit;
			}
			categoryLegs.push_back(leg);
		}
		std::ranges::sort(categoryLegs, {}, [](const CategoryLeg& leg) { return std::tuple(leg.root, leg.category, leg.option); });
		for (std::size_t first = 0; first < categoryLegs.size();) {
			std::size_t last = first;
			while (last < categoryLegs.size() && categoryLegs[last].root == categoryLegs[first].root &&
				   categoryLegs[last].category == categoryLegs[first].category) {
				++last;
			}
			const auto legs = std::span(categoryLegs).subspan(first, last - first);
			first = last;
			const auto demote = [&](const CategoryLeg& leg) { trace.options[leg.option].gatheringRank = kGatheringRankDearerSource; };
			if (std::ranges::any_of(legs, &CategoryLeg::itemShort)) {
				for (const CategoryLeg& leg : legs) {
					if (!leg.itemShort && !leg.hasSome) {
						demote(leg);
					}
				}
				continue;
			}
			float most = 1.0F;
			for (const CategoryLeg& leg : legs) {
				most = leg.weighedPerUnit.has_value() ? std::max(most, chainOffers[trace.options[leg.option].chainOffer].trip->wanted) : most;
			}
			for (CategoryLeg& leg : legs) {
				if (leg.weighedPerUnit.has_value()) {
					leg.weighedPerUnit = weighedCostPerUnit(*chainOffers[trace.options[leg.option].chainOffer].trip, leg.secondsPerUnit, most);
				}
			}
			const auto pullsLast = std::ranges::partition(legs, [](const CategoryLeg& leg) { return leg.weighedPerUnit.has_value(); });
			const auto weighed = legs.first(legs.size() - pullsLast.size());
			std::ranges::sort(weighed, {}, [](const CategoryLeg& leg) { return std::tuple(!leg.joins, *leg.weighedPerUnit, leg.cuts, leg.option); });
			for (std::size_t at = 1; at < weighed.size(); ++at) {
				// As among one item's sources, a cut whose row he puts before every cheaper one's is left to the score.
				const bool putFirst = weighed[at].cuts && std::ranges::all_of(weighed.first(at), [&](const CategoryLeg& cheaper) {
					return trace.options[weighed[at].option].workPriorityBonus > trace.options[cheaper.option].workPriorityBonus;
				});
				if (!putFirst) {
					demote(weighed[at]);
				}
			}
		}
	}

	void AIDecisionSystem::weighTopUps(const ChainDecision& decision, std::vector<EvaluatedOption>& options) {
		if (!gathersAny) {
			return;
		}
		const Task& task = decision.currentTask;
		// The delivery his goods set out for is on offer.
		const auto deliversOn = [&](const EvaluatedOption& option, uint32_t item) {
			return bringsToStorage(option, item) &&
				   (option.gatheringRank == kGatheringRankChosenDelivery || gathersFor(task, chainOffers[option.chainOffer].goal.rootGoalId, item));
		};
		std::vector<uint32_t> goodsDelivered; // of what is on him, what deliversOn has been found for
		for (const EvaluatedOption& delivery : options) {
			// One he has chosen to walk is walked to its end (kGatheringRankChosenDelivery).
			if (delivery.status != OptionStatus::Available || delivery.chainOffer >= chainOffers.size() || delivery.gatheringRank != 0) {
				continue;
			}
			const ChainOffer& offer = chainOffers[delivery.chainOffer];
			const ChainGoal&  goal = offer.goal;
			if (!goal.stocks || offer.gatheringLeg != GatheringLeg::CarryIn) {
				continue;
			}
			const std::optional<GoodsBound> bound = boundForStorage(task, goal.item);
			const bool						gathering = gathersFor(task, goal.rootGoalId, goal.item);
			// A load for storage whose claims ended, or whose storage container takes no more, goes in as well, or a better haul
			// would have him put it down.
			if (!gathering) {
				if (!bound.has_value() || std::ranges::find(goodsDelivered, goal.item) != goodsDelivered.end()) {
					continue;
				}
				if (std::ranges::any_of(options, [&](const EvaluatedOption& option) { return deliversOn(option, goal.item); })) {
					goodsDelivered.push_back(goal.item);
					continue;
				}
			}
			const auto topsUp = [&](const EvaluatedOption& option) {
				return option.gatheringRank == kGatheringRankTopUp && option.tier == delivery.tier && option.chainOffer < chainOffers.size() &&
					   !chainOffers[option.chainOffer].carriesIn && chainOffers[option.chainOffer].goal.rootGoalId == goal.rootGoalId;
			};
			const EvaluatedOption* topUp = nullptr;
			if (gathering) {
				for (const EvaluatedOption& option : options) {
					if (topsUp(option) && (topUp == nullptr || EvaluatedOption::higherPriority(option, *topUp))) {
						topUp = &option;
					}
				}
			}
			if (topUp != nullptr) {
				// Neither the source he adds from nor one for other goods he holds goes ahead for being a leg of his trip.
				const auto asAnyOther = [](EvaluatedOption option) {
					option.gatheringRank = std::min(option.gatheringRank, int8_t{0});
					return option;
				};
				const EvaluatedOption added = asAnyOther(*topUp);
				const auto			  outscores = [&](const EvaluatedOption& other) {
					   return other.gatheringRank > 0 ? EvaluatedOption::higherPriority(asAnyOther(other), added)
													  : EvaluatedOption::higherPriority(other, added);
				};
				const auto wins = [&](const EvaluatedOption& other) {
					   return &other != topUp && other.tier == added.tier && other.chainOffer < chainOffers.size() &&
							  !chainOffers[other.chainOffer].carriesIn && outscores(other) &&
							  workOnceDelivered(decision, other, goal.item).has_value();
				};
				bool otherWins = std::ranges::any_of(options, wins);
				if (!otherWins) {
					for (const Unasked& each : unaskedMostFirst(decision, options, added.tier, &added)) {
						EvaluatedOption& other = options[each.at];
						findSourceOf(decision, *awaitingRoomOf(other), other);
						if (wins(other)) {
							otherWins = true;
							break;
						}
					}
				}
				if (!otherWins) {
					continue;
				}
				for (EvaluatedOption& option : options) {
					if (topsUp(option)) {
						option.gatheringRank = gatheringRank(*chainOffers[option.chainOffer].gatheringLeg, {.dearer = true});
					}
				}
			}
			// Every storage container that takes these goods, so that they go to the best of them and not only to the one he set
			// out for. Goods pulled out of one get here only once the one they were pulled for takes them no more. They go to one
			// that might have pulled them (mayPull) if any takes them, else to any, and back where they came from last.
			enum class Way : uint8_t { Back, AnyThatTakes, MayPull };
			const auto wayOf = [&](const EvaluatedOption& option) {
				const ChainOffer& into = chainOffers[option.chainOffer];
				if (!bound.has_value() || bound->pulledFrom == kInvalidEntity) {
					return Way::MayPull;
				}
				if (into.destination.entity() == bound->pulledFrom) {
					return Way::Back;
				}
				return into.goal.refills || isNamedByRule(*world, m_registry, into.destination.entity(), goal.item) ? Way::MayPull : Way::AnyThatTakes;
			};
			Way best = Way::Back;
			for (const EvaluatedOption& option : options) {
				if (option.tier == delivery.tier && bringsToStorage(option, goal.item)) {
					best = std::max(best, wayOf(option));
				}
			}
			// Goods gathered for a minimum go there while it is short of it, or he would gather for it again.
			const auto fillsItsMinimum = [&](const EvaluatedOption& option) {
				const ChainOffer& into = chainOffers[option.chainOffer];
				return bound.has_value() && bound->boundFor != kInvalidEntity && into.destination.entity() == bound->boundFor && into.missingShare > 0.0F;
			};
			const bool minimumFirst = std::ranges::any_of(options, [&](const EvaluatedOption& option) {
				return option.tier == delivery.tier && bringsToStorage(option, goal.item) && fillsItsMinimum(option);
			});
			for (EvaluatedOption& carryIn : options) {
				if (carryIn.tier == delivery.tier && bringsToStorage(carryIn, goal.item) && carryIn.gatheringRank == 0 &&
					(minimumFirst ? fillsItsMinimum(carryIn) : wayOf(carryIn) == best)) {
					carryIn.gatheringRank = gatheringRank(GatheringLeg::CarryIn, {.addsNoMore = true});
				}
			}
		}
	}

	std::optional<DecisionTrace::NextWork>
	AIDecisionSystem::workOnceDelivered(const ChainDecision& decision, const EvaluatedOption& option, uint32_t delivered) {
		if (option.chainOffer >= chainOffers.size()) {
			return std::nullopt;
		}
		const ChainOffer& offer = chainOffers[option.chainOffer];
		const ChainGoal&  goal = offer.goal;
		// An option with no room has had its source and its way tested only once its first target is set.
		const bool available = option.status == OptionStatus::Available && option.targetReachable;
		const bool noRoom = option.status == OptionStatus::NoRoom && offer.first.resolved();
		if (!available && !noRoom) {
			return std::nullopt;
		}
		uint32_t units = goal.quantity;
		if (offer.quantityBeforeLift.has_value()) {
			units = std::min(*offer.quantityBeforeLift, liftOnceDelivered(decision, delivered, goal.item));
		}
		if (units == 0) {
			return std::nullopt;
		}
		const std::vector<DecisionTrace::NextWork>& others = nextOfOthers(decision.entity);
		const GoalTask*								root = goal.item != 0 ? GoalTaskRegistry::Get().getGoal(goal.rootGoalId) : nullptr;
		if (root != nullptr && root->owner == GoalOwner::StorageGoalSystem) {
			const uint32_t	   brought = claimedCargo(decision.currentTask, root->id, goal.item);
			const StorageLevel level = storageLevelOf(*world, m_registry, root->destinationEntity, goal.item);
			Moving			   arriving = arrivingAt(
				m_claims, m_registry, level, root->id, goal.item, {.colonist = decision.entity}, &decision.currentTask
			);
			arriving.ofItem += brought;
			arriving.ofCategory += brought;
			for (const DecisionTrace::NextWork& next : others) {
				if (next.rootGoalId == root->id) {
					const auto* definition = m_registry.getDefinitionById(next.item);
					arriving.ofItem += next.item == goal.item ? next.units : 0U;
					arriving.ofCategory += definition != nullptr && definition->category == level.category ? next.units : 0U;
				}
			}
			if ((goal.refills ? level.shortage(arriving) : level.room(arriving)) == 0) {
				return std::nullopt;
			}
		}
		// A thing taken whole is one colonist's; a pile or a storage container is shared until its goods run out.
		const auto spokenFor = [&others](const ChainTarget& from, uint32_t left) {
			uint32_t taken = 0;
			for (const DecisionTrace::NextWork& next : others) {
				taken += next.source.resolved() && sameChainTarget(next.source, from) ? next.units : 0U;
			}
			return taken > 0 && (from.claimKind != assets::ClaimKind::SourceQuantity || taken >= left);
		};
		ChainTarget source = offer.source.resolved() ? offer.source : offer.target;
		if (source.resolved() && spokenFor(source, offer.sourceLeft)) {
			// What a refill is short of may lie at other sources than the one he would pick now.
			const assets::WorkEntry* work = offer.work.valid() ? &library->work[offer.work.index] : nullptr;
			if (!goal.refills || goal.uniqueItem != kInvalidEntity || work == nullptr || !work->source.has_value()) {
				return std::nullopt;
			}
			// Beside those the others speak for, a few may be refused him or out of reach. Past that many he counts on none.
			constexpr std::size_t	   kSourcesPassedOver = 8;
			ChainOffer				   asked = offer;
			if (asked.supply.has_value()) {
				// His load is in by then, so nothing he goes for adds to walking it in.
				asked.supply->mostAddedSeconds = std::numeric_limits<float>::infinity();
			}
			asked.topUpCarry.reset();
			asked.returnWanted.reset();
			const queries::QueryResult picked = askChainQuery(
				decision, asked, option, work->source->handle, workChains[offer.work.index].claimsOnSource, others.size() + kSourcesPassedOver,
				std::nullopt, std::nullopt, std::nullopt
			);
			const auto free = std::ranges::find_if(picked.ranked, [&](const queries::QueryCandidate& candidate) {
				const ChainTarget from = chainTargetOf(candidate);
				return !spokenFor(from, candidate.left) && chainRouteEnd(decision, from).has_value();
			});
			if (free == picked.ranked.end()) {
				return std::nullopt;
			}
			source = chainTargetOf(*free);
			units = source.claimKind == assets::ClaimKind::SourceQuantity ? std::min(units, free->left) : units;
		}
		return DecisionTrace::NextWork{.rootGoalId = goal.rootGoalId, .item = goal.item, .units = units, .source = source};
	}

	uint32_t AIDecisionSystem::liftOnceDelivered(const ChainDecision& decision, uint32_t delivered, uint32_t item) {
		const LeftOnceDelivered& left = leftOnceDelivered(decision, delivered);
		return pickupUnitsThatFit(left.carried, m_registry, item, left.cargoKg);
	}

	const AIDecisionSystem::LeftOnceDelivered& AIDecisionSystem::leftOnceDelivered(const ChainDecision& decision, uint32_t delivered) {
		const auto known = std::ranges::find(leftAfterDeliveries, delivered, &LeftOnceDelivered::delivered);
		if (known != leftAfterDeliveries.end()) {
			return *known;
		}
		Inventory				 rest = decision.forWork();
		std::vector<std::string> goods{m_registry.getDefName(delivered)};
		if (cargoClaimed(decision.currentTask, delivered) > 0) {
			// One load goes to one storage container, so all of it is down before he sets out again.
			goods.push_back(m_registry.getDefName(chainItem(decision.currentTask)));
			for (const SuspendedWork& record : decision.currentTask.load) {
				goods.push_back(m_registry.getDefName(record.itemDefNameId));
			}
		}
		const auto putDown = [&goods](const ItemStack& stack) {
			return stack.uniqueItem == kInvalidEntity && std::ranges::find(goods, stack.defName) != goods.end();
		};
		std::erase_if(rest.items, putDown);
		for (std::optional<ItemStack>* hand : {&rest.leftHand, &rest.rightHand}) {
			if (hand->has_value() && putDown(**hand)) {
				hand->reset();
			}
		}
		const float cargoKg = carriedCargoMassKg(rest, m_registry);
		leftAfterDeliveries.push_back({.delivered = delivered, .carried = std::move(rest), .cargoKg = cargoKg});
		return leftAfterDeliveries.back();
	}

	uint32_t AIDecisionSystem::roomIfHisTripEnds(const ChainDecision& decision, const GoalTask& root, uint32_t item, bool refills) {
		const Task& task = decision.currentTask;
		const bool	goesForItNext =
			decision.nextBefore.has_value() && decision.nextBefore->rootGoalId == root.id && decision.nextBefore->item == item;
		const bool endsForIt = goesForItNext || (refills && !task.chain.goal.stocks);
		if (const std::optional<uint32_t> known = readingOf(item).roomLater; known.has_value() && !endsForIt) {
			return *known;
		}
		const Inventory& carried = decision.forWork();
		const bool		 hasPackRoom = carried.freeSlots() > 0 && carriedCargoMassKg(carried, m_registry) < carried.carryCapacityKg;
		uint32_t		 room = 0;
		const auto		 readClaims = [&](const auto& claims) {
			for (const Claim& claim : claims) {
				if (claim.kind() != ClaimKind::InFlight) {
					continue;
				}
				const uint64_t	into = claim.target().goalId();
				const uint32_t	goods = claim.itemDefNameId();
				const GoalTask* stocked = GoalTaskRegistry::Get().getGoal(into);
				if (stocked == nullptr || stocked->owner != GoalOwner::StorageGoalSystem || claimedCargo(task, into, goods) == 0) {
					continue;
				}
				if (endsForIt || (gathersFor(task, into, goods) && (hasPackRoom || liftForWork(decision, goods) > 0))) {
					room = std::max(room, liftOnceDelivered(decision, goods, item));
				}
			}
		};
		readClaims(task.claims);
		for (const SuspendedWork& record : task.load) {
			readClaims(record.claims);
		}
		// Goods for plain stocking lose their claims when other work takes him.
		for (const AbandonedCargo& noted : task.abandoned) {
			if (endsForIt && noted.bound.stocks) {
				room = std::max(room, liftOnceDelivered(decision, noted.itemDefNameId, item));
			}
		}
		if (!endsForIt) {
			readingOf(item).roomLater = room;
		}
		return room;
	}

	void AIDecisionSystem::noteNextWork(const ChainDecision& decision, DecisionTrace& trace) {
		const EvaluatedOption* selected = trace.getSelected();
		if (selected == nullptr || selected->chainOffer >= chainOffers.size() || !chainOffers[selected->chainOffer].goal.stocks ||
			chainOffers[selected->chainOffer].gatheringLeg != GatheringLeg::CarryIn) {
			return;
		}
		const uint8_t		   tier = selected->tier;
		const uint32_t		   delivered = chainOffers[selected->chainOffer].goal.item;
		const EvaluatedOption* best = nullptr;
		for (const EvaluatedOption& option : trace.options) {
			if (option.tier != tier || option.chainOffer >= chainOffers.size() || chainOffers[option.chainOffer].carriesIn) {
				continue;
			}
			trace.next = workOnceDelivered(decision, option, delivered);
			if (trace.next.has_value()) {
				best = &option;
				break;
			}
		}
		bool asked = false;
		for (const Unasked& each : unaskedMostFirst(decision, trace.options, tier, best)) {
			if (best != nullptr && !EvaluatedOption::higherPriority(each.atMost, *best)) {
				break;
			}
			EvaluatedOption& option = trace.options[each.at];
			findSourceOf(decision, *awaitingRoomOf(option), option);
			asked = true;
			if (best != nullptr && !EvaluatedOption::higherPriority(option, *best)) {
				continue;
			}
			if (const auto next = workOnceDelivered(decision, option, delivered); next.has_value()) {
				trace.next = next;
				best = &option;
			}
		}
		if (asked) {
			std::sort(trace.options.begin(), trace.options.end(), EvaluatedOption::higherPriority);
		}
	}

	const std::vector<DecisionTrace::NextWork>& AIDecisionSystem::nextOfOthers(EntityID colonist) {
		if (!othersNext.has_value()) {
			othersNext.emplace();
			for (auto [other, trace] : world->view<DecisionTrace>()) {
				if (other != colonist && trace.next.has_value()) {
					othersNext->push_back(*trace.next);
				}
			}
		}
		return *othersNext;
	}

	void AIDecisionSystem::rankToolHauls(const ChainDecision& decision, std::size_t firstOffer, DecisionTrace& trace) const {
		if (toolsToGet.empty()) {
			return;
		}
		const auto offered = [&](const EvaluatedOption& option) -> const ChainOffer* {
			const bool work = option.status == OptionStatus::Available && option.chainOffer >= firstOffer && option.chainOffer < chainOffers.size();
			return work ? &chainOffers[option.chainOffer] : nullptr;
		};
		for (EvaluatedOption& haul : trace.options) {
			const ChainOffer* lifts = offered(haul);
			if (lifts == nullptr || !lifts->goal.stocks || lifts->carriesIn || m_registry.getToolType(lifts->goal.item).empty()) {
				continue;
			}
			const bool hisTool = std::ranges::any_of(trace.options, [&](const EvaluatedOption& cut) {
				const ChainOffer* fells = offered(cut);
				if (fells == nullptr || !workChains[fells->work.index].cutsSource || haul.workPriorityBonus > cut.workPriorityBonus) {
					return false;
				}
				const ToolToGet* tool = toolFirst(decision, fells->work.index, fells->chain, m_registry.getDefinitionById(fells->source.defNameId));
				return tool != nullptr && !tool->carried && sameChainTarget(tool->source, lifts->source);
			});
			if (hisTool) {
				haul.gatheringRank = kGatheringRankHaulsHisTool;
			}
		}
	}

	float AIDecisionSystem::returnTripPerUnit(
		const ChainDecision& decision, uint64_t root, uint32_t item, std::size_t firstOffer, const DecisionTrace& trace
	) {
		// A cut passed over because his hands are too full for its yield was not asked about, and may stand beside the
		// destination: its query is asked again as with empty hands.
		for (const EvaluatedOption& option : trace.options) {
			if (option.chainOffer >= chainOffers.size() || option.chainOffer < firstOffer) {
				continue;
			}
			const ChainOffer& offer = chainOffers[option.chainOffer];
			if (offer.gatheringLeg != GatheringLeg::Cut || !offer.carryGated || !offer.returnWanted.has_value() ||
				offer.goal.rootGoalId != root || offer.goal.item != item) {
				continue;
			}
			ChainOffer emptyHanded = offer;
			emptyHanded.cutRoom.carry = std::numeric_limits<uint32_t>::max();
			emptyHanded.supply->wanted = *offer.returnWanted;
			const queries::QueryResult picked = askChainQuery(
				decision, emptyHanded, option, library->work[offer.work.index].source->handle, workChains[offer.work.index].claimsOnSource, 0,
				std::nullopt, std::nullopt, std::nullopt
			);
			if (picked.target() != nullptr) {
				noteReturnTrip(decision, emptyHanded, *picked.target());
			}
			for (const std::optional<queries::QueryCandidate>& back : picked.cheapestBack) {
				if (back.has_value()) {
					noteReturnTrip(decision, emptyHanded, *back);
				}
			}
			break;
		}
		// Weighed against each other as the sources to add from are (rankGatheringLegs).
		const float most = mostWanted<ReturnTrip>(returnTrips, root, item);
		float		leastWeighed = std::numeric_limits<float>::infinity();
		float		seconds = std::numeric_limits<float>::infinity();
		for (const ReturnTrip& back : returnTrips) {
			if (back.root != root || back.item != item) {
				continue;
			}
			const float perUnit = tripCostPerUnit(back.trip);
			if (const float weighed = weighedCostPerUnit(back.trip, perUnit, most); weighed < leastWeighed) {
				leastWeighed = weighed;
				seconds = perUnit;
			}
		}
		return seconds;
	}

	std::optional<queries::SupplyTrip>
	AIDecisionSystem::tripFor(const ChainDecision& decision, const ChainOffer& offer, const queries::QueryCandidate& source) const {
		std::optional<queries::SupplyTrip> trip = source.trip;
		if (trip.has_value()) {
			trip->favoredSeconds += boundPileSeconds(decision, offer, source);
		}
		if (decision.priorities == nullptr || !trip.has_value()) {
			return trip;
		}
		const GoalTaskRegistry& goals = GoalTaskRegistry::Get();
		const auto				row = workRowOf(
			 {.work = offer.work,
			  .goal = *goals.getGoal(offer.goal.goalId),
			  .root = *goals.getGoal(offer.goal.rootGoalId),
			  .item = offer.goal.item,
			  .source = source.defNameId}
		 );
		trip->favoredSeconds += metersWorth(priorityPointsOf(decision, offer, row)) * decision.secondsPerMeter;
		return trip;
	}

	float AIDecisionSystem::priorityPointsOf(
		const ChainDecision& decision, const ChainOffer& offer, assets::EntryHandle<assets::WorkRow> row
	) {
		const float points = workPriorityPoints(decision.priorities->settings[row.index]);
		// On his way to a source he turns to another for the same goods only for a cheaper trip, never for a better number.
		const ChainProgress& running = decision.currentTask.chain;
		const bool onHisWay = running.active() && running.row.valid() && !running.goodsTaken && !running.goal.carried;
		if (!onHisWay || offer.goal.carried || running.goal.item == 0 || running.goal.rootGoalId != offer.goal.rootGoalId ||
			running.goal.item != offer.goal.item) {
			return points;
		}
		const WorkPrioritySetting& fetching = decision.priorities->settings[running.row.index];
		return fetching.forbidden ? points : std::min(points, workPriorityPoints(fetching));
	}

	void AIDecisionSystem::noteReturnTrip(const ChainDecision& decision, const ChainOffer& offer, const queries::QueryCandidate& source) {
		if (!offer.returnWanted.has_value() || !source.trip.has_value() || !joinsLoad(*source.trip)) {
			return;
		}
		returnTrips.push_back({
			.root = offer.goal.rootGoalId,
			.item = offer.goal.item,
			.trip = queries::returnTrip(*tripFor(decision, offer, source), static_cast<float>(*offer.returnWanted)),
		});
	}

	void AIDecisionSystem::offerWork(
		const ChainDecision& decision, std::size_t workIndex, const GoalTask& goal, const GoalTask& root, uint32_t item, DecisionTrace& trace
	) {
		const assets::WorkEntry& work = library->work[workIndex];
		const NeedBasis			 basis = goal.type == GoalType::Harvest ? harvestBasis(root) : NeedBasis::Stock;
		const ClaimExclusion	 self{.colonist = decision.entity};
		// What he set out to fetch or cut of these goods for this root, and has yet to take. Others' claims lower what is wanted;
		// they never lower what the work he is on is for, nor what his choices are priced for, below that, or colonists filling
		// one shortage would go on taking up what each other let go of.
		const ChainProgress& running = decision.currentTask.chain;
		const bool			 onHisWay = item != 0 && running.active() && running.entryKind == ChainEntryKind::Work && !running.goodsTaken &&
							   !running.goal.carried && running.goal.rootGoalId == root.id && running.goal.item == item;
		const uint32_t setOutFor = onHisWay ? promisedBeyondCargo(decision.currentTask, root.id, item) : 0U;
		const uint32_t underWay = running.work.valid() && running.work.index == workIndex ? setOutFor : 0U;
		// Goods of the category's other items he already carries there leave less room for what he would fetch.
		const Task* const his = work.sourceCarried ? nullptr : &decision.currentTask;
		uint32_t		  rootLeft = std::numeric_limits<uint32_t>::max();
		if (item != 0) {
			const uint32_t need = m_needs.get(*world, root.id, item, basis);
			rootLeft = m_needs.left(*world, m_claims, root.id, item, basis, self, his);
			if (underWay > 0) {
				rootLeft = std::max(rootLeft, std::min(need, underWay + claimedCargo(decision.currentTask, root.id, item)));
			}
		}
		if (rootLeft == 0 || switchedOff(decision, workIndex, goal, root, item)) {
			return;
		}
		const WorkChains& resolved = workChains[workIndex];
		// A cut whose goods he may not carry in leaves them where he cuts them. A mark's goods go to whatever root wants them,
		// so he leaves those only when he may carry them to none.
		const bool	   marked = goal.type == GoalType::Marked;
		const uint32_t gives = marked ? m_registry.harvestYieldId(goal.destinationDefNameId) : item;
		const bool	   forbidden = decision.priorities != nullptr && gives != 0 &&
							   (marked ? !mayCarry(*decision.priorities, gives) : carryingForbidden(decision.priorities, root, item));
		const bool leaves = resolved.leaving.valid() && (forbidden || resolved.leaving == work.chain.handle);
		// He finishes a delivery he has begun first.
		if (leaves && carriesLoad(decision.currentTask)) {
			return;
		}
		// His goods toward the root (carriedToward), asked only while the root wants some of the item; none when he may not
		// bring them there, or a spare in his pack would meet a need it can never reach.
		const uint32_t cargo =
			item != 0 && !leaves ? carriedToward(*world, decision.currentTask, decision.inventory, m_registry, root.id, item) : 0U;
		// Work that fetches or cuts goes for what the root still wants beyond his goods on their way; a carry-in delivers
		// them.
		if (!work.sourceCarried && netOfOwnCargo(rootLeft, cargo) == 0) {
			return;
		}
		// What is carried off goes by the armful, whatever the root needs.
		const uint32_t load = resolved.carriesOff ? liftForWork(decision, goal.destinationDefNameId) : 1U;
		uint32_t	   wanted = item != 0 ? netOfOwnCargo(rootLeft, cargo) : std::max(load, 1U);
		if (resolved.cutsSource && !marked) {
			const uint32_t toCut = std::max(stillToCut(decision, root, item, leaves), underWay);
			if (toCut == 0) {
				return;
			}
			wanted = std::min(wanted, toCut);
		}
		ChainOffer offer{
			.chain = leaves ? resolved.leaving : work.chain.handle,
			.kind = ChainEntryKind::Work,
			.work = {static_cast<uint32_t>(workIndex)},
			.carriesIn = work.sourceCarried,
			.leavesGoods = leaves
		};
		offer.goal = {.goalId = goal.id, .rootGoalId = root.id, .item = item, .quantity = wanted};
		offer.markBonus = markBonusOf(goal);
		if (const PlaceKey* thing = goal.marked.has_value() ? std::get_if<PlaceKey>(&goal.marked->key) : nullptr;
			thing != nullptr && resolved.cutSkill != nullptr && cutWork != nullptr && decision.secondsPerMeter > 0.0F) {
			const auto* skills = world->getComponent<Skills>(decision.entity);
			const float rate = harvestWorkRate(skills != nullptr ? skills->getLevel(*resolved.cutSkill) : 0.0F);
			offer.metersSaved = cutWork->doneOn(*thing) / rate / decision.secondsPerMeter;
		}
		offer.gatheringLeg = leaves ? std::nullopt : gatheringLegToward(workIndex, &root);
		const bool cuts = offer.gatheringLeg == GatheringLeg::Cut;
		const bool picksUp = offer.gatheringLeg == GatheringLeg::Pile;
		// A goal whose destination is a packaged thing has the thing, where it lies, as the option's target, and the spot
		// and turn the player gave it, as they stand at this decision, as its destination. A thing another colonist
		// carries, one ordered taken apart, or one with no spot, is no work of his, nor one his hands can't be freed for. This
		// holds for any work goal whose destination is a packaged thing but one to take it apart, which is done where it lies.
		// Work for what it was before it was packed, whose goal the next poll closes, is none either. A mark's goal has its own
		// spot for the thing and no turn, and is done once the thing no longer lies where it was marked.
		const auto* package = goal.type != GoalType::Deconstruct ? world->getComponent<Packaged>(goal.destinationEntity) : nullptr;
		const bool	carriesThing = package != nullptr && decision.inventory.carryingPackagedEntity == static_cast<uint64_t>(goal.destinationEntity);
		if (package != nullptr) {
			if (!marked && !resolved.installs) {
				return;
			}
			const std::optional<world::WorldPoint> bound = marked ? std::optional(goal.destinationPosition) : package->targetPosition;
			if (!bound.has_value() || (!carriesThing && (package->beingCarried || isOrderedApart(*world, goal.destinationEntity) ||
														 !handsCanBeFreed(decision.forWork(), m_registry)))) {
				return;
			}
			const auto* at = world->getComponent<Location>(goal.destinationEntity);
			if (marked && (at == nullptr || goal.marked->key != MarkTarget{placeKey(at->point, goal.destinationDefNameId)})) {
				return;
			}
			offer.target = destinationOf(goal);
			offer.target.position = at != nullptr ? at->point : *bound;
			offer.target.goal = offer.target.position;
			offer.destination = placeAt(*bound);
			if (!marked) {
				offer.destination.turn = package->targetRotation;
				offer.exactDestination = true;
			}
		} else {
			offer.destination = destinationOf(goal);
		}
		offer.goal.cargo = gatheringCargo(offer, decision.currentTask);
		if (!work.sourceCarried && item != 0) {
			std::optional<uint32_t>& held = readingOf(item).held;
			if (!held.has_value()) {
				held = sharedQuantity(*world, decision.inventory, m_registry.getDefName(item));
			}
			offer.goal.heldAtOffer = *held;
		}
		// A gathering's cut handed nothing claims the goods he holds toward the root, his own food and tools aside, as cargo
		// beside its yield, so no one is sent for them again.
		if (cuts && offer.goal.cargo == 0) {
			offer.goal.cargo = std::min(cargo, rootLeft);
		}
		// A storage container's room net of others' inbound, asked only toward a storage root and only while it wants some.
		const bool	   toContainer = root.owner == GoalOwner::StorageGoalSystem && item != 0;
		const auto	   containerRoom = [&](uint32_t slotsKept = 0) {
			return m_storageContainerRooms.roomNetOfInbound(*world, m_registry, m_claims, self, root.destinationEntity, item, slotsKept);
		};
		uint32_t	   room = std::numeric_limits<uint32_t>::max();
		// Filling a storage container to its minimum is worth more than filling it further. Work begun for that keeps its worth
		// though others fill the storage container meanwhile.
		const SuspendedWork* record = item != 0 ? decision.currentTask.recordOf(item) : nullptr;
		const bool			 refilling =
			(running.goal.refills && running.goal.rootGoalId == root.id && running.goal.item == item) ||
			(work.sourceCarried && record != nullptr && record->rootGoalId == root.id && record->pulledFrom == kInvalidEntity &&
			 record->boundFor != kInvalidEntity && record->boundFor == root.destinationEntity);
		if (toContainer) {
			const StorageLevel level = m_needs.of(*world, root.id, item).storage.value_or(StorageLevel{});
			const Moving	   arriving = arrivingAt(m_claims, m_registry, level, root.id, item, self, his);
			uint32_t		   left = level.shortage(arriving);
			// Goods being cut to be left are on their way to no goal, so a pull for the category alone leaves room for what they
			// give toward another item's own minimum, or the two together would come to more than the category's. What somebody
			// is bringing is in `arriving`, and a cut has had these taken off it (stillToCut).
			if (resolved.withdraws && !m_needs.goodsAbout.cutsLeft.empty() && level.categoryShort(arriving) > level.ownShortage(arriving)) {
				Moving withCuts = arriving;
				for (const StorageRule& rule : world->getComponent<StorageConfiguration>(root.destinationEntity)->rules) {
					const uint32_t other =
						!rule.isWildcard() && rule.category == level.category && rule.keptMinimum() > 0 ? m_registry.getDefNameId(rule.defName) : 0U;
					const uint32_t coming = other != 0 && other != item ? comingFromCutsLeft(decision, other) : 0U;
					const auto	   othersLevel = coming > 0 ? m_needs.of(*world, root.id, other).storage : std::nullopt;
					if (othersLevel.has_value()) {
						const uint32_t lacking = othersLevel->ownShortage(arrivingAt(m_claims, m_registry, *othersLevel, root.id, other, self, his));
						withCuts.ofCategory += std::min(coming, netOfOwnCargo(lacking, claimedCargo(decision.currentTask, root.id, other)));
					}
				}
				left = std::min(left, std::max(level.ownShortage(arriving), level.categoryShort(withCuts)));
			}
			const bool atIt = refilling && (work.sourceCarried || running.work == offer.work);
			offer.goal.refills = atIt || left > 0;
			offer.missingShare = level.missingShare(arriving);
			offer.shortage = netOfOwnCargo(left, cargo);
			if (resolved.cutsSource) {
				// Nothing is cut past the minimum.
				const uint32_t toCut = std::max(offer.shortage, underWay);
				if (toCut == 0) {
					return;
				}
				offer.goal.quantity = std::min(offer.goal.quantity, toCut);
			}
			// Other goods are shared out where he puts them down (mostToPutIn). Food and tools all go in where they were fetched
			// for, so he fetches no more past the shortage than would not score better elsewhere.
			if (offer.goal.refills && !work.sourceCarried && carriedAsOwn(m_registry.getDefinitionById(item))) {
				const std::vector<StorageRequest>& requests = requestsNow(decision, item);
				const auto						   here = std::ranges::find(requests, root.id, &StorageRequest::root);
				const uint32_t					   elsewhere =
					here != requests.end() ? unitsElsewhere(requests, *here, {.at = here->at, .wasStored = resolved.withdraws}) : 0U;
				if (elsewhere > 0) {
					const uint32_t load = std::min(offer.goal.quantity, liftForWork(decision, item));
					const uint32_t most = std::max({offer.shortage, underWay, load - std::min(load, elsewhere)});
					if (most == 0) {
						return;
					}
					offer.goal.quantity = std::min(offer.goal.quantity, most);
				}
			}
		}
		// A carry-in delivers the `carried` amount: his goods toward the root, no more than it still wants, and no more than a
		// storage container has room for.
		if (work.sourceCarried) {
			const uint32_t carried = carriedAmount(cargo, rootLeft, toContainer, containerRoom);
			if (carried == 0) {
				return;
			}
			offer.goal.quantity = carried;
			offer.goal.carried = true;
		} else if (toContainer) {
			// Nothing is fetched or cut for a storage container with no room left, before any source is asked. A gathering's
			// cut counts what he carries toward it as already there: its yield lands beside those goods. A cut or a pile leaves
			// the slots his goods of other items will fill there. Goods he brings in leave none, or of two items on him for one
			// slot each would make way for the other.
			const uint32_t slotsKept =
				cuts || picksUp ? m_storageContainerRooms.slotsForOtherCargo(
									  *world, m_registry, m_claims, self, root.destinationEntity, root.id, item, decision.currentTask
								  )
								: 0U;
			room = cuts ? netOfOwnCargo(containerRoom(slotsKept), cargo) : containerRoom(slotsKept);
			if (room == 0) {
				return;
			}
		}
		// A gathering's cut is taken only from a source whose yield the storage container takes (its room beside his goods
		// against the smaller of what it still asks and the most a cut gives), and, while he gathers for the root, whose
		// yield his carry takes; the source query's definition gate asks both (askChainQuery).
		// Goods for a goal come only from a source within reach of him, picked by what the whole trip costs him; a mark's thing
		// is where the player marked it.
		const bool	   weighsSources = item != 0 && goal.type != GoalType::Marked && (resolved.cutsSource || resolved.fetches);
		const uint32_t carryRoom = cuts || picksUp || weighsSources
									   ? liftForWork(decision, item)
									   : std::numeric_limits<uint32_t>::max();
		// Goods he could go for once what he holds is in are looked for though he has no room for them now, but only where they
		// could change what he does (findSourceOf).
		const uint32_t roomLater = toContainer && (cuts || picksUp) && carryRoom == 0 ? roomIfHisTripEnds(decision, root, item, offer.goal.refills) : 0U;
		// A kind he has none of yet joins the load he gathers for the storage container. Its best source is offered whether he can
		// carry all it gives or not, as one that doesn't join may be what he does next (rankGatheringLegs).
		const bool hasSome = (cuts || picksUp) && gathersFor(decision.currentTask, root.id, item);
		const bool gathering = hasSome || ((cuts || picksUp) && addsToLoad(offer));
		if (picksUp && hasSome && carryRoom > 0) {
			offer.topUpCarry = carryRoom;
		}
		if (cuts || (leaves && !marked)) {
			offer.cutRoom = {
				.carry = hasSome ? carryRoom : std::numeric_limits<uint32_t>::max(),
				.container = room,
				.asks = toContainer ? offer.shortage : std::numeric_limits<uint32_t>::max(),
			};
		}
		if (weighsSources) {
			// A cut toward a storage container goes for its minimum alone, a pile for all its room. While the minimum is short
			// both are weighed for that much, or the pile's walk would be spread over units nobody is short of.
			// On his way he weighs every source for no less than he set out for, though others now cover it. Where that was all a
			// small source had, he weighs them for what is still wanted. A cut beside his haul brings no more than the
			// shortfall all the same.
			uint32_t   need = offer.goal.quantity;
			const bool forMinimum = offer.shortage > 0 || (refilling && setOutFor > 0);
			need = std::min(need, std::max(forMinimum ? offer.shortage : need, setOutFor));
			const auto* skills = resolved.cutSkill != nullptr ? world->getComponent<Skills>(decision.entity) : nullptr;
			offer.supply = queries::SupplyReading{
				.secondsPerMeter = decision.secondsPerMeter,
				.wanted = std::max(std::min({need, leaves ? std::numeric_limits<uint32_t>::max() : std::max(carryRoom, roomLater), room}), 1U),
				.takeSeconds = resolved.takeSeconds,
				.cutRate = harvestWorkRate(skills != nullptr ? skills->getLevel(*resolved.cutSkill) : 0.0F),
				.harvestedLean = assets::PriorityConfig::Get().getHarvestedLean(),
				.carriesSome = gathering,
			};
			// What only stocks a storage container comes from about it. Goods on him already are brought in from anywhere.
			if (toContainer && !resolved.cutsSource && !offer.goal.refills) {
				offer.sourcesNear = {.at = root.destinationPosition, .meters = assets::PriorityConfig::Get().getStockingMeters()};
				// He finishes a trip he set out on, though what waited for the goods has them meanwhile.
				if (onHisWay && running.source.kind() == ChainTarget::Kind::Thing && running.source.defNameId == item) {
					offer.pileSetOutFor = placeKey(running.source.position, item);
				}
			}
			// To food and tools he adds more food and tools by the cost of the trip alone.
			const auto asOwn = [this](uint32_t kind) { return carriedAsOwn(m_registry.getDefinitionById(kind)); };
			if (gathering && toContainer && carryRoom > 0 && !(asOwn(item) && std::ranges::all_of(gathered.kinds, asOwn))) {
				const float					  covered = coveredShare(decision, root, item);
				const assets::PriorityConfig& tuning = assets::PriorityConfig::Get();
				const float					  mostMeters = tuning.calculateMostAddedMeters(covered);
				// On his way he is in no more of a hurry than one whose load leaves the container short.
				const float onHisWayMeters = tuning.calculateMostAddedMeters(0.0F) + keepMarginMeters();
				offer.supply->mostAddedSeconds = mostMeters * decision.secondsPerMeter;
				// With no cost on distance there is no limit, and no margin past it.
				offer.supply->keptMarginSeconds = std::isinf(mostMeters) ? 0.0F : (onHisWayMeters - mostMeters) * decision.secondsPerMeter;
				// As rankGatheringLegs has it. What he has some of already goes by topUpCarry.
				if (!hasSome && carryRoom < std::min(offer.goal.quantity, room) &&
					carryRoom < liftOnceDelivered(decision, gathered.kinds.front(), item)) {
					offer.supply->mostLifted = carryRoom;
				}
			}
			if (gathering) {
				const uint32_t carries = hasSome ? item : gathered.kinds.front();
				offer.returnWanted = std::max(std::min({need, liftOnceDelivered(decision, carries, item), room}), 1U);
			}
		}
		if (const std::optional<fields::StripWork> stripWork = stripWorkOf(goal.type); stripWork.has_value()) {
			const auto*							  strips = world->tryGetSystem<StripSystem>();
			const std::optional<fields::StripKey> held = heldStrip(decision.currentTask, offer);
			// He finishes a delivery he has begun first, and begins no strip with an armful: goods he lifted off the field would
			// be put down on it again, and to till or sow it is clear only while he holds them. To reap he needs his hands free.
			const bool isLaden = carriesLoad(decision.currentTask) || holdsArmful(decision.inventory);
			if (strips == nullptr || !(held.has_value() ? strips->mayKeepStrip(decision.entity, *held)
														: !isLaden && strips->mayBeginStrip(goal.destinationEntity, *stripWork))) {
				return;
			}
			if (stripWork == fields::StripWork::Sow) {
				const uint32_t seed = strips->seedItemOf(goal.destinationEntity);
				if (seed == 0) {
					return;
				}
				offer.goal.item = seed;
				offer.goal.heldAtOffer = sharedQuantity(*world, decision.inventory, m_registry.getDefName(seed));
			}
			offer.supply = stripSupply(*world, decision.secondsPerMeter);
		}
		const assets::WorkEffect* works = workOf(*library, resolved.acting);
		// A `<work>` is offered only on a target its guards let it start on, so no option is made of work its start would
		// end at once (a teardown with no work left to undo, a site ordered demolished).
		if (works != nullptr && resolved.actingOn.has_value() && *resolved.actingOn != assets::StepTarget::Source) {
			const ChainTarget& worked = *resolved.actingOn == assets::StepTarget::Destination ? offer.destination : offer.target;
			const bool		   alive = worked.entity() != kInvalidEntity && world->isAlive(worked.entity());
			const auto*		   blueprint = alive ? world->getComponent<StructureBlueprint>(worked.entity()) : nullptr;
			if (blueprint == nullptr || !ActionSystem::workMayStart(guardOf(*works), *blueprint)) {
				return;
			}
			offer.workedAt = worked.position;
		}
		EvaluatedOption option;
		// Its distance is the structure's own place's, wherever he stands to work it, as it stands before a source is found.
		if (offer.workedAt.has_value()) {
			option.targetPosition = offer.workedAt;
			option.distanceToTarget = metersApart(decision.position, *offer.workedAt);
		}
		if (resolved.skill != nullptr) {
			const SkillBonus skill = SkillBonus::of(world->getComponent<Skills>(decision.entity), *resolved.skill);
			option.skillLevel = skill.level;
			option.skillBonus = skill.bonus;
		}
		option.chainGoalId = goal.id;
		option.chainItem = item;
		option.namesSource = work.source.has_value();
		// Its text by its status, from the entry's texts for the kind of root the goal serves.
		const std::optional<assets::WorkRoot> rootKind = workRootOf(root);
		const WorkChains::Texts& texts = resolved.texts[rootKind.has_value() ? static_cast<std::size_t>(*rootKind) : assets::kWorkRootKinds];
		readAs(option, carriesThing ? resolved.carrying : texts.label);
		// Work whose root is a craft or a build is committed.
		option.tier = root.type == GoalType::Craft || root.type == GoalType::Build ? m_rungs.committedWork : work.rung;
		const auto noRoom = [](EvaluatedOption& row, const WorkChains::Text& text) {
			showNoRoom(row);
			readAs(row, text);
		};
		const auto offerWithNoRoom = [&] {
			noRoom(option, texts.noRoom);
			fileChainOffer(std::move(offer), option, goal.id);
			if (roomLater > 0) {
				chainOffers.back().awaitingRoomAt = awaitingRoom.size();
				awaitingRoom.push_back({.chainOffer = option.chainOffer, .containerRoom = room, .underWay = underWay});
			}
			trace.options.push_back(option);
		};
		// A gathering's cut with no room to carry what it lands is shown as no room, before any source is asked, to a colonist
		// who knows a thing he could cut for it with room; to any other it is no work of his, whatever he carries. A thing to
		// carry off is shown so too.
		if (cuts && carryRoom == 0) {
			lookForTools(decision, offer);
			const bool couldCut = std::ranges::any_of(m_registry.harvestablesYielding(item), [&](uint32_t definition) {
				return !decision.memory.worldEntitiesOfDef(definition).empty() && mayCut(decision, offer, definition).admits;
			});
			if (!couldCut) {
				return;
			}
		}
		if ((cuts && carryRoom == 0) || load == 0) {
			offerWithNoRoom();
			return;
		}
		// So is a gathering's pickup with no room to carry what it lifts, before any pile is visited: no room when he knows a
		// pile of the item that work may take; knowing none, it leaves no row. A withdraw's sources are few, so it asks them and
		// is sized to no room after (sizeWorkOption).
		if (picksUp && !resolved.withdraws && carryRoom == 0) {
			if (knowsPileFor(decision, offer)) {
				offerWithNoRoom();
			}
			return;
		}
		if (resolved.crafts) {
			offerCraft(decision, std::move(offer), option, goal, trace);
			return;
		}
		offerChain(decision, std::move(offer), option, goal.id, trace);
		if (trace.options.back().status == OptionStatus::Regrowing) {
			readAs(trace.options.back(), texts.regrowing);
		}
		// The Reserved row of a source another holds ahead of the pick, beside the option or, with no pile fitting a top-up,
		// alone, so the player sees why none is taken.
		const auto heldRow = [&] {
			const ChainOffer& offered = chainOffers.back();
			EvaluatedOption	  held = trace.options.back();
			held.status = OptionStatus::Reserved;
			held.reservedBy = offered.heldAheadBy;
			held.targetDefNameId = offered.heldAhead->defNameId;
			held.targetPosition = offered.heldAhead->position;
			held.targetReachable = false;
			held.sourceKey.reset();
			const bool trip = resolved.ranksByTrip && offered.destination.resolved();
			held.distanceToTarget = offered.heldAhead->distance +
									(trip ? metersApart(offered.heldAhead->position, offered.destination.position) : 0.0F);
			return held;
		};
		if (chainOffers.back().noPileFits) {
			if (chainOffers.back().heldAhead.has_value()) {
				trace.options.back() = heldRow();
				return;
			}
			trace.options.pop_back();
			chainOffers.pop_back();
			return;
		}
		if (const ChainOffer& offered = chainOffers.back(); offered.knowsNoSource) {
			// Every source the cut could take was too big for the room left: the option says no room, with no source, by
			// the room his carry is asked for first.
			if (offered.carryGated || offered.containerGated) {
				noRoom(trace.options.back(), offered.carryGated ? texts.noRoomForCut : texts.noContainerRoomForCut);
				return;
			}
			trace.options.pop_back();
			chainOffers.pop_back();
			return;
		}
		if (toContainer) {
			if (!settleStocking(decision, room, underWay, trace.options.back(), chainOffers.back())) {
				trace.options.pop_back();
				chainOffers.pop_back();
				return;
			}
		} else if (item != 0 && !work.sourceCarried) {
			sizeWorkOption(decision, item, room, trace.options.back(), chainOffers.back());
		}
		if (trace.options.back().status == OptionStatus::NoRoom) {
			noRoom(trace.options.back(), texts.noRoom);
			return;
		}
		if (chainOffers.back().heldAhead.has_value()) {
			trace.options.push_back(heldRow());
		}
	}

	void AIDecisionSystem::showNoRoom(EvaluatedOption& option) {
		option.status = OptionStatus::NoRoom;
		option.targetPosition.reset();
		option.targetDefNameId.reset();
		option.reservedBy = kInvalidEntity;
	}

	bool AIDecisionSystem::fillsShortage(const ChainOffer& offer) {
		const bool carriesSome = offer.supply.has_value() && offer.supply->carriesSome;
		return offer.goal.refills && (offer.shortage > 0 || !carriesSome);
	}

	bool AIDecisionSystem::settleStocking(
		const ChainDecision& decision, uint32_t containerRoom, uint32_t underWay, EvaluatedOption& option, ChainOffer& offer
	) {
		if (!offer.carriesIn) {
			if (offer.source.resolved()) {
				// The load he set out for is from the source he is on: any other gives what it would were he to set out now.
				const ChainTarget& running = decision.currentTask.chain.source;
				const uint32_t	   most = mostForRefill(offer, offer.source);
				const uint32_t	   load = underWay > 0 && sameChainTarget(running, offer.source) ? std::max(most, underWay) : most;
				if (load == 0) {
					return false;
				}
				offer.goal.quantity = std::min(offer.goal.quantity, load);
			}
			sizeWorkOption(decision, offer.goal.item, containerRoom, option, offer);
		}
		offer.goal.stocks = true;
		const bool pile = offer.source.kind() == ChainTarget::Kind::Thing && offer.source.defNameId == offer.goal.item;
		const ResourceStack* lying = pile ? pileAt(offer.goal.item, offer.source.position) : nullptr;
		offer.waitedHours = hoursWaited(lying, decision.now);
		offer.liftsBoundGoods = fillsShortage(offer) && lying != nullptr && lying->boundFor == offer.destination.entity();
		return true;
	}

	const ResourceStack* AIDecisionSystem::pileAt(uint32_t item, world::WorldPoint at) const {
		const EntityID lying = m_loosePiles != nullptr ? m_loosePiles->find(*world, item, at) : kInvalidEntity;
		return lying != kInvalidEntity ? world->getComponent<ResourceStack>(lying) : nullptr;
	}

	const AIDecisionSystem::PilesKnown& AIDecisionSystem::pilesKnown(const ChainDecision& decision, uint32_t item) {
		const auto known = std::ranges::find(knownPiles, item, &PilesKnown::item);
		if (known != knownPiles.end()) {
			return *known;
		}
		PilesKnown piles{.item = item};
		for (const PlaceKey& key : decision.memory.worldEntitiesOfDef(item)) {
			const KnownWorldEntity* remembered = decision.memory.getWorldEntity(key);
			const ResourceStack*	pile = remembered != nullptr ? pileAt(item, remembered->position) : nullptr;
			piles.longestWait = std::max(piles.longestWait, hoursWaited(pile, decision.now));
			if (pile != nullptr && isAwaitedInStorage(*world, *pile, item)) {
				piles.awaited.push_back(key);
			}
			if (pile != nullptr && pile->boundFor != kInvalidEntity &&
				m_claims.sourceClaimed(ClaimTarget::worldKey(key), item, {.colonist = decision.entity}) < pile->quantity &&
				!knowsNoWayTo(decision.sourceReach, m_navSystem, key)) {
				piles.bound.push_back({.container = pile->boundFor, .key = key, .meters = metersApart(decision.position, remembered->position)});
			}
		}
		std::ranges::sort(piles.awaited);
		knownPiles.push_back(std::move(piles));
		return knownPiles.back();
	}

	std::optional<PlaceKey> AIDecisionSystem::PilesKnown::nearestFor(EntityID container) const {
		const BoundPile* nearest = nullptr;
		for (const BoundPile& pile : bound) {
			if (pile.container == container && (nearest == nullptr || pile.meters < nearest->meters)) {
				nearest = &pile;
			}
		}
		return nearest != nullptr ? std::optional(nearest->key) : std::nullopt;
	}

	AIDecisionSystem::AwaitingRoom* AIDecisionSystem::awaitingRoomOf(const EvaluatedOption& option) {
		const std::optional<std::size_t> place = option.chainOffer < chainOffers.size() ? chainOffers[option.chainOffer].awaitingRoomAt : std::nullopt;
		return place.has_value() ? &awaitingRoom[*place] : nullptr;
	}

	void AIDecisionSystem::findSourceOf(const ChainDecision& decision, AwaitingRoom& awaiting, EvaluatedOption& option) {
		ChainOffer& offer = chainOffers[awaiting.chainOffer];
		resolveChainTarget(decision, offer, option);
		const bool found =
			option.status == OptionStatus::Available && settleStocking(decision, awaiting.containerRoom, awaiting.underWay, option, offer);
		if (!found) {
			offer.first = {};
		}
		showNoRoom(option);
		const GoalTaskRegistry& goals = GoalTaskRegistry::Get();
		settleWorkRow(decision, *goals.getGoal(offer.goal.goalId), *goals.getGoal(offer.goal.rootGoalId), offer.goal.item, option);
		rankChainOption(option, decision.currentTask);
		awaiting.found = option;
	}

	float AIDecisionSystem::mostWithRoom(const ChainDecision& decision, AwaitingRoom& awaiting, const EvaluatedOption& option) {
		if (awaiting.most.has_value()) {
			return *awaiting.most;
		}
		ChainOffer		  offer = chainOffers[awaiting.chainOffer];
		const WorkChains& resolved = workChains[offer.work.index];
		float			  priority = 0.0F;
		if (decision.priorities != nullptr) {
			const auto points = [&](assets::EntryHandle<assets::WorkRow> row) { return priorityPointsOf(decision, offer, row); };
			if (resolved.cutsSource) {
				// Its row goes by the plant.
				const assets::WorkEntry& work = library->work[offer.work.index];
				priority = points(work.category.handle);
				for (const assets::WorkRowMatch& match : work.rowMatches) {
					priority = std::max(priority, points(match.row));
				}
			} else {
				const GoalTaskRegistry& goals = GoalTaskRegistry::Get();
				priority = points(workRowOf(
					{.work = offer.work,
					 .goal = *goals.getGoal(offer.goal.goalId),
					 .root = *goals.getGoal(offer.goal.rootGoalId),
					 .item = offer.goal.item,
					 .source = offer.goal.item}
				));
			}
		}
		// The trip is no shorter than the straight way to the storage container, less what its legs' lengths are rounded by.
		constexpr float kRoundingMeters = 0.05F;
		offer.goal.stocks = true;
		if (!resolved.cutsSource) {
			const PilesKnown& piles = pilesKnown(decision, offer.goal.item);
			offer.waitedHours = piles.longestWait;
			offer.liftsBoundGoods = fillsShortage(offer) && piles.nearestFor(offer.destination.entity()).has_value();
		}
		offer.wholeTrip = resolved.ranksByTrip;
		EvaluatedOption most = option;
		most.chainOffer = 0;
		most.workPriorityBonus = priority;
		most.distanceToTarget =
			offer.wholeTrip ? std::max(0.0F, metersApart(decision.position, offer.destination.position) - kRoundingMeters) : 0.0F;
		scoreOption(most, decision.currentTask, {&offer, 1});
		awaiting.most = most.score;
		return most.score;
	}

	std::vector<AIDecisionSystem::Unasked>
	AIDecisionSystem::unaskedMostFirst(
		const ChainDecision& decision, const std::vector<EvaluatedOption>& options, uint8_t tier, const EvaluatedOption* toBeat
	) {
		std::vector<Unasked> unasked;
		if (awaitingRoom.empty()) {
			return unasked;
		}
		for (std::size_t at = 0; at < options.size(); ++at) {
			AwaitingRoom* awaiting = options[at].tier == tier ? awaitingRoomOf(options[at]) : nullptr;
			if (awaiting == nullptr || awaiting->found.has_value()) {
				continue;
			}
			const float most = mostWithRoom(decision, *awaiting, options[at]);
			if (toBeat == nullptr || EvaluatedOption::wouldRankAbove(options[at], most, *toBeat)) {
				unasked.push_back({.at = at, .atMost = options[at]});
				unasked.back().atMost.score = most;
			}
		}
		std::ranges::sort(unasked, EvaluatedOption::higherPriority, &Unasked::atMost);
		return unasked;
	}

	uint32_t AIDecisionSystem::mostForRefill(const ChainOffer& offer, const ChainTarget& source) {
		const auto level = [&](EntityID container) { return m_storageContainerRooms.priority(*world, m_registry, container, offer.goal.item); };
		const bool boundToShortage =
			offer.goal.refills && source.kind() == ChainTarget::Kind::StorageContainer && level(source.entity()) > level(offer.destination.entity());
		return boundToShortage ? offer.shortage : std::numeric_limits<uint32_t>::max();
	}

	bool AIDecisionSystem::turnsFor(const ChainDecision& decision, const ChainOffer& offer, const queries::QueryCandidate& kept, const queries::QueryCandidate& other) {
		if (!kept.trip.has_value() || !other.trip.has_value()) {
			return true;
		}
		const float margin = keepMarginMeters() * decision.secondsPerMeter;
		if (joinsLoad(*kept.trip, offer.supply->keptMarginSeconds) && !joinsLoad(*other.trip)) {
			return false;
		}
		const auto	cost = [&](const queries::QueryCandidate& source, float nearer) {
			 return tripCostSeconds(*source.trip, nearer) - source.trip->favoredSeconds - boundPileSeconds(decision, offer, source);
		};
		return cost(other, 0.0F) < cost(kept, margin) && mostForRefill(offer, chainTargetOf(other)) > 0;
	}

	void AIDecisionSystem::offerCraft(
		const ChainDecision& decision, ChainOffer&& offer, EvaluatedOption& option, const GoalTask& goal, DecisionTrace& trace
	) {
		const EntityID			   station = goal.destinationEntity;
		const CraftStationReading& reading = craftStationReading(station, goal.destinationPosition);
		if (reading.state == CraftStationReading::State::NoCraft) {
			return;
		}
		const WorkChains& resolved = workChains[offer.work.index];
		// A craft that waits is shown at the station, as far as the station is, and is not taken.
		const auto waits = [&](const WorkChains::Text& text) {
			option.status = OptionStatus::NoSource;
			option.targetPosition = reading.position;
			option.distanceToTarget = metersApart(decision.position, reading.position);
			readAs(option, text);
			fileChainOffer(std::move(offer), option, goal.id);
			trace.options.push_back(option);
		};
		if (reading.state == CraftStationReading::State::Unexplored) {
			waits(resolved.unexplored);
			return;
		}
		if (reading.state == CraftStationReading::State::Awaiting) {
			waits(resolved.awaiting);
			return;
		}
		offerChain(decision, std::move(offer), option, goal.id, trace);
	}

	const AIDecisionSystem::CraftStationReading& AIDecisionSystem::craftStationReading(EntityID station, world::WorldPoint goalPosition) {
		for (const auto& [read, reading] : m_craftStations) {
			if (read == station) {
				return reading;
			}
		}
		// Read from the station, as its goal is kept up only at its system's poll: a crated station, or one with no job left,
		// is no craft. Inside an update a job moves only as somebody sets out for its cloth (settleMaterial), and the station
		// awaits its goods before and after, so every colonist deciding in it reads alike.
		CraftStationReading		 reading;
		const auto*				 queue = world->isAlive(station) && isWorkingStation(*world, station) ? world->getComponent<WorkQueue>(station) : nullptr;
		const CraftingJob*		 job = queue != nullptr ? queue->getNextJob() : nullptr;
		const assets::RecipeDef* recipe = job != nullptr ? m_recipeRegistry.getRecipe(job->recipeDefName) : nullptr;
		if (recipe != nullptr) {
			const auto* at = world->getComponent<Location>(station);
			reading.position = at != nullptr ? at->point : goalPosition;
			// No room on seen ground, but maybe on ground nobody has seen.
			const auto* placed = world->tryGetSystem<PlacedItemSystem>();
			const auto* item = placed != nullptr ? placed->items().find(station) : nullptr;
			// Provisioning is the gathering's, for the craft goal's children; the craft is workable once the store holds
			// every input of the job.
			reading.state = item != nullptr && item->use == UseState::Unexplored									  ? CraftStationReading::State::Unexplored
							: !ActionSystem::craftInputsHeld(*world, world->getComponent<Inventory>(station), *recipe, job->material(), {.index = &m_claims, .self = {}}) ? CraftStationReading::State::Awaiting
																												  : CraftStationReading::State::Ready;
		}
		m_craftStations.emplace_back(station, reading);
		return m_craftStations.back().second;
	}

	AIDecisionSystem::ItemReading& AIDecisionSystem::readingOf(uint32_t item) {
		const auto known = std::ranges::find(itemReadings, item, &ItemReading::item);
		return known != itemReadings.end() ? *known : itemReadings.emplace_back(ItemReading{.item = item});
	}

	uint32_t AIDecisionSystem::liftForWork(const ChainDecision& decision, uint32_t item) {
		std::optional<uint32_t>& lift = readingOf(item).lift;
		if (!lift.has_value()) {
			const Inventory& carried = decision.forWork();
			lift = pickupUnitsThatFit(carried, m_registry, item, carriedCargoMassKg(carried, m_registry));
		}
		return *lift;
	}

	bool AIDecisionSystem::knowsPileOf(const ChainDecision& decision, uint32_t item) {
		std::optional<bool>& knowsPile = readingOf(item).knowsPile;
		if (!knowsPile.has_value()) {
			const uint32_t carryable = 1U << static_cast<uint32_t>(assets::CapabilityType::Carryable);
			knowsPile = m_registry.hasCapability(item, assets::CapabilityType::Carryable) &&
						std::ranges::any_of(decision.memory.worldEntitiesOfDef(item), [&](const PlaceKey& key) {
							const KnownWorldEntity* known = decision.memory.getWorldEntity(key);
							return known != nullptr && (known->capabilityMask & carryable) != 0 &&
								   (m_loosePiles == nullptr || m_loosePiles->mayHoldShared(*world, item, known->position));
						});
		}
		return *knowsPile;
	}

	bool AIDecisionSystem::knowsPileFor(const ChainDecision& decision, const ChainOffer& offer) {
		const uint32_t item = offer.goal.item;
		if (!offer.sourcesNear.has_value() || !knowsPileOf(decision, item)) {
			return knowsPileOf(decision, item);
		}
		return !pilesKnown(decision, item).awaited.empty() ||
			   std::ranges::any_of(decision.memory.worldEntitiesOfDef(item), [&](const PlaceKey& key) {
				   const KnownWorldEntity* known = decision.memory.getWorldEntity(key);
				   return known != nullptr && metersApart(known->position, offer.sourcesNear->at) <= offer.sourcesNear->meters &&
						  (m_loosePiles == nullptr || m_loosePiles->mayHoldShared(*world, item, known->position));
			   });
	}

	void AIDecisionSystem::sizeWorkOption(
		const ChainDecision& decision, uint32_t item, uint32_t containerRoom, EvaluatedOption& option, ChainOffer& offer
	) {
		if (option.status != OptionStatus::Available || !offer.source.resolved()) {
			return;
		}
		// The planned amount (`for_goal`): the root's need net of his cargo, what the source has left, and, for a pickup,
		// a storage container's room net of others' inbound and what the creature can lift. A cut's expected yield, the
		// most it gives, sizes its in-flight; a cut lands its whole yield, so no room bounds it.
		ForGoalBounds bounds{.need = offer.goal.quantity};
		if (offer.source.claimKind == assets::ClaimKind::SourceQuantity) {
			bounds.source = offer.source.claimQuantity;
		}
		const auto* sourceDef = m_registry.getDefinitionById(offer.source.defNameId);
		const bool	cut = sourceDef != nullptr && sourceDef->capabilities.harvestable.has_value() && m_registry.harvestYieldId(offer.source.defNameId) == item;
		uint32_t	planned = 0;
		if (cut) {
			bounds.source = std::min(bounds.source, sourceDef->capabilities.harvestable->amountMax);
			offer.quantityBeforeLift = forGoalAmount(bounds);
			// A gathering's cut expects no more of its yield than he can carry: what lands beyond drops beside the source.
			if (offer.gatheringLeg == GatheringLeg::Cut) {
				bounds.source = std::min(bounds.source, liftForWork(decision, item));
			}
			offer.goal.expectedYield = forGoalAmount(bounds);
			planned = offer.goal.expectedYield;
		} else {
			bounds.destination = containerRoom;
			offer.quantityBeforeLift = forGoalAmount(bounds);
			bounds.carry = liftForWork(decision, item);
			planned = forGoalAmount(bounds);
			// The share its query gave is what the take asks for and claims: no more than the plan.
			if (offer.source.claimKind == assets::ClaimKind::SourceQuantity && planned > 0) {
				offer.source.claimQuantity = planned;
			}
		}
		if (planned == 0) {
			option.status = OptionStatus::NoRoom;
			return;
		}
		offer.goal.quantity = planned;
	}

	std::optional<world::WorldPoint> AIDecisionSystem::chainRouteEnd(const ChainDecision& decision, const ChainTarget& target) {
		if (decision.haveMesh && knowsNoWayTo(*world, decision.sourceReach, m_navSystem, target.identity, target.position)) {
			return std::nullopt;
		}
		const world::WorldPoint here = decision.position;
		if (!decision.haveMesh || target.position == here) {
			return target.position;
		}
		const std::optional<world::WorldPoint> end = routeEndFor(here, decision.hisLabel, decision.agentRadius, target.position);
		// Where he once found no way for a thing he lifts first is offered again only when a route, asked while he does other
		// work and no oftener than its verdict lapses, finds one: he would lift the thing only to set it down.
		const auto failed = std::ranges::find(decision.sourceReach.waysToProve, verdictKeyOf(target.identity, target.position), &SourceReachMemo::WayToProve::target);
		if (failed == decision.sourceReach.waysToProve.end() || !end.has_value()) {
			return end;
		}
		const geometry::nav::BeliefFilter				   belief{&decision.memory.knownSegments, &decision.memory.knownOpenings};
		const std::optional<NavigationSystem::RouteAnswer> answer = m_navSystem->takeRouteAnswer(failed->ticket);
		// An answer under a belief he has left since says nothing, and the route is asked again.
		const bool holds = answer.has_value() && failed->beliefVersion == decision.memory.beliefVersion;
		if (holds && answer->outcome == nav::RouteOutcome::Routed) {
			decision.sourceReach.waysToProve.erase(failed);
			return end;
		}
		// Nor does one that failed only for want of a start, as something has come to stand where he asked from.
		const bool isStartBlocked = holds && answer->outcome == nav::RouteOutcome::NoKnownWay && answer->expansions == 0 &&
									!m_navSystem->canStartFrom(failed->askedFrom, belief, decision.entity);
		if (holds && !isStartBlocked) {
			// Under the epoch it was searched in, so one that is already out of date lapses.
			decision.sourceReach.recordVerdict(failed->target, {.connectivityEpoch = answer->labelEpoch, .beliefVersion = decision.memory.beliefVersion}, m_tick);
		} else if (!m_navSystem->routeTicketLive(failed->ticket) && m_navSystem->canStartFrom(here, belief, decision.entity)) {
			failed->ticket = m_navSystem->requestRoute(here, {&*end, 1}, decision.agentRadius, belief, decision.entity);
			failed->beliefVersion = decision.memory.beliefVersion;
			failed->askedFrom = here;
		}
		return std::nullopt;
	}

	float AIDecisionSystem::metersWorth(float points) {
		const auto& distance = assets::PriorityConfig::Get().getDistanceFactorConfig();
		return distance.factor > 0.0F ? points * distance.scale / distance.factor : 0.0F;
	}

	float AIDecisionSystem::boundGoodsSeconds(const ChainDecision& decision) {
		return metersWorth(static_cast<float>(assets::PriorityConfig::Get().getBoundGoodsBonus())) * decision.secondsPerMeter;
	}

	float AIDecisionSystem::boundPileSeconds(const ChainDecision& decision, const ChainOffer& offer, const queries::QueryCandidate& source) const {
		if (!fillsShortage(offer) || source.kind() != queries::CandidateKind::Thing || source.defNameId != offer.goal.item) {
			return 0.0F;
		}
		const ResourceStack* pile = pileAt(offer.goal.item, source.position);
		return pile != nullptr && pile->boundFor == offer.destination.entity() ? boundGoodsSeconds(decision) : 0.0F;
	}

	float AIDecisionSystem::keepMarginMeters() {
		return metersWorth(static_cast<float>(assets::PriorityConfig::Get().getInProgressBonus()));
	}

	std::size_t AIDecisionSystem::lookForTool(
		const ChainDecision& decision, const assets::HaveStep& step, const std::string& toolType, ToolsLookedFor whose, bool everyOne
	) {
		const auto looked = std::ranges::find_if(toolsLooked, [&](const ToolLook& each) {
			return each.toolType == toolType && each.fetch == step.fetch.handle && each.whose == whose;
		});
		const auto at = static_cast<std::size_t>(looked - toolsLooked.begin());
		if (looked == toolsLooked.end()) {
			toolsLooked.push_back({.toolType = toolType, .fetch = step.fetch.handle, .whose = whose});
		} else if (looked->everyOne || !everyOne) {
			return at;
		}
		ToolLook& look = toolsLooked[at];
		// One among his goods, set down as he turns to the work, is the nearest there is: no other serves work that it doesn't.
		if (heldToolOf(*world, decision.entity, decision.inventory, m_registry, toolType, whose == ToolsLookedFor::His) != 0) {
			look.tools.push_back(toolsToGet.size());
			look.everyOne = true;
			toolsToGet.push_back({.through = {.position = decision.position}, .carried = true});
			return at;
		}
		const auto& steps = library->chains[look.fetch.index].steps;
		const auto	query = std::get<assets::GoStep>(steps[0].step).query->handle;
		const ToolSearch search{*world, decision.entity, decision.forWork()};
		queries::QueryRequest request;
		request.query = query;
		request.creature = decision.entity;
		request.position = decision.position;
		request.agentRadius = decision.agentRadius;
		request.memory = &decision.memory;
		request.reach = &decision.sourceReach;
		request.claims = {
			.kinds = std::get<assets::DoStep>(steps[1].step).claims,
			.self = {.colonist = decision.entity},
		};
		askForTool(request, look.toolType, whose, search, kWorkDistanceLimitMeters);
		// The one he is on his way to is kept while it is there to take.
		const ChainProgress& running = decision.currentTask.chain;
		if (const assets::HaveStep* fetching = toolFetchOf(*library, running); fetching != nullptr && fetching->fetch.handle == look.fetch) {
			request.keepKey = verdictKeyOf(running.stepTarget.identity, running.stepTarget.position);
		} else {
			request.keepKey = toolInPack(decision.ownPack, m_registry, toolType);
		}
		// Work takes a tool out of a storage container whatever minimum that keeps.
		queries::QueryWorld queryWorld = queryWorldOf(decision);
		queryWorld.storageContainers = storageContainers(queryWorld.storageContainersStamp);
		const auto refused = [&](const queries::QueryCandidate& candidate) {
			return toolRefused(decision.entity, look.fetch, chainTargetOf(candidate));
		};
		const auto file = [&](const queries::QueryCandidate& candidate) {
			look.tools.push_back(toolsToGet.size());
			toolsToGet.push_back({.source = chainTargetOf(candidate), .through = {.position = candidate.position, .meters = candidate.distance}});
		};
		if (!everyOne) {
			const queries::QueryResult found = evaluator->evaluate(request, queryWorld);
			look.reserved = found.reserved.has_value();
			if (found.target() == nullptr || !refused(*found.target())) {
				if (found.target() != nullptr) {
					file(*found.target());
				}
				look.everyOne = look.tools.empty();
				return at;
			}
		}
		// One a start on failed gives way to the others, as a source does. The only one there is stays: the refusal was for one goal,
		// whose option reads it, and he may want the tool for another.
		request.alternates = kMostToolsWeighed;
		request.keepKey.reset();
		const queries::QueryResult found = evaluator->evaluate(request, queryWorld);
		look.everyOne = true;
		look.tools.clear();
		for (const bool failed : {false, true}) {
			for (const queries::QueryCandidate& candidate : found.ranked) {
				if (refused(candidate) == failed) {
					file(candidate);
				}
			}
		}
		return at;
	}

	void AIDecisionSystem::chooseTool(
		const ChainDecision& decision, std::size_t workIndex, const assets::HaveStep& step, uint32_t definition
	) {
		if (std::ranges::any_of(toolChoices, [&](const ToolChoice& each) {
				return each.workIndex == workIndex && each.definition == definition && each.fetch == step.fetch.handle;
			})) {
			return;
		}
		const std::string&	 toolType = toolToCut(m_registry.getDefinitionById(definition));
		const ChainProgress& running = decision.currentTask.chain;
		const auto*			 fetching = toolFetchOf(*library, running);
		const bool			 afterOne = fetching != nullptr && fetching->fetch.handle == step.fetch.handle &&
							  toolToCut(m_registry.getDefinitionById(running.source.defNameId)) == toolType;
		// The first tool stops at the first thing it serves. Should it serve none, what there is to cut is listed once for the rest.
		bool								firstWeighed = false;
		std::optional<std::vector<CutPlace>> places;
		const auto							serves = [&](std::size_t tool) {
			 const queries::WayPoint through = toolsToGet[tool].through;
			 if (!std::exchange(firstWeighed, true)) {
				 return worksWithin(decision, workIndex, definition, through);
			 }
			 if (!places.has_value()) {
				 places = placesToCut(decision, workIndex, definition);
			 }
			 for (std::size_t index = 0; index < places->size();) {
				 CutPlace& place = (*places)[index];
				 if (through.meters + metersApart(through.position, place.position) > kWorkDistanceLimitMeters) {
					 ++index;
				 } else if (canCut(decision, place.key, place.clears)) {
					 return true;
				 } else {
					 place = places->back();
					 places->pop_back();
				 }
			 }
			 return false;
		};
		ToolChoice choice{.workIndex = workIndex, .definition = definition, .fetch = step.fetch.handle};
		for (const ToolsLookedFor whose : toolLooks(*world, decision.entity, toolType, afterOne ? &running : nullptr)) {
			bool served = false;
			for (const bool everyOne : {false, true}) {
				const ToolLook& look = toolsLooked[lookForTool(decision, step, toolType, whose, everyOne)];
				const auto		first = std::ranges::find_if(look.tools, serves);
				served = first != look.tools.end();
				if (served) {
					choice.tool = *first;
				} else if (!choice.tool.has_value() && !look.tools.empty()) {
					choice.tool = look.tools.front();
				}
				if (served || look.everyOne) {
					break;
				}
			}
			// One of his that is being set aside or set down he hasn't lost.
			if (served || (whose == ToolsLookedFor::His && (toolsLooked[lookForTool(decision, step, toolType, whose, false)].reserved ||
															ownToolToBeSetDown(*world, decision.entity, toolType)))) {
				break;
			}
		}
		toolChoices.push_back(choice);
	}

	std::vector<AIDecisionSystem::CutPlace>
	AIDecisionSystem::placesToCut(const ChainDecision& decision, std::size_t workIndex, uint32_t definition) const {
		std::vector<CutPlace> places;
		if (workChains[workIndex].goalType != GoalType::Marked) {
			for (const PlaceKey& key : decision.memory.worldEntitiesOfDef(definition)) {
				const world::WorldPoint position = decision.memory.getWorldEntity(key)->position;
				if (metersApart(decision.position, position) <= kWorkDistanceLimitMeters) {
					places.push_back({.key = key, .position = position});
				}
			}
			return places;
		}
		const auto takes = [definition](MarkedPlaceGroup group) { return group.defNameId == definition; };
		GoalTaskRegistry::Get().forEachMarkedPlaceNearestFirst(
			library->work[workIndex].mark->handle, decision.position, takes, [&](const GoalTask& goal, float meters) {
				if (const PlaceKey& key = std::get<PlaceKey>(goal.marked->key); meters <= kWorkDistanceLimitMeters && goal.status != GoalStatus::Blocked) {
					places.push_back({.key = key, .position = placeKeyCentre(key), .clears = goal.marked->region.has_value()});
				}
				return meters <= kWorkDistanceLimitMeters;
			}
		);
		return places;
	}

	bool AIDecisionSystem::canCut(const ChainDecision& decision, const PlaceKey& key, bool clears) {
		std::unordered_set<PlaceKey>& cant = clears ? cantClear : cantCut;
		if (cant.contains(key)) {
			return false;
		}
		const KnownWorldEntity* known = decision.memory.getWorldEntity(key);
		if (known == nullptr || m_claims.useHolder(ClaimTarget::worldKey(key), {.colonist = decision.entity}).has_value() ||
			(!clears && onSourceRegrowth && decisionRegrowth(key.defNameId, known->position, decision.now).has_value())) {
			cant.insert(key);
			return false;
		}
		ChainTarget target;
		target.identity = key;
		target.position = known->position;
		if (!chainRouteEnd(decision, target).has_value()) {
			cant.insert(key);
			return false;
		}
		return true;
	}

	bool AIDecisionSystem::worksWithin(
		const ChainDecision& decision, std::size_t workIndex, uint32_t definition, const queries::WayPoint& through
	) {
		const float left = kWorkDistanceLimitMeters - through.meters;
		if (workChains[workIndex].goalType != GoalType::Marked) {
			return std::ranges::any_of(decision.memory.worldEntitiesOfDef(definition), [&](const PlaceKey& key) {
				return metersApart(through.position, decision.memory.getWorldEntity(key)->position) <= left && canCut(decision, key);
			});
		}
		bool	   within = false;
		const auto takes = [definition](MarkedPlaceGroup group) { return group.defNameId == definition; };
		GoalTaskRegistry::Get().forEachMarkedPlaceNearestFirst(
			library->work[workIndex].mark->handle, through.position, takes, [&](const GoalTask& goal, float meters) {
				if (meters > left) {
					return false;
				}
				within = goal.status != GoalStatus::Blocked &&
						 canCut(decision, std::get<PlaceKey>(goal.marked->key), goal.marked->region.has_value());
				return !within;
			}
		);
		return within;
	}

	uint64_t AIDecisionSystem::lookForTools(const ChainDecision& decision, const ChainOffer& offer) {
		const assets::HaveStep* step = assets::toolStepOf(*library, offer.chain);
		if (step == nullptr) {
			return 0;
		}
		uint64_t   stamp = 0xCBF29CE484222325ULL;
		const auto mix = [&stamp](uint64_t value) { stamp = (stamp ^ value) * 0x100000001B3ULL; };
		const auto look = [&](uint32_t definition) {
			const auto* source = m_registry.getDefinitionById(definition);
			if (decision.memory.worldEntitiesOfDef(definition).empty() || holdsOwnToolToCut(*world, decision.entity, decision.inventory, decision.currentTask, m_registry, source)) {
				return;
			}
			chooseTool(decision, offer.work.index, *step, definition);
			const ToolToGet* tool = toolFirst(decision, offer.work.index, offer.chain, source);
			mix(definition);
			mix(tool == nullptr ? 0U : tool->carried ? 1U : std::hash<world::WorldPoint>{}(tool->through.position));
		};
		const GoalTask* goal = GoalTaskRegistry::Get().getGoal(offer.goal.goalId);
		if (goal != nullptr && goal->marked.has_value()) {
			look(goal->destinationDefNameId);
		} else {
			for (const uint32_t definition : m_registry.harvestablesYielding(offer.goal.item)) {
				look(definition);
			}
		}
		return stamp;
	}

	const AIDecisionSystem::ToolToGet* AIDecisionSystem::toolFirst(
		const ChainDecision& decision, std::size_t workIndex, assets::EntryHandle<assets::ChainEntry> chain, const assets::AssetDefinition* definition
	) const {
		const assets::HaveStep* step = assets::toolStepOf(*library, chain);
		if (step == nullptr || holdsOwnToolToCut(*world, decision.entity, decision.inventory, decision.currentTask, m_registry, definition)) {
			return nullptr;
		}
		const uint32_t cut = m_registry.getDefNameId(definition->defName);
		const auto	   chosen = std::ranges::find_if(toolChoices, [&](const ToolChoice& each) {
			return each.workIndex == workIndex && each.definition == cut && each.fetch == step->fetch.handle;
		});
		return chosen != toolChoices.end() && chosen->tool.has_value() ? &toolsToGet[*chosen->tool] : nullptr;
	}

	queries::GateAnswer AIDecisionSystem::mayCut(const ChainDecision& decision, const ChainOffer& offer, uint32_t definition) const {
		const assets::AssetDefinition* source = m_registry.getDefinitionById(definition);
		const ToolToGet*			   tool = toolFirst(decision, offer.work.index, offer.chain, source);
		if (tool == nullptr && !holdsOwnToolToCut(*world, decision.entity, decision.inventory, decision.currentTask, m_registry, source)) {
			return false;
		}
		if (decision.priorities != nullptr) {
			const GoalTaskRegistry& goals = GoalTaskRegistry::Get();
			const GoalTask&			goal = *goals.getGoal(offer.goal.goalId);
			const GoalTask&			root = *goals.getGoal(offer.goal.rootGoalId);
			const auto				row = workRowOf({.work = offer.work, .goal = goal, .root = root, .item = offer.goal.item, .source = definition});
			if (decision.priorities->settings[row.index].forbidden) {
				return false;
			}
		}
		return {true, tool != nullptr ? &tool->through : nullptr};
	}

	queries::QueryWorld AIDecisionSystem::queryWorldOf(const ChainDecision& decision) {
		queries::QueryWorld queryWorld{
			.navigation = m_navSystem,
			.ground = ground,
			.claims = &m_claims,
			.world = world,
			.piles = m_loosePiles,
			.cutWork = cutWork,
			.regrowth = onSourceRegrowth ? &decisionRegrowth : nullptr,
			.now = decision.now,
			.recentSightingGameMinutes = assets::MemoryConfig::Get().recentSightingGameMinutes(),
			.generator = &decision.draws,
			.routeEnds = &m_routeEnds,
			.builderStands = &builderStands,
			.construction = m_constructionWorld,
		};
		queryWorld.ownPack = decision.ownPack;
		queryWorld.ownPackStamp = decision.ownPackStamp;
		queryWorld.givenTools = decision.givenTools;
		queryWorld.givenToolsStamp = decision.givenToolsStamp;
		if (const auto* items = world->tryGetSystem<PlacedItemSystem>()) {
			queryWorld.placedItems = &items->items();
		}
		if (const auto* marks = world->tryGetSystem<MarkSystem>()) {
			queryWorld.marks = &marks->registry();
		}
		return queryWorld;
	}

	queries::QueryResult AIDecisionSystem::askChainQuery(
		const ChainDecision&					decision,
		ChainOffer&								offer,
		const EvaluatedOption&					option,
		assets::EntryHandle<assets::QueryEntry> query,
		uint8_t									kinds,
		std::size_t								alternates,
		std::optional<PlaceKey>					keep,
		std::optional<uint16_t>					keepSpot,
		std::optional<float>					mealShortfall,
		float									keepWorthSeconds
	) {
		queries::QueryRequest request;
		request.query = query;
		request.creature = decision.entity;
		request.sharedOnly = sharedGoodsOnly(offer.kind);
		request.position = decision.position;
		request.agentRadius = decision.agentRadius;
		request.memory = &decision.memory;
		request.reach = &decision.sourceReach;
		if (const auto* traits = world->getComponent<Traits>(decision.entity)) {
			request.traits = traits->ids;
		}
		request.claims = {
			.kinds = kinds,
			.needs = offer.needs,
			.tier = option.tier,
			.bumps = assets::PriorityConfig::Get().bumps(option.tier),
			.wanted = std::max(offer.goal.quantity, 1U),
			.mealShortfall = mealShortfall,
			.self = {.colonist = decision.entity},
		};
		request.alternates = alternates;
		const GoalTask*	   goal = offer.goal.goalId != 0 ? GoalTaskRegistry::Get().getGoal(offer.goal.goalId) : nullptr;
		queries::QueryGoal queryGoal;
		if (goal != nullptr) {
			queryGoal = queryGoalOf(*world, m_registry, m_constructionWorld, *goal, offer.goal.item, offer.goal.refills);
			request.goal = &queryGoal;
		}
		request.keepKey = keep;
		request.keepSpot = keepSpot;
		request.keepStrip = heldStrip(decision.currentTask, offer);
		if (const auto* strips = world->tryGetSystem<StripSystem>(); strips != nullptr && request.keepStrip.has_value()) {
			request.keepStripAt = strips->placeReached(decision.entity, *request.keepStrip);
		}
		request.decisionDraws = true;
		// Shut in as far as his ground tells, or still, while no wall he knows stands between him and where a stroll found it.
		if (offer.drawsPlace && !offer.searches() && decision.haveMesh) {
			const std::optional<world::WorldPoint> shutInAt = decision.sourceReach.shutInAt(
				{.connectivityEpoch = m_navSystem->connectivityEpoch(), .beliefVersion = decision.memory.beliefVersion}, m_tick
			);
			request.drawsInsideWalls = decision.sourceReach.isShutIn() || (shutInAt.has_value() &&
				!m_navSystem->wallBlocksWalking(
					*shutInAt, decision.position, {.knownSegments = &decision.memory.knownSegments, .knownOpenings = &decision.memory.knownOpenings}
				));
		}
		if (offer.supply.has_value()) {
			request.supply = offer.supply;
			request.withinMeters = kWorkDistanceLimitMeters;
			// The seed for a strip is brought to it, and not to the middle of its field.
			if (goal != nullptr && goal->type == GoalType::Sow && offer.source.resolved()) {
				request.supply->wanted = request.claims.wanted;
				queryGoal.destinationPosition = offer.source.position;
			}
			request.sourcesNear = offer.sourcesNear;
			if (offer.sourcesNear.has_value()) {
				request.neededFromAfar = pilesKnown(decision, offer.goal.item).awaited;
				request.setOutFor = offer.pileSetOutFor;
			}
		}
		// The source a work entry's take cuts is none of a creature's that may not cut it (mayCut), nor is one whose cut his
		// carry or the storage container has too little room for (ChainOffer::cutRoom): the smaller of what the option plans and
		// the most a cut gives.
		const auto cuttable = [&](uint32_t definition) -> queries::GateAnswer {
			const assets::AssetDefinition* source = m_registry.getDefinitionById(definition);
			if (source == nullptr || !source->capabilities.harvestable.has_value()) {
				return true;
			}
			const queries::GateAnswer takes = mayCut(decision, offer, definition);
			const uint32_t			  unbounded = std::numeric_limits<uint32_t>::max();
			if (!takes.admits || (offer.cutRoom.carry == unbounded && offer.cutRoom.container == unbounded)) {
				return takes;
			}
			const uint32_t most = source->capabilities.harvestable->amountMax;
			if (offer.cutRoom.carry < forGoalAmount({.need = offer.goal.quantity, .source = most})) {
				offer.carryGated = true;
				return false;
			}
			if (offer.cutRoom.container < forGoalAmount({.need = offer.cutRoom.asks, .source = most})) {
				offer.containerGated = true;
				return false;
			}
			return takes;
		};
		const assets::WorkEntry* work = offer.work.valid() ? &library->work[offer.work.index] : nullptr;
		if (work != nullptr && work->source.has_value() && work->source->handle == query && workChains[offer.work.index].cutsSource) {
			request.gate = queries::DefinitionGate::of(cuttable);
			// Each room as the gate reads it: one that holds the whole of what the option plans turns nothing away.
			const uint32_t unbounded = std::numeric_limits<uint32_t>::max();
			const uint32_t carry = offer.cutRoom.carry < offer.goal.quantity ? offer.cutRoom.carry : unbounded;
			const uint32_t container = offer.cutRoom.container < offer.cutRoom.asks ? offer.cutRoom.container : unbounded;
			request.gateStamp = ((uint64_t{carry} << 32U) | container) ^ lookForTools(decision, offer);
			// The tree he cuts or walks to holds unless another beats it by more than the in-progress margin.
			request.keepMarginMeters = keepMarginMeters();
		}
		request.keepWorthSeconds = keepWorthSeconds;
		// A work entry's source refused him a short while ago gives way to the next, and so does a pile he has too little room
		// for: toward a root he gathers for, one is a leg of the trip only with room for all it gives him toward the root.
		std::array<bool, 2> anyFits{}; // by prefer class
		const auto			refuses = [&](const queries::QueryCandidate& candidate) {
			 const bool fits = !offer.topUpCarry.has_value() || *offer.topUpCarry >= candidate.claimQuantity;
			 anyFits[candidate.preferClass] = anyFits[candidate.preferClass] || fits;
			 return !fits || chainRefused(decision.entity, offer, chainTargetOf(candidate));
		};
		const bool asksSource = work != nullptr && work->source.has_value() && work->source->handle == query;
		// What a source is favored by is spread over the most any trip back is for (returnTripPerUnit), which other work may yet
		// raise: it counts for most spread over this one's units, and for less and less beyond, so the cheapest with all of it and
		// the cheapest without any are kept.
		const auto comingBack = [&](const queries::QueryCandidate& candidate) -> std::array<float, 2> {
			if (!joinsLoad(*candidate.trip)) {
				return {std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity()};
			}
			const queries::SupplyTrip back = queries::returnTrip(*tripFor(decision, offer, candidate), static_cast<float>(*offer.returnWanted));
			const float				  perUnit = tripCostPerUnit(back);
			return {weighedCostPerUnit(back, perUnit, back.wanted), perUnit};
		};
		const bool wasRefused = std::ranges::find(chainRefusals, decision.entity, &ChainRefusal::creature) != chainRefusals.end();
		const bool passesOver = asksSource && (offer.topUpCarry.has_value() || wasRefused);
		if (passesOver) {
			request.refusal = queries::CandidateRefusal::of(refuses);
		}
		// What is refused, or ranked below as more than he can lift, he may still come back for.
		const bool ranksByLift = asksSource && offer.supply.has_value() && offer.supply->mostLifted < std::numeric_limits<uint32_t>::max();
		if ((passesOver || ranksByLift) && offer.supply.has_value() && offer.returnWanted.has_value()) {
			request.comingBack = queries::CandidateCosts::of(comingBack);
		}
		queries::QueryWorld queryWorld = queryWorldOf(decision);
		if (evaluator->readsStorageContainers(query)) {
			queryWorld.storageContainers = storageContainersFor(offer.goal.rootGoalId, queryWorld.storageContainersStamp);
		}
		queries::QueryResult result = evaluator->evaluate(request, queryWorld);
		if (asksSource) {
			offer.noPileFits = result.target() == nullptr && result.refused.has_value() && !anyFits[result.refused->preferClass];
		}
		return result;
	}

	uint32_t AIDecisionSystem::seedToBring(const ChainDecision& decision, const ChainOffer& offer, const fields::StripKey& key) const {
		const auto*		 strips = world->tryGetSystem<StripSystem>();
		const OpenStrip* strip = strips != nullptr ? strips->find(key) : nullptr;
		// For a strip he holds he goes for seed once, and for none when it was to be sown on credit.
		const ChainProgress& running = decision.currentTask.chain;
		const bool isProvidedFor = heldStrip(decision.currentTask, offer) == key && (running.goodsTaken || running.goal.quantity == 0);
		return strip != nullptr && !isProvidedFor ? strips->seedToBring(decision.entity, *strip, offer.source.position) : 0U;
	}

	void AIDecisionSystem::settleIdlePlace(const ChainDecision& decision, ChainOffer& offer, const EvaluatedOption& option) {
		const assets::EntryHandle<assets::QueryEntry> query = offer.idleRow->about->handle;
		std::optional<IdlePlace>&					  idle = world->getComponent<Memory>(decision.entity)->lastPlaces.idle;
		const bool									  sameRow = idle.has_value() && idle->query == query;
		if (sameRow && idle->drawnFrom.has_value() && decision.now < idle->keptUntil) {
			return;
		}
		const queries::QueryResult drawn =
			askChainQuery(decision, offer, option, query, 0, 0, std::nullopt, std::nullopt, std::nullopt);
		if (const queries::QueryCandidate* place = drawn.target()) {
			const std::vector<assets::FromRow>& rows = library->queries[query.index].from;
			idle = IdlePlace{
				.query = query,
				.position = place->position,
				.drawnFrom = std::ranges::find(rows, place->sourceRow, &assets::FromRow::row)->source,
				.keptUntil = decision.now + (static_cast<double>(offer.idleRow->keepHours) * kSimulationSecondsPerGameHour)
			};
		} else if (!sameRow || idle->drawnFrom.has_value()) {
			idle = IdlePlace{.query = query, .position = decision.position};
		}
	}

	void AIDecisionSystem::resolveChainTarget(const ChainDecision& decision, ChainOffer& offer, EvaluatedOption& option) {
		option.status = OptionStatus::NoSource;
		// While the creature runs this option, the target it chose is asked first and kept while it survives.
		const ChainProgress& running = decision.currentTask.chain;
		const bool			 sameEntry = running.active() && running.entryKind == offer.kind && running.frames[0].chain == offer.chain &&
							   running.work == offer.work && (offer.leavesGoods || running.goal.goalId == offer.goal.goalId) &&
							   running.goal.item == offer.goal.item && running.goal.uniqueItem == offer.goal.uniqueItem;
		const auto keptKey = [sameEntry](const ChainTarget& chosen) -> std::optional<PlaceKey> {
			const PlaceKey* key = placeKeyOf(chosen.identity);
			return sameEntry && key != nullptr ? std::optional(*key) : std::nullopt;
		};
		// A work entry's source query picks its source, the goal's spot he holds asked first. One thing hauled by its id lies
		// where it lies.
		const assets::WorkEntry* work = offer.work.valid() ? &library->work[offer.work.index] : nullptr;
		if (work != nullptr && work->source.has_value() && offer.goal.uniqueItem == kInvalidEntity) {
			const SpotIndex*			  heldSpot = sameEntry && running.source.claimKind == assets::ClaimKind::Slot
														 ? std::get_if<SpotIndex>(&running.source.identity)
														 : nullptr;
			const std::optional<uint16_t> keptSpot =
				heldSpot != nullptr ? std::optional(static_cast<uint16_t>(heldSpot->value)) : std::nullopt;
			const uint8_t	  kinds = workChains[offer.work.index].claimsOnSource;
			const WorkChains& resolved = workChains[offer.work.index];
			// The source he heads for holds by the in-progress margin: a cut's in its query (askChainQuery), a pickup's or a
			// withdraw's here (turnsFor), so its query is asked again only when it picks another. A builder spot is kept while it
			// serves.
			const std::optional<PlaceKey> heading = keptKey(running.source);
			const bool					  fetches = resolved.fetches && !resolved.cutsSource;
			const auto					  ask = [&](std::optional<PlaceKey> keep, float worthSeconds = 0.0F) {
				   return askChainQuery(decision, offer, option, work->source->handle, kinds, 0, keep, keptSpot, std::nullopt, worthSeconds);
			};
			// The nearest pile cut for the minimum he fills is asked first, with its bonus to win by over the best other
			// (boundPileSeconds). What tops a load up is only the cheapest, or a far one would hide what lies beside him.
			const std::optional<PlaceKey> cutForIt = fetches && !resolved.withdraws && offer.goal.refills &&
															 !offer.supply->carriesSome
														 ? pilesKnown(decision, offer.goal.item).nearestFor(offer.destination.entity())
														 : std::nullopt;
			const float					  worth = boundGoodsSeconds(decision);
			queries::QueryResult		  picked = fetches ? ask(cutForIt, worth) : ask(heading);
			if (fetches && heading.has_value() && !running.goodsTaken && picked.target() != nullptr &&
				!sameChainTarget(chainTargetOf(*picked.target()), running.source)) {
				const queries::QueryCandidate other = *picked.target();
				picked = ask(heading);
				const queries::QueryCandidate* kept = picked.target();
				if (kept == nullptr || !sameChainTarget(chainTargetOf(*kept), running.source) || turnsFor(decision, offer, *kept, other)) {
					picked = ask(cutForIt, worth);
				}
			}
			// A query that cannot answer names no source either: its row would name none.
			offer.knowsNoSource = (resolved.cutsSource || resolved.fetches) &&
								  (picked.outcome == queries::QueryOutcome::NothingKnown || picked.outcome == queries::QueryOutcome::AllExcluded ||
								   picked.outcome == queries::QueryOutcome::FactNotAnswered);
			// A remembered thing, or a storage container, another holds ahead of the pick is shown as its own Reserved row, so
			// the player sees why the nearer one is not taken; a builder spot reads Reserved only while every one is held.
			if ((picked.target() != nullptr || picked.refused.has_value()) && picked.reserved.has_value() &&
				(picked.reserved->kind() == queries::CandidateKind::Thing || picked.reserved->kind() == queries::CandidateKind::StorageContainer)) {
				offer.heldAhead = picked.reserved;
				offer.heldAheadBy = picked.reservedBy;
			}
			// What he can't take now may be what he comes back for, and so may one no better to take now than the pick.
			for (const std::optional<queries::QueryCandidate>& back : picked.cheapestBack) {
				if (back.has_value()) {
					noteReturnTrip(decision, offer, *back);
				}
			}
			if (picked.target() == nullptr && picked.refused.has_value()) {
				option.targetDefNameId = picked.refused->defNameId;
				return;
			}
			if (!takeQueryPick(picked, offer.source, option)) {
				return;
			}
			offer.trip = tripFor(decision, offer, picked.ranked.front());
			offer.sourceLeft = picked.ranked.front().left;
			noteReturnTrip(decision, offer, picked.ranked.front());
			if (const auto* strip = std::get_if<fields::StripKey>(&offer.source.identity); strip != nullptr && strip->work == fields::StripWork::Sow) {
				offer.goal.quantity = offer.isOnCredit ? 0U : seedToBring(decision, offer, *strip);
				if (offer.goal.quantity > 0) {
					offer.goal.quantity = std::min(offer.goal.quantity, liftForWork(decision, offer.goal.item));
					if (offer.goal.quantity == 0) {
						option.status = OptionStatus::NoRoom;
						return;
					}
				}
			}
		}
		const ChainStart start{.chain = offer.chain, .target = offer.target, .source = offer.source, .destination = offer.destination, .goal = offer.goal};
		const ActionSystem::ReachedStep reached = decision.actions->firstReachedStep(decision.entity, decision.inventory, start);
		offer.takes = reached.go != nullptr && reached.acting != nullptr && performs<assets::TakeEffect>(*library, reached.acting->action.handle);
		offer.takesMealAmount =
			offer.takes && (reached.acting->amount == assets::StepAmount::Meal || reached.acting->amount == assets::StepAmount::Full);
		// The act it walks to first consumes, so nothing before it fetched: it eats what it carries.
		offer.eatsCarried = reached.acting != nullptr && performs<assets::ConsumeEffect>(*library, reached.acting->action.handle);
		// A need's option asks a nearest-of round, widened by the query of the `go` it reaches (roundWideningOf). A search for
		// a need's source draws a place, as any idle row's walk does.
		const bool		  meetsNeed = offer.kind == ChainEntryKind::Need && !offer.searches();
		const std::size_t round = meetsNeed && reached.go != nullptr && reached.go->query
									  ? kNearestOfCount << decision.sourceReach.queryWidening(reached.go->query->handle.index)
									  : 0;
		ChainTarget						first;
		if (reached.go == nullptr) {
			// A chain that acts before it walks acts where the creature stands.
			first = placeAt(decision.position);
		} else if (reached.go->to == assets::StepTarget::Target) {
			first = offer.target;
		} else if (reached.go->to == assets::StepTarget::Destination) {
			first = offer.destination;
		} else if (reached.go->to == assets::StepTarget::Source) {
			first = offer.source;
		}
		// Work whose source takes a tool he goes for first is still work on that source: it names it, and is as far as the
		// walk by way of the tool.
		const ToolToGet* const tool =
			offer.source.resolved() ? toolFirst(decision, offer.work.index, offer.chain, m_registry.getDefinitionById(offer.source.defNameId)) : nullptr;
		// The place the running chain walks to at its first `go`, or acts at in the `do` after it, is kept as it is: asking
		// the query again would draw a new one. A later leg's place is not the option's first target.
		// So is the place a chain of a need it serves walks to, when this option's first `go` asks the query that drew it.
		// A drawn place whose route failed, or waits on ground still to be meshed, is not kept: a drawn point is worth no
		// more than the next draw.
		const NavState walk = decision.currentTask.navState;
		const bool	   drawnAndFailed = offer.drawsPlace && (walk == NavState::CantFindWayTo || walk == NavState::AwaitingMesh);
		const bool	   walksToPlace = running.active() && !drawnAndFailed && running.stepTarget.kind() == ChainTarget::Kind::Place &&
								  reached.go != nullptr && reached.go->query.has_value();
		const bool sharesNeedsPlace = walksToPlace && offer.kind == ChainEntryKind::Need && running.entryKind == ChainEntryKind::Need &&
									  (offer.needs & running.needs) != 0 && walkedQuery(*library, running) == reached.go->query->handle;
		const bool keepsPlace = walksToPlace && ((sameEntry && atFirstGo(*library, running, offer.chain, reached)) || sharesNeedsPlace);
		// An episode's first walk goes to the target its pick drew, and a burst's walk to the one the chain runner drew for it:
		// the option asks no query of its own, which would draw another at each decision.
		const bool episodeWalk = offer.kind == ChainEntryKind::LowMood && offer.target.resolved() && reached.go != nullptr && !reached.go->to;
		if (tool != nullptr && tool->carried) {
			first = offer.source;
		} else if (tool != nullptr) {
			first = tool->source;
			offer.target = first;
		} else if (keepsPlace) {
			first = running.stepTarget;
			offer.target = first;
		} else if (episodeWalk) {
			first = sameEntry && running.stepTarget.resolved() ? running.stepTarget : offer.target;
		} else if (reached.go != nullptr && reached.go->query.has_value()) {
			// A chain whose first `go` asks a query picks its first target, a need's with a nearest-of round. A need's
			// query also asks first the source another need's chain heads for, so two needs met at one place keep the
			// place he walks to.
			// On a later leg of this chain the target walked to is that leg's, not one this query picked: nothing is kept.
			offer.onLaterLeg = sameEntry && running.depth == 1 && !atFirstGo(*library, running, offer.chain, reached);
			std::optional<PlaceKey> keep = offer.onLaterLeg ? std::nullopt : keptKey(running.stepTarget);
			if (!keep.has_value() && !offer.onLaterLeg && meetsNeed) {
				// A kept target is taken alone, so one this chain refuses would leave the option nothing: it is not kept.
				const ChainTarget* heading = decision.currentTask.needSourceHeadingFor();
				const PlaceKey*	   headingKey = heading != nullptr ? placeKeyOf(heading->identity) : nullptr;
				if (headingKey != nullptr && !chainRefused(decision.entity, offer, *heading)) {
					keep = *headingKey;
				}
			}
			// A meal is sized to the needs the option serves at each decision, so one who turns critical on the way takes the
			// larger meal.
			offer.meal = reached.acting != nullptr && reached.acting->amount == assets::StepAmount::Meal && offer.needs != 0;
			if (offer.idleRow != nullptr && offer.idleRow->about) {
				settleIdlePlace(decision, offer, option);
			}
			const queries::QueryResult picked = askChainQuery(
				decision, offer, option, reached.go->query->handle, reached.acting != nullptr ? reached.acting->claims : uint8_t{0},
				round > 0 ? round - 1 : 0, keep, std::nullopt, offer.meal ? std::optional(mealShortfallOf(decision.needs, offer.chain)) : std::nullopt
			);
#ifdef DEVELOPMENT_BUILD
			if (meetsNeed) {
				needSourceVisits += picked.visits;
			}
#endif
			if (!takeQueryPick(picked, first, option)) {
				const auto* key = std::get_if<fields::StripKey>(&offer.source.identity);
				const bool	fetchesSeed = key != nullptr && key->work == fields::StripWork::Sow && offer.goal.quantity > 0;
				const auto* strips = fetchesSeed ? world->tryGetSystem<StripSystem>() : nullptr;
				const OpenStrip* strip = strips != nullptr ? strips->find(*key) : nullptr;
				if (strip != nullptr && !offer.isOnCredit && strips->mayBeginOnCredit(decision.entity, *strip, offer.source.position)) {
					offer.isOnCredit = true;
					option.reservedBy = {};
					resolveChainTarget(decision, offer, option);
				}
				return;
			}
			// A refused pick gives way to the next candidate the query already ranked that is not refused; no query is
			// asked again, so with every ranked candidate refused the option has none.
			const auto refused = [&](const queries::QueryCandidate& candidate) {
				return chainRefused(decision.entity, offer, chainTargetOf(candidate));
			};
			std::size_t chosen = 0;
			while (chosen < picked.ranked.size() && refused(picked.ranked[chosen])) {
				++chosen;
			}
			if (chosen == picked.ranked.size()) {
				option.targetDefNameId = first.defNameId;
				offer.refused = true;
				return;
			}
			first = chainTargetOf(picked.ranked[chosen]);
			offer.target = first;
			keepNearestOf(picked, chosen, offer, refused);
		}
		if (!first.resolved()) {
			return;
		}
		// A structure is worked from the nearest point a creature stands on, its own place where that is walkable (a
		// built wall's line reads as clear ground, and the route asked for it ends beside the wall); with none, it is no
		// source. That point is the target from here on: reach-tested, its route verdict kept, and its route asked, as
		// any target there. Its distance is its own place's. A site that takes deliveries anywhere is not snapped: its
		// stands are found as it is walked to. Nor is a placed item ordered taken apart, which is worked from where any
		// placed item is.
		const bool structure = first.kind() == ChainTarget::Kind::Entity && first.entity() != kInvalidEntity &&
							   world->isAlive(first.entity()) && world->hasComponent<StructureBlueprint>(first.entity()) &&
							   !isOrderedApart(*world, first.entity()) && !takesDeliveriesAnywhere(*world, first.entity());
		std::optional<world::WorldPoint> structurePlace;
		if (structure && decision.haveMesh) {
			structurePlace = first.position;
			option.targetPosition = first.position;
			option.distanceToTarget = metersApart(decision.position, first.position);
			const std::optional<world::WorldPoint> standing = m_navSystem->nearestPathablePoint(first.position);
			if (!standing.has_value()) {
				return;
			}
			const world::WorldPoint stand = *standing;
			first.position = stand;
			first.goal = stand;
			ChainTarget& walked = reached.go == nullptr || !reached.go->to || *reached.go->to == assets::StepTarget::Target ? offer.target
								  : *reached.go->to == assets::StepTarget::Destination									  ? offer.destination
																														  : offer.source;
			walked.position = stand;
			walked.goal = stand;
		}
		const uint32_t namedDefinition = tool != nullptr ? offer.source.defNameId : first.defNameId;
		// A start of this option on this target failed a short while ago; a kept place is the running chain's own.
		if (!keepsPlace && chainRefused(decision.entity, offer, first)) {
			option.targetDefNameId = namedDefinition;
			offer.refused = true;
			return;
		}
		// The target work names itself, where no query passed over what claims take, is reserved while another holds the
		// use a step of its chain would take on it, wherever it lies; a thing he carries is his.
		const ChainTarget& named = offer.target;
		const bool		   takesUse = offer.work.valid() &&
								 (workChains[offer.work.index].claimsOnTarget & (1U << static_cast<unsigned>(assets::ClaimKind::Use))) != 0;
		const bool carried =
			named.entity() != kInvalidEntity && decision.inventory.carryingPackagedEntity == static_cast<uint64_t>(named.entity());
		if (const std::optional<ClaimTarget> held = named.claimedTarget(); offer.kind == ChainEntryKind::Work && takesUse && held.has_value() && !carried) {
			if (const auto holder = m_claims.useHolder(*held, {.colonist = decision.entity})) {
				option.status = OptionStatus::Reserved;
				option.reservedBy = holder->colonist;
				option.targetPosition = first.position;
				option.targetDefNameId = first.defNameId;
				option.distanceToTarget = metersApart(decision.position, first.position);
				return;
			}
		}
		// So is the destination whose one slot a step of its chain holds (a station), while another holds that slot.
		const EntityID slotted = offer.destination.entity();
		if (offer.kind == ChainEntryKind::Work && workChains[offer.work.index].holdsDestinationSlot && slotted != kInvalidEntity) {
			if (const auto holder = m_claims.slotHolder(ClaimTarget::entity(slotted), kAnySlot, {.colonist = decision.entity})) {
				option.status = OptionStatus::Reserved;
				option.reservedBy = holder->colonist;
				option.stationInUse = true;
				option.targetPosition = first.position;
				option.targetDefNameId = first.defNameId;
				option.distanceToTarget = metersApart(decision.position, first.position);
				return;
			}
		}
		// The first target and the destination are reach-tested at selection: no verdict, and joined to where he stands. A
		// drawn place he walks to has its route already and was tested when it was drawn, so a walking wander's decision,
		// every frame, asks nav nothing.
		// A site that takes deliveries anywhere is reached when any stand of it is.
		const auto routeEnd = [&](const ChainTarget& target) {
			const std::optional<world::WorldPoint> own = chainRouteEnd(decision, target);
			if (own.has_value() || !decision.haveMesh ||
				knowsNoWayTo(*world, decision.sourceReach, m_navSystem, target.identity, target.position)) {
				return own;
			}
			return sitesReached.nearestStand(
				*world,
				m_constructionWorld,
				*m_navSystem,
				target.entity(),
				target.position,
				{.position = decision.position, .label = decision.hisLabel, .radiusMeters = decision.agentRadius}
			);
		};
		const std::optional<world::WorldPoint> end = keepsPlace && offer.drawsPlace ? std::optional(first.goal) : routeEnd(first);
		if (!end.has_value()) {
			return;
		}
		// A destination nothing walks to (a structure worked from a spot beside it, or one a cut leaves its goods for) is not
		// tested.
		const bool walksToDestination =
			!offer.work.valid() || (workChains[offer.work.index].walksToDestination && !offer.leavesGoods);
		if (walksToDestination && offer.destination.resolved() &&
			!destinationReachable(offer.destination.position, first.position, [&](world::WorldPoint) {
				return routeEnd(offer.destination).has_value();
			})) {
			return;
		}
		offer.first = first;
		option.status = OptionStatus::Available;
		option.targetPosition = structurePlace.has_value() || first.goal != first.position ? first.goal : *end;
		option.targetReachable = true;
		option.targetDefNameId = namedDefinition;
		const PlaceKey* firstPlace = placeKeyOf(first.identity);
		const auto*		firstCreature = std::get_if<MoverKey>(&first.identity);
		option.sourceKey = firstPlace != nullptr	  ? std::optional(*firstPlace)
						   : firstCreature != nullptr ? std::optional(creatureVerdictKey(firstCreature->entity))
													  : std::nullopt;
		option.targetIsPlace = first.kind() == ChainTarget::Kind::Place;
		option.distanceToTarget = tool != nullptr ? tool->through.meters + metersApart(tool->through.position, offer.source.position)
												  : metersApart(decision.position, offer.workedAt.value_or(structurePlace.value_or(first.position)));
		// Work whose source query ranks its sources by the whole trip, to the source and on to the goal's destination, and
		// which walks first to that source, or to its tool, is as far as that whole trip.
		if (offer.work.valid() && workChains[offer.work.index].ranksByTrip && reached.go != nullptr &&
			(tool != nullptr || reached.go->to == assets::StepTarget::Source) && offer.destination.resolved()) {
			option.distanceToTarget += metersApart(tool != nullptr ? offer.source.position : first.position, offer.destination.position);
			offer.wholeTrip = true;
		}
	}

	AIDecisionSystem::Arrival AIDecisionSystem::reconsiderOnArrival(EntityID entity) {
		auto*		  task = world->getComponent<Task>(entity);
		auto*		  position = world->getComponent<Location>(entity);
		auto*		  needs = world->getComponent<NeedsComponent>(entity);
		auto*		  memory = world->getComponent<Memory>(entity);
		auto*		  inventory = world->getComponent<Inventory>(entity);
		auto*		  movementTarget = world->getComponent<MovementTarget>(entity);
		auto*		  sourceReach = world->getComponent<SourceReachMemo>(entity);
		const auto*	  creature = creatureOf(entity);
		ActionSystem* actions = world->tryGetSystem<ActionSystem>();
		if (task == nullptr || position == nullptr || needs == nullptr || memory == nullptr || inventory == nullptr || movementTarget == nullptr ||
			sourceReach == nullptr || creature == nullptr || actions == nullptr || library == nullptr || evaluator == nullptr ||
			!task->chain.active()) {
			return Arrival::GoesOn;
		}
		ensureClaimIndex();
		const auto*	  radius = world->getComponent<AgentRadius>(entity);
		const bool	  haveMesh = m_navSystem != nullptr && m_navSystem->hasMesh();
		foundation::Pcg32 draws = world->drawsFor(entity, DrawPurpose::ArrivalDecision);
		ChainDecision	  decision{
			.entity = entity,
			.position = position->point,
			.needs = *needs,
			.memory = *memory,
			.currentTask = *task,
			.inventory = *inventory,
			.sourceReach = *sourceReach,
			.agentRadius = radius != nullptr ? radius->radiusMeters : 0.3F,
			.haveMesh = haveMesh,
			.hisLabel = haveMesh ? m_navSystem->componentAt(position->point) : geometry::nav::kNoComponent,
			.actions = actions,
			.now = world->getSystem<TimeSystem>().simulationSeconds(),
			.priorities = prioritiesOf(entity),
			.draws = draws,
		};
		forgetLastDecision();
		arrivalOptions.clear();
		addNeedOptions(decision, *creature, arrivalOptions, &task->chain);

		// Where the walk ends the sibling serving more of the needs that seek ranks first, ahead of the arriving chain's
		// in-progress bonus: a need that crossed seek on the way is met in the same stop.
		const auto ranksAbove = [](const EvaluatedOption& option, const EvaluatedOption& other) {
			if (option.tier != other.tier) {
				return option.tier < other.tier;
			}
			if (option.needsServed != other.needsServed) {
				return option.needsServed > other.needsServed;
			}
			return EvaluatedOption::higherPriority(option, other);
		};
		const EvaluatedOption* best = nullptr;
		for (EvaluatedOption& option : arrivalOptions.options) {
			if (option.status != OptionStatus::Available || option.chainOffer >= chainOffers.size()) {
				continue;
			}
			rankChainOption(option, *task);
			if (best == nullptr || ranksAbove(option, *best)) {
				best = &option;
			}
		}
		// Another chain ranking first starts in his chain's place only where he stands, so no trip is walked twice.
		if (best != nullptr && !chainMatches(chainOffers[best->chainOffer], *task) &&
			sameChainTarget(chainOffers[best->chainOffer].first, task->chain.stepTarget)) {
			// A replacement that does not start leaves him his own chain as it was, with no refusal on the spot he stands
			// at: the trip he walked is not lost to it.
			const Task		  arrived = *task;
			const std::size_t refusals = chainRefusals.size();
			// Set down before the attempt, as any selection does; a failed one leaves it down, which only loses a carry.
			setDownCarriedPackage(entity, *inventory, position->point, *best);
			m_claims.retire(task->instanceId);
			startChainOption(entity, *task, *movementTarget, *best, position->point, *memory, std::nullopt, draws);
			if (chainRefusals.size() > refusals) {
				*task = arrived;
				chainRefusals.resize(refusals);
				m_claims.append(entity, *task);
				m_claims.suspend(entity, *task);
				return Arrival::GoesOn;
			}
			return Arrival::Replaced;
		}
		const bool offered = std::ranges::any_of(chainOffers, [task](const ChainOffer& offer) { return chainMatches(offer, *task); });
		return offered ? Arrival::GoesOn : Arrival::NotNeeded;
	}

	void AIDecisionSystem::startChainOption(
		EntityID						   entity,
		Task&							   task,
		MovementTarget&					   movementTarget,
		const EvaluatedOption&			   selected,
		world::WorldPoint				   position,
		Memory&							   memory,
		const std::optional<SuspendedWork>& handedCargo,
		foundation::Pcg32&				   draws
	) {
		auto*			  actions = world->tryGetSystem<ActionSystem>();
		const ChainOffer& offer = chainOffers[selected.chainOffer];
		if (offer.idleRow == nullptr || !offer.idleRow->about) {
			memory.lastPlaces.stopIdling();
		}
		// A gathering's leg takes on the record of the same goods (same root, item, and destination): the record's cargo is noted
		// as abandoned and what the chain's claims carry of it is netted out below.
		std::optional<SuspendedWork> cargo = handedCargo;
		if (const SuspendedWork* record = !cargo ? adoptedBy(offer, task) : nullptr) {
			cargo = *record;
			task.abandonRecord(offer.goal.item);
		}
		// A need or an order keeps the suspended records, to be added to again after it, and a leg of the load's own trip keeps
		// the rest of the load; any other selection abandons them.
		if (keepsSuspendedWork(offer)) {
			for (SuspendedWork& record : task.load) {
				record.deliveryChosen = false;
			}
		} else {
			abandonLoad(task, loadGoesTo(offer), offer.goal.item);
		}
		// A cut or a pickup carries the handed goods along beside what it takes; a carry-in's plan is the goods themselves. A
		// cut handed nothing keeps the goods it held when offered (offerWork).
		ChainGoal goal = offer.goal;
		if (cargo) {
			goal.cargo = offer.carriesIn ? 0U : cargoOnClaims(cargo->claims, goal.rootGoalId, goal.item);
		} else if (offer.gatheringLeg != GatheringLeg::Cut) {
			goal.cargo = 0;
		}
		const ChainStart start{
			.chain = offer.chain,
			.target = offer.target,
			.source = offer.source,
			.destination = offer.destination,
			.goal = goal,
			.tier = selected.tier,
			.entryKind = offer.kind,
			.work = offer.work,
			.order = offer.order,
			.lowMood = offer.lowMood,
			.row = selected.row,
			.needs = offer.needs,
			.idleRow = offer.idleRow,
			.handed = cargo ? &*cargo : nullptr,
		};
		// Where a thing of his own lies he knows, whether or not he saw it land.
		if (const PlaceKey* lies = offer.kind == ChainEntryKind::Change ? offer.target.thing() : nullptr;
			lies != nullptr && memory.getWorldEntity(*lies) == nullptr && ownerOf(*world, offer.target.uniqueItem) == entity) {
			memory.rememberWorldEntity(
				offer.target.position, offer.target.defNameId, m_registry.getCapabilityMask(offer.target.defNameId), KeptPlaces(*world, entity)
			);
		}
		// Goods left of a pull keep where they came from, unless they go back there, and goods gathered for a minimum that they
		// are for it, unless they go elsewhere. Brought in to a minimum, they are for that one.
		const std::optional<GoodsBound> bound = offer.carriesIn && offer.goal.stocks ? boundForStorage(task, offer.goal.item) : std::nullopt;
		EntityID						pulledFrom = bound.has_value() ? bound->pulledFrom : cargo ? cargo->pulledFrom : kInvalidEntity;
		if (pulledFrom == offer.destination.entity()) {
			pulledFrom = kInvalidEntity;
		}
		const EntityID wereBoundFor = bound.has_value() ? bound->boundFor : cargo ? cargo->boundFor : kInvalidEntity;
		const bool	   isBound = pulledFrom != kInvalidEntity || (offer.carriesIn && offer.goal.refills) ||
							 (wereBoundFor != kInvalidEntity && wereBoundFor == offer.destination.entity());
		const ChainRun run = actions != nullptr ? actions->startChain(entity, start, draws) : ChainRun::Failed;
		// A carry-in chain (a `<work source="carried">` entry's) takes on what its plan names of the goods the task
		// it replaces carried: that much of what that task's clear() noted is abandoned no longer. The chain holds that
		// amount from here on (ChainGoal::carried), so
		// ending undelivered it notes the same amount again (Task::abandonCargo). A cut or a pickup handed cargo nets what
		// its claims carry of it. A leg handed cargo that does not run ends under that cargo's instance, so its end retires the
		// cargo's claims (ActionSystem::endChain files the emptied task, ClaimIndex::append): the goods stay noted as
		// abandoned, so he keeps them, and the next decision's carry-in delivers them.
		if (run == ChainRun::Running && offer.carriesIn) {
			carryAbandonedOn(task, offer.goal.item, offer.goal.quantity);
		} else if (run == ChainRun::Running && cargo) {
			carryAbandonedOn(task);
		}
		// Setting out with, or for, one of the materials a craft may be made of settles it, for whoever decides after him too.
		if (const GoalTask* root = run == ChainRun::Running ? GoalTaskRegistry::Get().getGoal(offer.goal.rootGoalId) : nullptr;
			root != nullptr && root->type == GoalType::Craft && offer.goal.item != 0) {
			settleMaterial(*world, root->destinationEntity, offer.goal.item);
			m_needs.invalidate();
		}
		// Choosing a gathering's carry-in is choosing the delivery, of the whole load: no further leg turns it back.
		if (run == ChainRun::Running && offer.carriesIn && offer.gatheringLeg) {
			task.chooseDelivery();
		}
		if (run == ChainRun::Running && pulledFrom != kInvalidEntity) {
			task.pulledFrom = pulledFrom;
		}
		if (run == ChainRun::Running && isBound) {
			task.boundFor = offer.destination.entity();
		}
		m_claims.suspend(entity, task);
		// Neither a failed start nor one that finished at once leaves a task, and the decision it leaves waits for the
		// interval, so neither repeats every frame.
		if (run != ChainRun::Running) {
			task.decideAtInterval = true;
		}
		if (offer.kind == ChainEntryKind::Order) {
			if (run == ChainRun::Running) {
				world->getComponent<PlayerOrder>(entity)->stage = OrderStage::Running;
			} else {
				dropOrder(entity, run == ChainRun::Failed ? "its chain was refused" : "its chain finished as it started");
			}
		}
		// An episode whose chain runs to its end as it starts (a thought alone) ends there with its relief; one refused is over.
		if (offer.kind == ChainEntryKind::LowMood) {
			if (run == ChainRun::Running) {
				markEpisodeStarted(entity);
			} else {
				endEpisode(entity, run == ChainRun::Failed ? "its chain was refused" : "its chain finished as it started");
			}
		}
		// A refused order or episode is dropped, so a refusal on its target would refuse only the next one there.
		if (run == ChainRun::Failed && (offer.kind == ChainEntryKind::Order || offer.kind == ChainEntryKind::LowMood)) {
			return;
		}
		if (run == ChainRun::Failed) {
			// Refused on its first target for a while, so the next decision takes the next option. Not a route verdict:
			// the failure may be about another step, and the queries read verdicts.
			chainRefusals.push_back({
				.creature = entity,
				.chain = offer.chain.index,
				.goalId = offer.goal.goalId,
				.kind = offer.first.kind(),
				.target = refusalKeyOf(offer.first),
				.until = m_tick + kChainRefusalTicks,
			});
			return;
		}
		if (run == ChainRun::Finished) {
			warnIfFinishedUnmet(entity, offer);
			return;
		}
		task.priority = selected.score;
		task.reason = describeOption(*world, selected);
		const PlaceKey* walkedKey = placeKeyOf(task.chain.stepTarget.identity);
		if (offer.choices.size() > 1 && task.state == TaskState::Moving && walkedKey != nullptr &&
			*walkedKey == offer.choices[0].sourceKey) {
			task.sourceChoices = offer.choices;
		}
		m_claims.append(entity, task);
		if (task.state == TaskState::Moving) {
			requestRoute(entity, task, position, memory, movementTarget, false);
		}
	}

	void AIDecisionSystem::warnIfFinishedUnmet(EntityID entity, const ChainOffer& offer) {
		const auto*			  needs = world->getComponent<NeedsComponent>(entity);
		const CreatureChains* creature = creatureOf(entity);
		if (offer.needs == 0 || needs == nullptr || creature == nullptr) {
			return;
		}
		const WorkPriorities* priorities = prioritiesOf(entity);
		const bool			  unmet = std::ranges::any_of(creature->needChains, [&](const CreatureChains::NeedChain& row) {
			   const uint8_t slot = chainNeedSlots.slotOf(*needs, row.need);
			   return row.chain == offer.chain && slot != kNoNeedSlot && (offer.needs & slotBit(slot)) != 0 &&
					  needs->at(slot).value < rowSeekLevel(priorities, row, needs->at(slot));
		   });
		const std::pair<std::string_view, uint32_t> key{creature->name, offer.chain.index};
		if (!unmet || std::ranges::find(warnedFinishedUnmet, key) != warnedFinishedUnmet.end()) {
			return;
		}
		warnedFinishedUnmet.push_back(key);
		// An authoring error: nothing in the chain meets the need, so it is chosen and finished at every interval.
		LOG_WARNING(
			Engine, "[AI] %.*s: chain %s finished as it started with the need it serves still unmet", static_cast<int>(creature->name.size()),
			creature->name.data(), library->chains[offer.chain.index].id.c_str()
		);
	}

	bool AIDecisionSystem::moveChainTarget(EntityID entity, Task& task, std::uint8_t index) {
		auto*		actions = world->tryGetSystem<ActionSystem>();
		const auto* memory = world->getComponent<Memory>(entity);
		if (actions == nullptr || memory == nullptr) {
			return false;
		}
		const SourceChoice& choice = task.sourceChoices[index];
		// Another stand at the one site he delivers to: his claims are on the site, not on where he stands.
		if (task.chain.stepTarget.kind() == ChainTarget::Kind::Entity) {
			task.chain.stepTarget.position = choice.target;
			task.chain.stepTarget.goal = choice.goal;
			task.targetPosition = choice.goal;
			return true;
		}
		ChainTarget			target;
		target.identity =
			choice.storageId != 0
				? TargetIdentity{StorageContainerKey{.place = choice.sourceKey, .container = static_cast<EntityID>(choice.storageId)}}
				: TargetIdentity{choice.sourceKey};
		target.position = choice.target;
		target.goal = choice.goal;
		target.item = choice.itemDefNameId;
		target.uniqueItem = choice.uniqueItem;
		if (const KnownWorldEntity* known = target.thing() != nullptr ? memory->getWorldEntity(*target.thing()) : nullptr) {
			target.defNameId = known->defNameId;
			if (target.item == 0) {
				target.item = m_registry.harvestYieldId(known->defNameId);
			}
		}
		const bool byId = choice.uniqueItem != kInvalidEntity;
		target.claimKind = choice.itemDefNameId != 0 && !byId ? assets::ClaimKind::SourceQuantity : assets::ClaimKind::Use;
		target.claimTarget = byId						  ? ClaimTarget::entity(choice.uniqueItem)
							 : target.thing() != nullptr ? ClaimTarget::worldKey(choice.sourceKey)
														  : ClaimTarget::entity(choice.storageId);
		target.claimQuantity = choice.quantity;
		// A meal is sized to the needs at this moment, as each decision sizes the walked one (resizeMeal): the round's
		// quantities are as of the decision that asked it.
		const auto* needs = world->getComponent<NeedsComponent>(entity);
		if (needs != nullptr && task.chain.needs != 0 && !byId && walksToMeal(task)) {
			const uint32_t meal = mealUnits(m_registry, target.item, mealShortfallOf(*needs, task.chain.frames[0].chain));
			target.claimQuantity = choice.itemDefNameId != 0 ? std::min(meal, choice.left) : meal;
		}
		if (!actions->moveGoTarget(entity, target)) {
			return false;
		}
		task.targetPosition = choice.goal;
		task.obstructedTarget = choice.goal != choice.target ? std::optional<world::WorldPoint>(choice.target) : std::nullopt;
		return true;
	}

	float AIDecisionSystem::mealShortfallOf(const NeedsComponent& needs, assets::EntryHandle<assets::ChainEntry> chain) const {
		const std::optional<assets::StepFill> fill = assets::mealFill(*library, chain);
		return fill ? mealShortfall(needs, chainNeedSlots.slotOf(needs, fill->need), fill->upTo) : 0.0F;
	}

	bool AIDecisionSystem::walksToMeal(const Task& task) const {
		if (library == nullptr || !task.chain.active()) {
			return false;
		}
		const ChainFrame&					  frame = task.chain.frame();
		const std::vector<assets::ChainStep>& steps = library->chains[frame.chain.index].steps;
		if (frame.step + 1U >= steps.size() || !std::holds_alternative<assets::GoStep>(steps[frame.step].step)) {
			return false;
		}
		const auto* acting = std::get_if<assets::DoStep>(&steps[frame.step + 1U].step);
		return acting != nullptr && !acting->on && acting->amount == assets::StepAmount::Meal;
	}

	void AIDecisionSystem::resizeMeal(EntityID entity, Task& task, const ChainOffer& offer) {
		ChainTarget& walked = task.chain.stepTarget;
		if (!offer.meal || !sameChainTarget(offer.first, walked) || offer.first.claimQuantity == walked.claimQuantity) {
			return;
		}
		walked.claimQuantity = offer.first.claimQuantity;
		for (Claim& claim : task.claims) {
			if (claim.kind() == ClaimKind::SourceQuantity) {
				claim.setQuantity(walked.claimQuantity);
			}
		}
		m_claims.append(entity, task);
	}

} // namespace ecs
