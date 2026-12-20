#include "MarkRegistry.h"

namespace ecs {

	namespace {

		[[nodiscard]] GoalStatus statusOf(MarkWait wait) {
			switch (wait) {
				case MarkWait::None:
				case MarkWait::Unreachable:
					return GoalStatus::Available;
				case MarkWait::NeedsTool:
				case MarkWait::NotRipe:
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
		}
		return "ready";
	}

	const Mark&
	MarkRegistry::mark(assets::EntryHandle<assets::MarkEntry> kind, uint32_t defNameId, world::WorldPoint position, double now) {
		const PlaceKey target = placeKey(position, defNameId);
		if (const auto found = marks.find(target); found != marks.end()) {
			if (found->second.kind == kind) {
				return found->second;
			}
			erase(found, true);
		}
		GoalTask goal;
		goal.type = GoalType::Marked;
		goal.owner = GoalOwner::MarkRegistry;
		goal.destinationPosition = position;
		goal.destinationDefNameId = defNameId;
		goal.marked = MarkedThing{.key = target, .kind = kind};
		const uint64_t goalId = GoalTaskRegistry::Get().createGoal(std::move(goal));
		++changes;
		++byDefinition[defNameId];
		drawChanges.push_back({.position = position, .defNameId = defNameId, .kind = kind});
		return marks[target] =
				   Mark{.target = target, .position = position, .defNameId = defNameId, .kind = kind, .placedAt = now, .goalId = goalId};
	}

	void MarkRegistry::erase(std::map<PlaceKey, Mark>::iterator found, bool withGoal) {
		if (withGoal) {
			GoalTaskRegistry::Get().removeGoal(found->second.goalId);
		}
		if (const auto count = byDefinition.find(found->second.defNameId); count != byDefinition.end() && --count->second == 0) {
			byDefinition.erase(count);
		}
		drawChanges.push_back({.position = found->second.position, .defNameId = found->second.defNameId, .kind = {}});
		marks.erase(found);
		++changes;
	}

	bool MarkRegistry::unmark(const PlaceKey& target) {
		const auto found = marks.find(target);
		if (found == marks.end()) {
			return false;
		}
		erase(found, true);
		return true;
	}

	const Mark* MarkRegistry::find(const PlaceKey& target) const {
		const auto found = marks.find(target);
		return found != marks.end() ? &found->second : nullptr;
	}

	void MarkRegistry::setWait(const PlaceKey& target, MarkWait wait) {
		const auto found = marks.find(target);
		if (found == marks.end()) {
			return;
		}
		found->second.waitRead = true;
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
	}

	void MarkRegistry::forget(const PlaceKey& target) {
		if (const auto found = marks.find(target); found != marks.end()) {
			erase(found, false);
		}
	}

} // namespace ecs
