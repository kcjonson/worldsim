#pragma once

// A colonist's mood episodes: the one he is in, and what his episodes have made of him with the roll's clock. The
// decision is their only writer, but for the chain runner marking an episode's chain finished, what it took, and its
// bursts as they begin and land.
// See /docs/design/game-systems/colonists/mood.md (The episode cycle, Affinity) and
// /docs/technical/queries-and-chains.md (Low-mood behaviors).

#include "ChainProgress.h"

#include <assets/Entries.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace ecs {

	/// A colonist an episode in bursts gave its thought to (or walked to), how many of its bursts, and the latest one's run.
	struct BurstReceiver {
		EntityID colonist = kInvalidEntity;
		uint32_t heard = 0;
		uint32_t lastRun = 0;
	};

	/// The episode a colonist is in, held from the roll's pick until it ends: offered on the low_mood rung at each of his
	/// decisions meanwhile, as an order is (PlayerOrder). It ends when its chain does, finished or taken over by a
	/// critical need, at the first of its own `<ends>`, or when it has not started within the tuning's time, and is never
	/// resumed.
	struct LowMoodEpisode {
		assets::EntryHandle<assets::BehaviorEntry> behavior;
		/// What its `<target>` drew, which its toast and relief name; none for a behavior without one.
		ChainTarget target;
		/// The target's name as its label reads it, read at the pick so it holds whatever becomes of the target, and read
		/// again when a burst's walk is drawn to another creature; kept by the decision. None for a behavior without a target.
		const std::string* targetName = nullptr;
		/// When the roll picked it, and when its act began (the first action its chain starts outside a `have`'s fetch,
		/// which the chain runner stamps), on TimeSystem::simulationSeconds. Its `<ends>` rows count from the act, so a
		/// walk to its target uses none of them, and its act must begin within the tuning's start limit of the pick.
		double				  pickedAt = 0.0;
		std::optional<double> actStartedAt;
		/// The game hours its behavior rests him for once it ends, taken at the pick, so an episode a library swap cuts
		/// still rests him though its behavior is no longer the library's.
		float cooldownHours = 0.0F;
		/// Its chain sets down what it takes (a `<drop>`, in it or a chain it runs): the goods it holds are the episode's
		/// to set down, not his to eat or use, and they go down where he stands if it ends first.
		bool setsDownTaken = false;
		/// When its `<ends when>` rows were last asked, which they are at most once a game minute.
		double endsAskedAt = -std::numeric_limits<double>::infinity();
		/// His task has run its chain; from then on the episode is held only while his task still runs it.
		bool started = false;
		/// Its chain ran to its last step: the episode gives its relief as it ends.
		bool chainFinished = false;
		/// What its chain's last take lifted and no `<drop>` has set down since, which the chain runner keeps: an episode
		/// that ends before a drop its chain names leaves it where he stands.
		uint32_t takenItem = 0;
		uint32_t takenQuantity = 0;
		/// He has eaten some of what its chain took: those who wanted it are told who did, relief or not.
		bool ateTaken = false;
		/// The colonists its chain's claims bumped off its target on their way to it for a need: who wanted what he took.
		std::vector<EntityID> wantedBy;
		/// Its behavior's `<bursts>` count, taken at the pick; 0 for a behavior not in bursts. Its chain is one burst, which
		/// the chain runner runs again while fewer than this many have landed.
		uint32_t bursts = 0;
		/// The bursts that landed: runs that gave a thought to another, its target or at least one witness, each once.
		uint32_t landed = 0;
		/// Each colonist a burst's thought was given to, with how many he received.
		std::vector<BurstReceiver> receivers;
		/// The run under way, counted from 0, and whether it has started an action (the burst has begun) and landed.
		uint32_t run = 0;
		bool	 runActed = false;
		bool	 runLanded = false;
		/// When the latest burst began, its run's first action, on TimeSystem::simulationSeconds; none before the first.
		std::optional<double> burstBeganAt;
		/// Each colonist a landed burst's walk went to, with how many; and the one the latest went to.
		std::vector<BurstReceiver> visited;
		EntityID				   latestVisited = kInvalidEntity;
		/// The colonists he gave up on since the latest burst landed, one he walked after without closing on; and, apart, one
		/// he reached with nobody there to see the spell begin, forgotten when he has waited for someone to see him.
		std::vector<EntityID> gaveUpOn;
		std::vector<EntityID> unseenBy;
		/// Until when, on TimeSystem::simulationSeconds, he stands where he is after the picks of one update found nobody to
		/// see a spell begin; 0 when he is not waiting.
		double unseenWaitUntil = 0.0;
		/// When the walk to a burst's colonist was last looked at, and how far off that colonist was then.
		double walkCheckedAt = 0.0;
		float  walkCheckMeters = 0.0F;

		/// The landed bursts whose walk went to `colonist`.
		[[nodiscard]] uint32_t visitsTo(EntityID colonist) const {
			for (const BurstReceiver& visit : visited) {
				if (visit.colonist == colonist) {
					return visit.heard;
				}
			}
			return 0;
		}

		/// The run under way landed after a walk to `colonist`: one more visit, and the colonists given up on are cleared.
		void visit(EntityID colonist) {
			latestVisited = colonist;
			gaveUpOn.clear();
			unseenBy.clear();
			for (BurstReceiver& earlier : visited) {
				if (earlier.colonist == colonist) {
					++earlier.heard;
					earlier.lastRun = run;
					return;
				}
			}
			visited.push_back({.colonist = colonist, .heard = 1, .lastRun = run});
		}

		[[nodiscard]] bool gaveUpOnColonist(EntityID colonist) const {
			return std::ranges::find(gaveUpOn, colonist) != gaveUpOn.end() || std::ranges::find(unseenBy, colonist) != unseenBy.end();
		}

		/// The bursts `colonist` has received.
		[[nodiscard]] uint32_t heardBy(EntityID colonist) const {
			const BurstReceiver* receiver = receiverOf(colonist);
			return receiver != nullptr ? receiver->heard : 0;
		}

		/// `colonist` has received the run under way.
		[[nodiscard]] bool heardThisRun(EntityID colonist) const {
			const BurstReceiver* receiver = receiverOf(colonist);
			return receiver != nullptr && receiver->lastRun == run;
		}

		/// `colonist` received the run under way: one more burst, once a run.
		void hear(EntityID colonist) {
			for (BurstReceiver& receiver : receivers) {
				if (receiver.colonist == colonist) {
					if (receiver.lastRun != run) {
						++receiver.heard;
						receiver.lastRun = run;
					}
					return;
				}
			}
			receivers.push_back({.colonist = colonist, .heard = 1, .lastRun = run});
		}

	  private:
		[[nodiscard]] const BurstReceiver* receiverOf(EntityID colonist) const {
			for (const BurstReceiver& receiver : receivers) {
				if (receiver.colonist == colonist) {
					return &receiver;
				}
			}
			return nullptr;
		}
	};

	/// The units of `defNameId` he holds that `episode` took to set down: the episode's, not his to eat or use. None when
	/// he is in no episode or its chain sets down nothing.
	[[nodiscard]] inline uint32_t setAsideUnits(const LowMoodEpisode* episode, uint32_t defNameId) {
		return episode != nullptr && episode->setsDownTaken && episode->takenItem == defNameId ? episode->takenQuantity : 0U;
	}

	/// What one colonist's episodes have taught him of one low-mood behavior: the part of his affinity for it above his
	/// baseline, 0 or more. The baseline is worked out from his attributes and traits whenever the affinity is read
	/// (affinityOf), never kept, so a change to them moves it at the next look with nothing to update here.
	struct BehaviorAffinity {
		assets::EntryHandle<assets::BehaviorEntry> behavior;
		float									   learned = 0.0F;
		/// When he picked it within the last kTendencyCountDays, in simulation seconds, oldest first: what his Bio counts.
		std::vector<double> recentPicks;

		/// His picks of it after `since`.
		[[nodiscard]] uint32_t picksSince(double since) const {
			return static_cast<uint32_t>(std::ranges::count_if(recentPicks, [since](double pick) { return pick > since; }));
		}
	};

	/// The days back his Bio counts his picks of a low-mood behavior over ("4 times in the last 15 days"), in 24-hour
	/// duration days.
	inline constexpr double kTendencyCountDays = 15.0;

	/// One behavior's weight in a colonist's roll.
	struct BehaviorWeight {
		assets::EntryHandle<assets::BehaviorEntry> behavior;
		double									   weight = 0.0;
	};

	/// The whole values mood is recorded at, 0 to 100 (time_below).
	inline constexpr std::size_t kMoodLevels = 101;

	/// What a colonist's episodes have made of him, and the roll's clock: added the first time the roll sees him.
	struct MoodTendencies {
		/// One per low-mood behavior he has picked, in the order of their first picks; a behavior with none has learned
		/// nothing.
		std::vector<BehaviorAffinity> affinities;
		/// The behavior the last episode picked, and how many episodes in a row picked it.
		assets::EntryHandle<assets::BehaviorEntry> lastPicked;
		uint32_t								   inARow = 0;
		/// When the roll last looked at him (it looks once a game hour on his own clock), and when his cooldown ends; both
		/// on TimeSystem::simulationSeconds.
		double lookedAt = 0.0;
		double cooldownEndsAt = 0.0;
		/// When mood was last at or above each whole value, as of the roll's last look at him.
		std::array<double, kMoodLevels> lastAtOrAbove{};
		/// What his last roll that reached the pick weighed each behavior taking part, for the dev view.
		std::vector<BehaviorWeight> lastRoll;

		/// What he has learned of `behavior`; none for a behavior he has not picked.
		[[nodiscard]] const BehaviorAffinity* affinityFor(assets::EntryHandle<assets::BehaviorEntry> behavior) const {
			for (const BehaviorAffinity& held : affinities) {
				if (held.behavior == behavior) {
					return &held;
				}
			}
			return nullptr;
		}
	};

} // namespace ecs
