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
		unmark(target);
		GoalTask goal;
		goal.type = GoalType::Marked;
		goal.owner = GoalOwner::MarkRegistry;
		goal.destinationPosition = position;
		goal.destinationDefNameId = defNameId;
		goal.marked = MarkedThing{.key = target, .kind = kind};
		const uint64_t goalId = GoalTaskRegistry::Get().createGoal(std::move(goal));
		++changes;
		return marks[target] =
				   Mark{.target = target, .position = position, .defNameId = defNameId, .kind = kind, .placedAt = now, .goalId = goalId};
	}

	bool MarkRegistry::unmark(const PlaceKey& target) {
		const auto found = marks.find(target);
		if (found == marks.end()) {
			return false;
		}
		GoalTaskRegistry::Get().removeGoal(found->second.goalId);
		marks.erase(found);
		++changes;
		return true;
	}

	const Mark* MarkRegistry::find(const PlaceKey& target) const {
		const auto found = marks.find(target);
		return found != marks.end() ? &found->second : nullptr;
	}

	void MarkRegistry::setWait(const PlaceKey& target, MarkWait wait) {
		const auto found = marks.find(target);
		if (found == marks.end() || found->second.wait == wait) {
			return;
		}
		found->second.wait = wait;
		GoalTaskRegistry::Get().updateGoal(found->second.goalId, [wait](GoalTask& goal) { goal.status = statusOf(wait); });
	}

	void MarkRegistry::clear() {
		for (const auto& [target, mark] : marks) {
			GoalTaskRegistry::Get().removeGoal(mark.goalId);
		}
		if (!marks.empty()) {
			++changes;
		}
		marks.clear();
	}

	void MarkRegistry::forget(const PlaceKey& target) {
		if (marks.erase(target) > 0) {
			++changes;
		}
	}

} // namespace ecs
