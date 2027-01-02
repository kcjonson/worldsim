#include "MarkRegistry.h"

#include <algorithm>
#include <iterator>
#include <ranges>
#include <utility>
#include <variant>

namespace ecs {

	namespace {

		[[nodiscard]] GoalStatus statusOf(MarkWait wait) {
			switch (wait) {
				case MarkWait::None:
				case MarkWait::Unreachable:
					return GoalStatus::Available;
				case MarkWait::NeedsTool:
				case MarkWait::NotRipe:
				case MarkWait::NoSpot:
					return GoalStatus::Blocked;
				case MarkWait::Unseen:
					return GoalStatus::NoSource;
			}
			return GoalStatus::Available;
		}

	} // namespace

	const char* markWaitName(MarkWait wait) {
		switch (wait) {
			case MarkWait::None:
				return "ready";
			case MarkWait::Unseen:
				return "unseen";
			case MarkWait::NeedsTool:
				return "needs_tool";
			case MarkWait::NotRipe:
				return "not_ripe";
			case MarkWait::Unreachable:
				return "unreachable";
			case MarkWait::NoSpot:
				return "no_spot";
		}
		return "ready";
	}

	void MarkRegistry::placeGoal(Mark& mark) {
		GoalTaskRegistry& goals = GoalTaskRegistry::Get();
		const MarkRegion* region = nullptr;
		if (!mark.regions.empty()) {
			region = &regions.at(mark.regions.front()).region;
		}
		const std::optional<uint64_t> parent = region != nullptr ? region->rootGoalId : std::nullopt;
		const std::optional<EntityID> owner = region != nullptr ? std::optional(region->owner) : std::nullopt;
		// A field is wide: ranked by the trip on to its middle, a tree there would go before the one beside him.
		const GoalTask*				  root = parent.has_value() ? goals.getGoal(*parent) : nullptr;
		const bool					  isOnField = root != nullptr && root->type == GoalType::Field;
		const world::WorldPoint		  destination = mark.setDownAt.has_value()		 ? *mark.setDownAt
													: region != nullptr && !isOnField ? region->footprint.interiorPoint()
																					 : mark.position;
		// The goal keeps its id across a change of owner, so work under way on it carries on.
		if (const GoalTask* goal = goals.getGoal(mark.goalId); goal != nullptr && goal->marked.has_value() && goal->marked->kind == mark.kind) {
			if (goal->parentGoalId != parent || goal->marked->region != owner) {
				goals.reparentGoal(mark.goalId, parent, owner);
			}
			if (goal->destinationPosition != destination) {
				goals.updateGoal(mark.goalId, [&](GoalTask& kept) { kept.destinationPosition = destination; });
			}
			return;
		}
		goals.removeMarkGoal(mark.goalId);
		GoalTask goal;
		goal.type = GoalType::Marked;
		goal.owner = GoalOwner::MarkRegistry;
		goal.parentGoalId = parent;
		goal.status = statusOf(mark.wait);
		goal.destinationEntity = mark.crate;
		goal.destinationPosition = destination;
		goal.destinationDefNameId = mark.defNameId;
		goal.marked = MarkedThing{.key = mark.target, .kind = mark.kind, .region = owner};
		mark.goalId = goals.createGoal(std::move(goal));
		++changes;
	}

	const Mark&
	MarkRegistry::mark(assets::EntryHandle<assets::MarkEntry> kind, uint32_t defNameId, world::WorldPoint position, double now) {
		return place(kind, placeKey(position, defNameId), defNameId, position, now);
	}

	const Mark& MarkRegistry::markCreature(
		assets::EntryHandle<assets::MarkEntry> kind,
		const AnimalKey&					   creature,
		uint32_t							   defNameId,
		world::WorldPoint					   position,
		double								   now
	) {
		return place(kind, creature, defNameId, position, now);
	}

	const Mark& MarkRegistry::place(
		assets::EntryHandle<assets::MarkEntry> kind,
		const MarkTarget&					   target,
		uint32_t							   defNameId,
		world::WorldPoint					   position,
		double								   now
	) {
		if (const auto found = marks.find(target); found != marks.end()) {
			Mark& existing = found->second;
			// A region's mark keeps the kind it was placed with; the player's joins it.
			if (existing.kind == kind || !existing.regions.empty()) {
				existing.byPlayer = true;
				return existing;
			}
			erase(found, true);
		}
		++byDefinition[defNameId];
		// Only a placed thing draws its mark; a creature's is not drawn on it.
		if (const auto* thing = std::get_if<PlaceKey>(&target)) {
			drawChanges.push_back({.position = position, .defNameId = defNameId, .kind = kind});
			byChunk[position.chunk()].insert(*thing);
		}
		touch(target);
		Mark& placed = marks[target] =
			Mark{.target = target, .position = position, .defNameId = defNameId, .kind = kind, .placedAt = now, .byPlayer = true};
		placeGoal(placed);
		return placed;
	}

	void MarkRegistry::erase(std::map<MarkTarget, Mark>::iterator found, bool withGoal) {
		if (withGoal) {
			GoalTaskRegistry::Get().removeMarkGoal(found->second.goalId);
		}
		if (const auto* thing = std::get_if<PlaceKey>(&found->first)) {
			for (const EntityID owner : found->second.regions) {
				if (const auto region = regions.find(owner); region != regions.end()) {
					for (auto& [part, things] : region->second.thingsByPart) {
						things.erase(*thing);
					}
				}
			}
		}
		if (const auto count = byDefinition.find(found->second.defNameId); count != byDefinition.end() && --count->second == 0) {
			byDefinition.erase(count);
		}
		if (const auto* thing = std::get_if<PlaceKey>(&found->first)) {
			drawChanges.push_back({.position = found->second.position, .defNameId = found->second.defNameId, .kind = {}});
			if (const auto chunk = byChunk.find(found->second.position.chunk()); chunk != byChunk.end()) {
				chunk->second.erase(*thing);
				if (chunk->second.empty()) {
					byChunk.erase(chunk);
				}
			}
		}
		marks.erase(found);
		++changes;
	}

	bool MarkRegistry::unmark(const MarkTarget& target) {
		const auto found = marks.find(target);
		if (found == marks.end() || !found->second.byPlayer) {
			return false;
		}
		const Mark taken = found->second;
		if (found->second.regions.empty()) {
			erase(found, true);
		} else {
			found->second.byPlayer = false;
		}
		if (onUnmarked) {
			onUnmarked(taken);
		}
		return true;
	}

	std::size_t MarkRegistry::unmarkAll() {
		std::vector<MarkTarget> players;
		for (const auto& [target, mark] : marks) {
			if (mark.byPlayer) {
				players.push_back(target);
			}
		}
		for (const MarkTarget& target : players) {
			unmark(target);
		}
		return players.size();
	}

	bool MarkRegistry::settle(const MarkTarget& target) {
		const auto found = marks.find(target);
		if (found == marks.end()) {
			return false;
		}
		erase(found, true);
		return true;
	}

	void MarkRegistry::releaseRegion(EntityID owner, const PlaceKey& target) {
		const auto found = marks.find(target);
		if (found == marks.end()) {
			return;
		}
		Mark& mark = found->second;
		std::erase(mark.regions, owner);
		if (mark.regions.empty() && !mark.byPlayer) {
			erase(found, true);
			return;
		}
		// Its wait is read again for the owners it has left.
		touch(target);
		++changes;
		placeGoal(mark);
	}

	void MarkRegistry::keepRegion(const MarkRegion& region, std::span<const RegionThing> things, double now, std::size_t part) {
		auto [entry, added] = regions.try_emplace(region.owner, RegionMarks{.region = region, .thingsByPart = {}});
		// Only a moved root or a reshaped footprint sends every mark's goal after it; otherwise only the marks it joins.
		const bool moved =
			added || entry->second.region.rootGoalId != region.rootGoalId || !entry->second.region.footprint.sameOutline(region.footprint);
		if (!added) {
			entry->second.region = region;
		}
		std::vector<PlaceKey>		 joined;
		std::map<PlaceKey, EntityID> standing;
		const auto&					 parts = entry->second.thingsByPart;
		const auto					 isOnAnotherPart = [&parts, part](const PlaceKey& target, std::optional<EntityID> crate) {
			return std::ranges::any_of(parts, [&](const auto& each) {
				const auto there = each.second.find(target);
				return each.first != part && there != each.second.end() && (!crate.has_value() || there->second == *crate);
			});
		};
		for (const RegionThing& thing : things) {
			if (!thing.kind.valid()) {
				continue;
			}
			const PlaceKey target = placeKey(thing.position, thing.defNameId);
			standing[target] = thing.crate;
			auto found = marks.find(target);
			if (found != marks.end() && found->second.crate != thing.crate) {
				const EntityID crate = found->second.crate;
				if (std::ranges::any_of(things, [&](const RegionThing& each) {
						return each.crate == crate && placeKey(each.position, each.defNameId) == target;
					})) {
					standing[target] = crate;
					continue;
				}
				const auto isAnotherRegions = [&](EntityID owner) {
					return owner != region.owner && std::ranges::any_of(regions.at(owner).thingsByPart, [&](const auto& each) {
						const auto there = each.second.find(target);
						return there != each.second.end() && there->second == crate;
					});
				};
				if (isOnAnotherPart(target, crate) || std::ranges::any_of(found->second.regions, isAnotherRegions)) {
					continue;
				}
				erase(found, true);
				found = marks.end();
			}
			if (found == marks.end()) {
				++byDefinition[thing.defNameId];
				drawChanges.push_back({.position = thing.position, .defNameId = thing.defNameId, .kind = thing.kind});
				byChunk[thing.position.chunk()].insert(target);
				found = marks
							.emplace(
								target,
								Mark{
									.target = target,
									.position = thing.position,
									.defNameId = thing.defNameId,
									.kind = thing.kind,
									.placedAt = now,
									.crate = thing.crate
								}
							)
							.first;
			}
			Mark& mark = found->second;
			if (std::ranges::find(mark.regions, region.owner) == mark.regions.end()) {
				// A thing the player marked keeps his kind: the region's cut clears it all the same.
				mark.regions.insert(std::ranges::upper_bound(mark.regions, region.owner), region.owner);
				// Its wait is read again for its new owners (a player's NotRipe does not hold a region's).
				touch(target);
				++changes;
				joined.push_back(target);
			}
			// Two regions over one thing both name ground off every site, so the first one's stands.
			if (mark.regions.front() == region.owner && mark.setDownAt != thing.setDownAt) {
				mark.setDownAt = thing.setDownAt;
				touch(target);
				joined.push_back(target);
			}
		}
		const auto held = std::exchange(entry->second.thingsByPart[part], standing);
		for (const PlaceKey& target : held | std::views::keys) {
			if (!standing.contains(target) && !isOnAnotherPart(target, std::nullopt)) {
				releaseRegion(region.owner, target);
			}
		}
		// The marks it holds follow its root and footprint; a new one takes its goal here.
		if (moved) {
			joined.clear();
			for (const auto& [each, kept] : entry->second.thingsByPart) {
				std::ranges::copy(kept | std::views::keys, std::back_inserter(joined));
			}
		}
		for (const PlaceKey& target : joined) {
			if (const auto found = marks.find(target); found != marks.end()) {
				placeGoal(found->second);
			}
		}
	}

	void MarkRegistry::dropRegion(EntityID owner) {
		const auto found = regions.find(owner);
		if (found == regions.end()) {
			return;
		}
		const auto held = std::move(found->second.thingsByPart);
		regions.erase(found);
		for (const PlaceKey& target : held | std::views::values | std::views::join | std::views::keys) {
			if (const auto mark = marks.find(target); mark != marks.end()) {
				const bool led = !mark->second.regions.empty() && mark->second.regions.front() == owner;
				std::erase(mark->second.regions, owner);
				if (mark->second.regions.empty() && !mark->second.byPlayer) {
					erase(mark, true);
					continue;
				}
				touch(target);
				++changes;
				if (led) {
					placeGoal(mark->second);
				}
			}
		}
	}

	std::size_t MarkRegistry::regionMarkCount(EntityID owner) const {
		const auto		   found = regions.find(owner);
		std::set<PlaceKey> marked;
		if (found != regions.end()) {
			for (const auto& [part, things] : found->second.thingsByPart) {
				std::ranges::copy(things | std::views::keys, std::inserter(marked, marked.end()));
			}
		}
		return marked.size();
	}

	const Mark* MarkRegistry::find(const MarkTarget& target) const {
		const auto found = marks.find(target);
		return found != marks.end() ? &found->second : nullptr;
	}

	void MarkRegistry::setWait(const MarkTarget& target, MarkWait wait) {
		const auto found = marks.find(target);
		if (found == marks.end()) {
			return;
		}
		if (found->second.wait == wait) {
			return;
		}
		found->second.wait = wait;
		GoalTaskRegistry::Get().updateGoal(found->second.goalId, [wait](GoalTask& goal) { goal.status = statusOf(wait); });
	}

	void MarkRegistry::clear() {
		while (!marks.empty()) {
			erase(marks.begin(), true);
		}
		regions.clear();
		unread.clear();
	}

	void MarkRegistry::forgetOrphans() {
		const GoalTaskRegistry& goals = GoalTaskRegistry::Get();
		if (goals.removals() == goalRemovalsSeen) {
			return;
		}
		goalRemovalsSeen = goals.removals();
		const bool cleared = goals.clears() != goalClearsSeen;
		goalClearsSeen = goals.clears();
		const auto orphaned = [&](const MarkTarget& target, const Mark& mark) {
			const GoalTask* goal = goals.getGoal(mark.goalId);
			return goal == nullptr || !goal->marked.has_value() || goal->marked->key != target;
		};
		std::vector<MarkTarget> orphans;
		if (cleared) {
			for (const auto& [target, mark] : marks) {
				if (orphaned(target, mark)) {
					orphans.push_back(target);
				}
			}
		} else {
			for (const auto& [owner, region] : regions) {
				// With no root, its marks' goals are this registry's alone to remove, as the player's are.
				if (!region.region.rootGoalId.has_value() || goals.getGoal(*region.region.rootGoalId) != nullptr) {
					continue;
				}
				for (const PlaceKey& thing : region.thingsByPart | std::views::values | std::views::join | std::views::keys) {
					if (const auto found = marks.find(thing); found != marks.end() && orphaned(found->first, found->second)) {
						orphans.push_back(thing);
					}
				}
			}
		}
		for (const MarkTarget& target : orphans) {
			forget(target);
		}
	}

	void MarkRegistry::forget(const MarkTarget& target) {
		if (const auto found = marks.find(target); found != marks.end()) {
			erase(found, false);
		}
	}

} // namespace ecs
