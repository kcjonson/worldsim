// The decision's mood episodes: the roll once a game hour, the pick among the low-mood behaviors, the episode offered on
// the low_mood rung, and its end with relief and the cooldown. See /docs/design/game-systems/colonists/mood.md (The
// episode cycle) and /docs/technical/queries-and-chains.md (Low-mood behaviors).

#include "AIDecisionSystem.h"

#include "../ColonyMembership.h"
#include "../ThoughtTypes.h"
#include "../World.h"
#include "../components/Action.h"
#include "../components/AgentRadius.h"
#include "../components/Attributes.h"
#include "../components/Inventory.h"
#include "../components/Needs.h"
#include "../components/LowMood.h"
#include "../components/Mood.h"
#include "../components/PlayerControlled.h"
#include "../components/PlayerOrder.h"
#include "../components/SourceReachMemo.h"
#include "../components/Thoughts.h"
#include "../components/Traits.h"
#include "../components/Location.h"
#include "ActionSystem.h"
#include "PlacedItemSystem.h"
#include "ThoughtSystem.h"
#include "TimeSystem.h"

#include <conditions/QueryAccess.h>

#include <assets/MemoryConfig.h>
#include <assets/MoodConfig.h>
#include <assets/PriorityConfig.h>

#include <cedar/utils/Log.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>

namespace ecs {

	float episodeShift(const World& world, EntityID entity, const assets::EpisodeShift& shift) {
		float		points = 0.0F;
		const auto* attributes = world.getComponent<Attributes>(entity);
		for (const assets::EpisodeShiftAttribute& row : shift.attributes) {
			const auto field = std::ranges::find(kAttributeFields, std::string_view(row.attribute), &AttributeField::id);
			if (attributes != nullptr && field != kAttributeFields.end()) {
				points += ((*attributes).*(field->value) - row.at) * row.pointsPerLevel;
			}
		}
		const auto* traits = world.getComponent<Traits>(entity);
		for (const assets::EpisodeShiftTrait& row : shift.traits) {
			if (traits != nullptr && std::ranges::find(traits->ids, row.trait) != traits->ids.end()) {
				points += row.points;
			}
		}
		return std::clamp(points, -shift.most, shift.most);
	}

	float affinityBaseline(const World& world, EntityID entity, std::span<const assets::AffinityShift> shifts, const assets::EpisodeAffinity& tuning) {
		float		baseline = tuning.start;
		const auto* attributes = world.getComponent<Attributes>(entity);
		const auto* traits = world.getComponent<Traits>(entity);
		for (const assets::AffinityShift& shift : shifts) {
			if (!shift.trait.empty()) {
				if (traits != nullptr && std::ranges::find(traits->ids, shift.trait) != traits->ids.end()) {
					baseline += tuning.traitShift;
				}
				continue;
			}
			const auto field = std::ranges::find(kAttributeFields, std::string_view(shift.attribute), &AttributeField::id);
			if (attributes != nullptr && field != kAttributeFields.end()) {
				// None at `from` and on its far side, all of `add` at `to` and beyond.
				const float along = ((*attributes).*(field->value) - shift.from) / (shift.to - shift.from);
				baseline += shift.add * std::clamp(along, 0.0F, 1.0F);
			}
		}
		// The shifts add, and together lift a baseline no higher than the tuning holds it.
		return std::min(baseline, tuning.baselineMost);
	}

	float affinityOf(const World& world, EntityID entity, std::span<const assets::AffinityShift> shifts, float learned, const assets::EpisodeAffinity& tuning) {
		return std::clamp(affinityBaseline(world, entity, shifts, tuning) + learned, 0.0F, tuning.most);
	}

	double episodeChance(const assets::EpisodeRoll& roll, float mood, float shift) {
		const double under = (static_cast<double>(roll.below) - mood + shift) / roll.span;
		if (under <= 0.0) {
			return 0.0;
		}
		return std::min(std::pow(under, static_cast<double>(roll.exponent)) * roll.maxChance, static_cast<double>(roll.maxChance));
	}

	namespace {

		/// The most weight one behavior takes part in a roll with, so the weights' sum stays finite.
		constexpr double kMostEpisodeWeight = 1.0e12;

		/// The most candidates of a target query the dev verb `episode` looks through for the target it is given.
		constexpr std::size_t kMostNamedTargetCandidates = 64;

		/// Where the tendency count's window ending at `now` starts: a pick counts after it.
		[[nodiscard]] double tendencyCountStart(double now) { return now - (kTendencyCountDays * kSimulationSecondsPerGameDay); }

		/// A behavior's ramp at `mood`: 0 above its start, 1 at or below its full, linear between; 1 at every mood with no
		/// ramp.
		[[nodiscard]] double rampAt(const assets::LowMoodEntry& entry, float mood) {
			if (!entry.ramp.has_value() || mood <= entry.ramp->full) {
				return 1.0;
			}
			if (mood >= entry.ramp->start) {
				return 0.0;
			}
			return static_cast<double>(entry.ramp->start - mood) / static_cast<double>(entry.ramp->start - entry.ramp->full);
		}

		/// Every step of `chain` gives a thought.
		[[nodiscard]] bool onlyThinks(const assets::ChainEntry& chain) {
			return std::ranges::all_of(chain.steps, [](const assets::ChainStep& step) { return std::holds_alternative<assets::ThinkStep>(step.step); });
		}

		/// `chain`, or a chain it runs or fetches with, sets down what it took.
		[[nodiscard]] bool dropsTaken(const assets::EntryLibrary& library, assets::EntryHandle<assets::ChainEntry> chain, std::size_t depth) {
			for (const assets::ChainStep& step : library.chains[chain.index].steps) {
				const assets::EntryHandle<assets::ChainEntry> nested = assets::nestedChain(step);
				if (std::holds_alternative<assets::DropStep>(step.step) ||
					(nested.valid() && depth + 1 < ChainProgress::kMaxDepth && dropsTaken(library, nested, depth + 1))) {
					return true;
				}
			}
			return false;
		}

		/// What a thought about a drawn target is about: the goods drawn from a storage container ("Ate the last Berry"),
		/// else the entity it is, else its kind of thing, else nothing.
		[[nodiscard]] ThoughtSubject subjectOf(const ChainTarget& target) {
			if (target.kind() == ChainTarget::Kind::StorageContainer && target.item != 0) {
				return ThoughtSubject::aboutKind(target.item);
			}
			if (target.entity() != kInvalidEntity) {
				return ThoughtSubject::aboutEntity(target.entity());
			}
			return target.defNameId != 0 ? ThoughtSubject::aboutKind(target.defNameId) : ThoughtSubject::aboutNothing();
		}

		/// A behavior's label as its card and toast read it, `{target}` unfilled: its id when it has none.
		[[nodiscard]] const std::string& labelOf(const assets::BehaviorEntry& behavior) {
			return behavior.label.empty() ? behavior.id : behavior.label;
		}

		/// Whom an episode in bursts got most off his chest to: the colonist who received the most of its bursts, the one
		/// who received the latest of them on a tie.
		[[nodiscard]] ThoughtSubject mostHeard(const LowMoodEpisode& episode) {
			const BurstReceiver* most = nullptr;
			for (const BurstReceiver& receiver : episode.receivers) {
				if (most == nullptr || receiver.heard > most->heard || (receiver.heard == most->heard && receiver.lastRun > most->lastRun)) {
					most = &receiver;
				}
			}
			return most != nullptr ? ThoughtSubject::aboutEntity(most->colonist) : ThoughtSubject::aboutNothing();
		}

	} // namespace

	/// count_of for the colonist where he stands, and the facts of the target his behavior drew, as its query weighed them.
	/// Neither draws from a generator, so a row naming them leaves every draw as it was. A count costs one walk of the
	/// remembered things its query's `<from>` rows read (at most ecs::Memory::kMaxWorldEntities) with its movers and
	/// storage containers, and the same query asked again in its life is counted once (it asks for one colonist, standing,
	/// at one moment); a fact one evaluation's setup. Both are asked only by a row that names them.
	///
	/// It refers to the caller's requests, which must outlive its use, and copies only the drawn candidate.
	class AIDecisionSystem::EpisodeQueries final : public conditions::QueryAccess {
	  public:
		EpisodeQueries(AIDecisionSystem& newDecisions, const queries::QueryRequest& newAsker, double newNow)
			: decisions(newDecisions),
			  asker(newAsker),
			  now(newNow) {}

		/// From here on the facts of `target` are read: the candidate `drawnBy`'s query drew, copied, since the evaluator's
		/// next call clears what its result read.
		void drew(const queries::QueryRequest& drawnBy, const queries::QueryCandidate& target) {
			drawRequest = &drawnBy;
			drawn = target;
		}

		void forgetDrawn() {
			drawRequest = nullptr;
			drawn.reset();
		}

		std::optional<uint32_t> count(uint32_t query, const conditions::ConditionContext& /*context*/) override {
			const auto known = std::ranges::find(counts.begin(), counts.begin() + static_cast<std::ptrdiff_t>(countsHeld), query, &Counted::query);
			if (known != counts.begin() + static_cast<std::ptrdiff_t>(countsHeld)) {
				return known->survivors;
			}
			queries::QueryRequest request = asker;
			request.query = assets::EntryHandle<assets::QueryEntry>{query};
			const queries::QueryCount counted =
				decisions.evaluator->count(request, decisions.lowMoodQueryWorld(decisions.evaluator->readsStorageContainers(request.query), now, nullptr));
			const std::optional<uint32_t> survivors =
				counted.outcome == queries::QueryOutcome::FactNotAnswered ? std::nullopt : std::optional<uint32_t>(counted.survivors);
			if (countsHeld < counts.size()) {
				counts[countsHeld++] = {.query = query, .survivors = survivors};
			}
			return survivors;
		}

		std::optional<double> targetFact(uint16_t fact, const conditions::ConditionContext& /*context*/) override {
			if (drawRequest == nullptr || !drawn.has_value()) {
				return std::nullopt;
			}
			// What the fact reads is listed for it, whatever the target's own query reads.
			const bool storage = queries::kFactSpecs[fact].readsStorageContainers || decisions.evaluator->readsStorageContainers(drawRequest->query);
			return decisions.evaluator->factOf(*drawRequest, decisions.lowMoodQueryWorld(storage, now, nullptr), *drawn, fact);
		}

	  private:
		/// A count already made, kept for the queries asked again; a fixed few, so keeping them never allocates.
		struct Counted {
			uint32_t				query = 0;
			std::optional<uint32_t> survivors;
		};

		AIDecisionSystem&					   decisions;
		const queries::QueryRequest&		   asker;
		const queries::QueryRequest*		   drawRequest = nullptr;
		std::optional<queries::QueryCandidate> drawn;
		std::array<Counted, 8>				   counts{};
		std::size_t							   countsHeld = 0;
		double								   now = 0.0;
	};

	queries::QueryRequest AIDecisionSystem::askerOf(EntityID entity, world::WorldPoint position, const Memory& memory) const {
		queries::QueryRequest request;
		request.creature = entity;
		request.sharedOnly = sharedGoodsOnly(ChainEntryKind::LowMood);
		request.position = position;
		if (const auto* radius = world->getComponent<AgentRadius>(entity)) {
			request.agentRadius = radius->radiusMeters;
		}
		request.memory = &memory;
		request.reach = world->getComponent<SourceReachMemo>(entity);
		if (const auto* traits = world->getComponent<Traits>(entity)) {
			request.traits = traits->ids;
		}
		return request;
	}

	queries::QueryWorld AIDecisionSystem::lowMoodQueryWorld(bool listsStorageContainers, double now, foundation::Pcg32* generator) {
		queries::QueryWorld queryWorld{
			.navigation = m_navSystem,
			.ground = ground,
			.claims = &m_claims,
			.world = world,
			.piles = m_loosePiles,
			.cutWork = cutWork,
			.regrowth = onSourceRegrowth ? &decisionRegrowth : nullptr,
			.now = now,
			.recentSightingGameMinutes = assets::MemoryConfig::Get().recentSightingGameMinutes(),
			.generator = generator,
			.builderStands = &builderStands,
			.construction = m_constructionWorld,
		};
		if (const auto* items = world->tryGetSystem<PlacedItemSystem>()) {
			queryWorld.placedItems = &items->items();
		}
		if (listsStorageContainers) {
			queryWorld.storageContainers = storageContainers(queryWorld.storageContainersStamp);
		}
		return queryWorld;
	}

	void AIDecisionSystem::rollLowMood(EntityID entity, world::WorldPoint position, const Memory& memory, Task& task, double now) {
		// Between looks this comparison is all the roll costs him.
		auto* tendencies = world->getComponent<MoodTendencies>(entity);
		if (tendencies != nullptr && now - tendencies->lookedAt < kSimulationSecondsPerGameHour) {
			return;
		}
		const CreatureChains* creature = creatureOf(entity);
		const auto*			  mood = world->getComponent<Mood>(entity);
		if (creature == nullptr || creature->lowMood.empty() || mood == nullptr || !isColonyMember(*world, entity)) {
			return;
		}
		const assets::MoodConfig& config = assets::MoodConfig::Get();
		if (!config.loaded()) {
			if (!reportedNoEpisodeTuning) {
				LOG_ERROR(Engine, "[AI] A creature has low-mood behaviors and no mood config is loaded; nothing rolls");
				reportedNoEpisodeTuning = true;
			}
			return;
		}
		const assets::MoodEpisodes& episodes = config.episodes();
		foundation::Pcg32			draws = world->drawsFor(entity, DrawPurpose::EpisodeRoll);
		if (tendencies == nullptr) {
			startTendencies(entity, now, draws);
			return;
		}
		const double sinceLook = now - tendencies->lookedAt;
		tendencies->lookedAt = now;
		for (std::size_t level = 0; level < kMoodLevels && static_cast<float>(level) <= mood->value; ++level) {
			tendencies->lastAtOrAbove[level] = now;
		}
		// The behavior he last picked holds its affinity; every other drifts back toward his baseline, so what he learned
		// fades and his attributes and traits stay.
		const float drift = episodes.affinity.driftPerGameHour * static_cast<float>(sinceLook / kSimulationSecondsPerGameHour);
		for (BehaviorAffinity& held : tendencies->affinities) {
			if (held.behavior == tendencies->lastPicked) {
				continue;
			}
			held.learned = std::max(held.learned - drift, 0.0F);
		}
		if (world->hasComponent<LowMoodEpisode>(entity) || now < tendencies->cooldownEndsAt) {
			return;
		}
		// No episode wakes a sleeper: he is looked at while he sleeps, and rolls once he is up.
		if (const auto* action = world->getComponent<Action>(entity); action != nullptr && action->asleep()) {
			return;
		}
		const double chance = episodeChance(episodes.roll, mood->value, episodeShift(*world, entity, episodes.shift));
		if (chance <= 0.0 || draws.nextDouble() >= chance) {
			return;
		}
		ChainTarget													  drawn;
		const std::optional<assets::EntryHandle<assets::BehaviorEntry>> picked =
			pickLowMood(entity, *creature, position, memory, task, mood->value, now, draws, drawn);
		if (picked.has_value()) {
			beginEpisode(entity, *picked, drawn, task, now);
		}
	}

	MoodTendencies& AIDecisionSystem::startTendencies(EntityID entity, double now, foundation::Pcg32& draws) {
		// He has learned nothing yet: each affinity is his baseline.
		MoodTendencies started;
		started.lastAtOrAbove.fill(now);
		const double firstHourIn = draws.nextDouble() * kSimulationSecondsPerGameHour;
		started.lookedAt = now - kSimulationSecondsPerGameHour + firstHourIn;
		return world->addComponent<MoodTendencies>(entity, std::move(started));
	}

	void AIDecisionSystem::beginEpisode(
		EntityID entity, assets::EntryHandle<assets::BehaviorEntry> picked, const ChainTarget& drawn, Task& task, double now
	) {
		const assets::MoodEpisodes& episodes = assets::MoodConfig::Get().episodes();
		const assets::BehaviorEntry& behavior = library->behaviors[picked.index];
		// The picked behavior grows on him, to the cap in all, and a run of the same behavior counts on whatever rolls
		// missed between.
		if (auto* tendencies = world->getComponent<MoodTendencies>(entity)) {
			auto learned = std::ranges::find(tendencies->affinities, picked, &BehaviorAffinity::behavior);
			if (learned == tendencies->affinities.end()) {
				learned = tendencies->affinities.insert(learned, BehaviorAffinity{.behavior = picked});
			}
			const float room = episodes.affinity.most - affinityBaseline(*world, entity, behavior.lowMood->affinities, episodes.affinity);
			learned->learned = std::min(learned->learned + episodes.affinity.rise, room);
			std::erase_if(learned->recentPicks, [since = tendencyCountStart(now)](double pick) { return pick <= since; });
			learned->recentPicks.push_back(now);
			tendencies->inARow = tendencies->lastPicked == picked ? tendencies->inARow + 1 : 1;
			tendencies->lastPicked = picked;
		}
		// An episode whose chain only gives thoughts changes nothing in the world, so it never takes him off what he is
		// doing: no work suspended, no sleep woken, no control taken, for a thought.
		const assets::EntryHandle<assets::ChainEntry> effect = behavior.lowMood->effect.handle;
		const bool									  thoughtsOnly = onlyThinks(library->chains[effect.index]);
		// An episode takes him from the player, by the release the player's own uses, before it is held.
		const bool takenFromControl = !thoughtsOnly && world->hasComponent<PlayerControlled>(entity);
		if (takenFromControl) {
			releaseControl(entity);
		}
		// The target's name is read now, so his label holds for the episode whatever becomes of the target.
		const std::string* targetName = behavior.lowMood->target.has_value() ? keepTargetName(lowMoodTargetName(*world, drawn)) : nullptr;
		world->addComponent<LowMoodEpisode>(
			entity,
			LowMoodEpisode{
				.behavior = picked,
				.target = drawn,
				.targetName = targetName,
				.pickedAt = now,
				.cooldownHours = behavior.lowMood->cooldownHours,
				.setsDownTaken = dropsTaken(*library, behavior.lowMood->effect.handle, 0),
				.bursts = behavior.lowMood->bursts,
			}
		);
		// The announcement is the episode's entry in his Log: what he does, about whom, and what set it off.
		if (auto* thoughts = world->tryGetSystem<ThoughtSystem>()) {
			const std::optional<ThoughtEventTypeId> announce = thoughts->types().findType(behavior.lowMood->announce);
			const auto*								mood = world->getComponent<Mood>(entity);
			const auto*								needs = world->getComponent<NeedsComponent>(entity);
			if (!announce.has_value()) {
				LOG_ERROR(Engine, "[AI] An episode announces a thought type the thought types lack (%s)", behavior.lowMood->announce.c_str());
			} else {
				thoughts->create({
					.colonist = entity,
					.eventType = *announce,
					.subject = subjectOf(drawn),
					.moodCause = mood != nullptr && needs != nullptr
									 ? moodCauseLabel(*mood, *needs, world->getComponent<Thoughts>(entity), thoughts->types())
									 : std::string{},
				});
			}
		}
		LOG_INFO(Engine, "[AI] Entity %llu: episode %s begins", static_cast<unsigned long long>(entity), behavior.id.c_str());
		if (thoughtsOnly) {
			if (auto* actions = world->tryGetSystem<ActionSystem>()) {
				actions->giveThoughts(entity, drawn, effect);
			} else {
				LOG_ERROR(Engine, "[AI] Entity %llu: episode %s gives no thoughts: no ActionSystem", static_cast<unsigned long long>(entity), behavior.id.c_str());
			}
			endEpisode(entity, "it only gives thoughts", true);
			return;
		}
		requestDecision(task, DecisionCause::Episode);
		if (takenFromControl && onControlTaken) {
			onControlTaken(entity);
		}
	}

	queries::QueryRequest AIDecisionSystem::lowMoodTargetRequest(
		const queries::QueryRequest& asker, const CreatureChains::LowMoodBehavior& behavior, const Task& task
	) const {
		queries::QueryRequest request = asker;
		request.query = library->behaviors[behavior.behavior.index].lowMood->target->handle;
		request.claims = {
			.kinds = behavior.claimsOnTarget,
			.tier = m_rungs.lowMood,
			.bumps = assets::PriorityConfig::Get().bumps(m_rungs.lowMood),
			.self = {.colonist = asker.creature},
		};
		// A take to full or a packful claims that share of its target: what fills him at its nutrition, or what his pack has
		// room for of it.
		if (behavior.amountOnTarget == assets::StepAmount::Pack) {
			request.claims.packOf = world->getComponent<Inventory>(asker.creature);
		} else if (behavior.fill.has_value()) {
			const auto*	  needs = world->getComponent<NeedsComponent>(asker.creature);
			const uint8_t slot = needs != nullptr ? chainNeedSlots.slotOf(*needs, behavior.fill->need) : kNoNeedSlot;
			if (slot != kNoNeedSlot) {
				request.claims.mealShortfall = std::max(behavior.fill->upTo - needs->at(slot).value, 0.0F);
			}
		}
		return request;
	}

	AIDecisionSystem::EpisodeRefusal AIDecisionSystem::startEpisode(EntityID colonist, std::string_view behavior, std::optional<EntityID> target) {
		if (!world->isAlive(colonist)) {
			return EpisodeRefusal::NotAMember;
		}
		const CreatureChains* creature = creatureOf(colonist);
		auto*				  task = world->getComponent<Task>(colonist);
		const auto*			  position = world->getComponent<Location>(colonist);
		const auto*			  memory = world->getComponent<Memory>(colonist);
		if (!isColonyMember(*world, colonist) || world->getComponent<Mood>(colonist) == nullptr || task == nullptr || position == nullptr ||
			memory == nullptr) {
			return EpisodeRefusal::NotAMember;
		}
		if (creature == nullptr || creature->lowMood.empty() || !assets::MoodConfig::Get().loaded()) {
			return EpisodeRefusal::NoLowMoodBehavior;
		}
		const assets::EntryHandle<assets::BehaviorEntry> handle = library->findBehavior(behavior);
		const auto included = std::ranges::find(creature->lowMood, handle, &CreatureChains::LowMoodBehavior::behavior);
		if (!handle.valid() || included == creature->lowMood.end()) {
			return EpisodeRefusal::NoSuchBehavior;
		}
		if (world->hasComponent<LowMoodEpisode>(colonist)) {
			return EpisodeRefusal::InEpisode;
		}
		const assets::LowMoodEntry& entry = *library->behaviors[handle.index].lowMood;
		// As the roll never wakes a sleeper, neither does the dev verb; a behavior that only gives thoughts wakes nobody.
		if (const auto* action = world->getComponent<Action>(colonist);
			action != nullptr && action->asleep() && !onlyThinks(library->chains[entry.effect.handle.index])) {
			return EpisodeRefusal::Asleep;
		}
		if (!entry.target.has_value() && target.has_value()) {
			return EpisodeRefusal::TakesNoTarget;
		}
		const double now = world->getSystem<TimeSystem>().simulationSeconds();
		// Several can begin and end at one moment, between two updates: each draws its own.
		std::size_t begunNow = 0;
		if (const auto* tendencies = world->getComponent<MoodTendencies>(colonist)) {
			for (const BehaviorAffinity& affinity : tendencies->affinities) {
				begunNow += static_cast<std::size_t>(std::ranges::count(affinity.recentPicks, now));
			}
		}
		foundation::Pcg32 draws = world->drawsFor(colonist, DrawPurpose::AskedEpisode, begunNow);
		ChainTarget		  drawn;
		if (entry.target.has_value()) {
			ensureClaimIndex();
			evaluator->beginDecision();
			queries::QueryRequest request = lowMoodTargetRequest(askerOf(colonist, position->point, *memory), *included, *task);
			// A target named is looked for among every candidate the query keeps for him, not only the one it draws.
			if (target.has_value()) {
				request.alternates = kMostNamedTargetCandidates;
			}
			const queries::QueryResult result =
				evaluator->evaluate(request, lowMoodQueryWorld(evaluator->readsStorageContainers(request.query), now, &draws));
			const auto found = std::ranges::find_if(result.ranked, [&](const queries::QueryCandidate& candidate) {
				return !target.has_value() || candidate.entity() == *target;
			});
			if (found == result.ranked.end()) {
				return EpisodeRefusal::NoTarget;
			}
			drawn = chainTargetOf(*found);
		}
		if (world->getComponent<MoodTendencies>(colonist) == nullptr) {
			startTendencies(colonist, now, draws);
		}
		beginEpisode(colonist, handle, drawn, *task, now);
		return EpisodeRefusal::None;
	}

	std::vector<AIDecisionSystem::AffinityReading> AIDecisionSystem::affinitiesOf(EntityID colonist) const {
		std::vector<AffinityReading> readings;
		const CreatureChains*		 creature = creatureOf(colonist);
		if (creature == nullptr || !assets::MoodConfig::Get().loaded()) {
			return readings;
		}
		const assets::EpisodeAffinity& tuning = assets::MoodConfig::Get().episodes().affinity;
		const auto*					   tendencies = world->getComponent<MoodTendencies>(colonist);
		const double				   countSince = tendencyCountStart(world->getSystem<TimeSystem>().simulationSeconds());
		for (const CreatureChains::LowMoodBehavior& behavior : creature->lowMood) {
			const assets::BehaviorEntry& entry = library->behaviors[behavior.behavior.index];
			const BehaviorAffinity*		 learned = tendencies != nullptr ? tendencies->affinityFor(behavior.behavior) : nullptr;
			const float affinity = affinityOf(*world, colonist, entry.lowMood->affinities, learned != nullptr ? learned->learned : 0.0F, tuning);
			readings.push_back({
				.behavior = &entry.id,
				.affinity = affinity,
				.baseline = affinityBaseline(*world, colonist, entry.lowMood->affinities, tuning),
				.tendency = affinity >= tuning.tendencyAt ? &entry.lowMood->tendency : nullptr,
				.recentPicks = learned != nullptr ? learned->picksSince(countSince) : 0U,
			});
		}
		return readings;
	}

	std::vector<AIDecisionSystem::RollWeight> AIDecisionSystem::lastRollOf(EntityID colonist) const {
		std::vector<RollWeight> weights;
		const auto*				tendencies = world->getComponent<MoodTendencies>(colonist);
		if (tendencies == nullptr || library == nullptr) {
			return weights;
		}
		for (const BehaviorWeight& held : tendencies->lastRoll) {
			if (held.behavior.valid() && held.behavior.index < library->behaviors.size()) {
				weights.push_back({.behavior = &library->behaviors[held.behavior.index].id, .weight = held.weight});
			}
		}
		return weights;
	}

	std::optional<assets::EntryHandle<assets::BehaviorEntry>> AIDecisionSystem::pickLowMood(
		EntityID entity, const CreatureChains& creature, world::WorldPoint position, const Memory& memory, const Task& task, float mood, double now,
		foundation::Pcg32& draws, ChainTarget& drawn
	) {
		lowMoodCandidates.clear();
		ensureClaimIndex();
		// He may have decided nothing since the table last changed, or at all while the player controls him.
		if (auto* trace = world->getComponent<DecisionTrace>(entity)) {
			if (const auto* needs = world->getComponent<NeedsComponent>(entity)) {
				noteForbiddenNeeds(entity, *needs, *trace);
			}
		}
		evaluator->beginDecision();
		const auto*					tendencies = world->getComponent<MoodTendencies>(entity);
		const assets::EpisodeAffinity& tuning = assets::MoodConfig::Get().episodes().affinity;
		const queries::QueryRequest asker = askerOf(entity, position, memory);
		EpisodeQueries				engine(*this, asker, now);
		// What a behavior's target was drawn with, which the engine reads its facts by while the behavior's rows are asked.
		queries::QueryRequest drawnBy;
		for (const CreatureChains::LowMoodBehavior& behavior : creature.lowMood) {
			const std::size_t			index = behavior.behavior.index;
			const assets::LowMoodEntry& entry = *library->behaviors[index].lowMood;
			LowMoodCandidate			candidate{.behavior = behavior.behavior};
			engine.forgetDrawn();
			// A behavior that acts on something takes part once, with the target its query draws; with none drawn it is out.
			if (entry.target.has_value()) {
				drawnBy = lowMoodTargetRequest(asker, behavior, task);
				const queries::QueryResult result =
					evaluator->evaluate(drawnBy, lowMoodQueryWorld(evaluator->readsStorageContainers(drawnBy.query), now, &draws));
				if (result.target() == nullptr) {
					continue;
				}
				candidate.target = chainTargetOf(*result.target());
				engine.drew(drawnBy, *result.target());
			}
			const BehaviorAffinity* learned = tendencies != nullptr ? tendencies->affinityFor(behavior.behavior) : nullptr;
			const float				affinity = affinityOf(*world, entity, entry.affinities, learned != nullptr ? learned->learned : 0.0F, tuning);
			double					weight = entry.base * rampAt(entry, mood) * affinity;
			const conditions::ConditionContext asked{
				.world = *world,
				.colonist = entity,
				.target = candidate.target.entity(),
				.targetDrawn = entry.target.has_value(),
				.queries = &engine
			};
			// A weight row applies only while its condition is true, and a per row raises its multiplier to its term's
			// value; an Unknown applies neither.
			for (std::size_t row = 0; row < entry.weights.size() && weight > 0.0; ++row) {
				if (const std::optional<uint32_t> condition = rowConditions->ofLowMoodWeight(index, row)) {
					weight *= rowConditions->holds(*condition, asked) ? entry.weights[row].multiply : 1.0F;
				} else if (const std::optional<uint32_t> per = rowConditions->perOfLowMoodWeight(index, row)) {
					const std::optional<double> times = rowConditions->number(*per, asked);
					weight *= times.has_value() ? std::pow(static_cast<double>(entry.weights[row].multiply), *times) : 1.0;
				}
			}
			// A requirement false or Unknown keeps the behavior out of the roll.
			for (std::size_t row = 0; row < entry.requirements.size() && weight > 0.0; ++row) {
				const std::optional<uint32_t> requirement = rowConditions->ofLowMoodRequirement(index, row);
				assert(requirement.has_value() && "the row conditions compiled from this library hold every requirement");
				if (!requirement.has_value() || !rowConditions->holds(*requirement, asked)) {
					weight = 0.0;
				}
			}
			// A per row raised to a large value could leave the weight unbounded, which no draw can be made over.
			if (weight > 0.0) {
				candidate.weight = std::min(weight, kMostEpisodeWeight);
				lowMoodCandidates.push_back(candidate);
			}
		}
		if (auto* held = world->getComponent<MoodTendencies>(entity)) {
			held->lastRoll.clear();
			for (const LowMoodCandidate& candidate : lowMoodCandidates) {
				held->lastRoll.push_back({.behavior = candidate.behavior, .weight = candidate.weight});
			}
		}
		if (lowMoodCandidates.empty()) {
			return std::nullopt;
		}
		double total = 0.0;
		for (const LowMoodCandidate& candidate : lowMoodCandidates) {
			total += candidate.weight;
		}
		double drawnWeight = draws.nextDouble() * total;
		for (const LowMoodCandidate& candidate : lowMoodCandidates) {
			if (drawnWeight < candidate.weight || &candidate == &lowMoodCandidates.back()) {
				drawn = candidate.target;
				return candidate.behavior;
			}
			drawnWeight -= candidate.weight;
		}
		return std::nullopt;
	}

	void AIDecisionSystem::addLowMoodOption(const ChainDecision& decision, DecisionTrace& trace) {
		auto* held = world->getComponent<LowMoodEpisode>(decision.entity);
		if (held == nullptr) {
			return;
		}
		const assets::BehaviorEntry& behavior = library->behaviors[held->behavior.index];
		const Task&					 task = decision.currentTask;
		const bool runs = task.chain.active() && task.chain.entryKind == ChainEntryKind::LowMood &&
						  task.chain.lowMood == held->behavior;
		// An episode is never resumed: once its chain has run, it ends with it, finished or taken over by a critical need.
		if (held->started && !runs) {
			endEpisode(decision.entity, held->chainFinished ? "its chain finished" : "its chain ended unfinished");
			return;
		}
		if (!held->started && runs) {
			markEpisodeStarted(decision.entity);
		}
		// A walk with no way to its end is over at the decision its failure asks for: nothing of the act was done.
		if (runs && task.navState == NavState::CantFindWayTo) {
			endEpisode(decision.entity, "its walk found no way");
			return;
		}
		// Orders and direct control are refused while it is held, and its own ends count from the act, so whatever keeps the
		// act from beginning (an action that cannot be interrupted, a sleep, a walk that neither arrives nor fails) is
		// waited on only so long.
		const assets::LowMoodEntry& entry = *behavior.lowMood;
		const double				waitLimit = assets::MoodConfig::Get().episodes().startWithinGameHours * kSimulationSecondsPerGameHour;
		if (!held->actStartedAt.has_value() && decision.now - held->pickedAt > waitLimit) {
			endEpisode(decision.entity, "its act did not begin in time");
			return;
		}
		// The behavior's own ends bound it once its act has begun, never the walk to it, and a run that reaches one ran its
		// course, so it gives its relief.
		const bool acting = held->actStartedAt.has_value();
		if (acting && entry.endsHours.has_value() && decision.now - *held->actStartedAt >= *entry.endsHours * kSimulationSecondsPerGameHour) {
			endEpisode(decision.entity, "its hours are up", true);
			return;
		}
		// An end is asked of him alone (its rows name no target), and at most once a game minute: a count_of or observed in it
		// costs what it costs once a minute, not at every decision.
		if (acting && !entry.endsWhen.empty() && decision.now - held->endsAskedAt >= kSimulationSecondsPerGameMinute) {
			held->endsAskedAt = decision.now;
			const queries::QueryRequest asker = askerOf(decision.entity, decision.position, decision.memory);
			EpisodeQueries				engine(*this, asker, decision.now);
			for (std::size_t row = 0; row < entry.endsWhen.size(); ++row) {
				const std::optional<uint32_t> condition = rowConditions->ofLowMoodEnd(held->behavior.index, row);
				assert(condition.has_value() && "the row conditions compiled from this library hold every end");
				if (condition.has_value() && rowConditions->holds(*condition, {.world = *world, .colonist = decision.entity, .queries = &engine})) {
					endEpisode(decision.entity, "an end it names came", true);
					return;
				}
			}
		}
		EvaluatedOption option;
		option.tier = m_rungs.lowMood;
		option.reason = labelOf(behavior).c_str();
		option.lowMoodLabel = true;
		option.labelTarget = held->targetName;
		const assets::EntryHandle<assets::ChainEntry> effect = behavior.lowMood->effect.handle;
		offerChain(decision, {.chain = effect, .kind = ChainEntryKind::LowMood, .lowMood = held->behavior, .target = held->target}, option, effect.index, trace);
		if (trace.options.back().status != OptionStatus::Available) {
			endEpisode(decision.entity, "it cannot be done");
		}
	}

	void AIDecisionSystem::settleUnstartedEpisode(EntityID colonist, const DecisionTrace& trace) {
		const auto* held = world->getComponent<LowMoodEpisode>(colonist);
		if (held == nullptr || held->started) {
			return;
		}
		const auto offered = std::ranges::find_if(trace.options, [this](const EvaluatedOption& option) {
			return option.chainOffer < chainOffers.size() &&
				   chainOffers[option.chainOffer].kind == ChainEntryKind::LowMood;
		});
		// A pick waits for nothing but an action that cannot be interrupted: one a higher rung takes, or that cannot be had
		// once offered, is over, as one taken over after it began is.
		if (offered != trace.options.end() && offered->status != OptionStatus::Selected) {
			endEpisode(colonist, "a higher rung took him before it began");
		}
	}

	void AIDecisionSystem::markEpisodeStarted(EntityID colonist) {
		auto* held = world->getComponent<LowMoodEpisode>(colonist);
		if (held != nullptr) {
			held->started = true;
		}
		// An episode taking him off a running order ends it at his next decision; one beginning while an order waits put
		// down ends that order too. An order given and never begun waits behind the episode.
		const auto* order = world->getComponent<PlayerOrder>(colonist);
		if (order != nullptr && order->stage == OrderStage::PutDown) {
			dropOrder(colonist, "a mood episode began");
		}
	}

	const std::string* AIDecisionSystem::lowMoodCardOf(const Task& task) const {
		const assets::EntryHandle<assets::BehaviorEntry> behavior = task.chain.lowMood;
		if (!task.chain.active() || task.chain.entryKind != ChainEntryKind::LowMood || library == nullptr ||
			!behavior.valid() || behavior.index >= library->behaviors.size()) {
			return nullptr;
		}
		return &library->behaviors[behavior.index].lowMood->card;
	}

	std::optional<AIDecisionSystem::EpisodeToast> AIDecisionSystem::episodeToastOf(EntityID colonist) const {
		const auto* held = world->getComponent<LowMoodEpisode>(colonist);
		if (held == nullptr || library == nullptr || held->behavior.index >= library->behaviors.size()) {
			return std::nullopt;
		}
		const assets::BehaviorEntry& behavior = library->behaviors[held->behavior.index];
		if (behavior.lowMood->toast == assets::ToastLevel::None) {
			return std::nullopt;
		}
		return EpisodeToast{
			.level = behavior.lowMood->toast,
			.text = lowMoodLabelText(labelOf(behavior), held->targetName),
		};
	}

	std::optional<std::string> AIDecisionSystem::renameEpisodeTarget(EntityID colonist, const ChainTarget& target) {
		auto* held = world->getComponent<LowMoodEpisode>(colonist);
		if (held == nullptr || held->bursts == 0 || library == nullptr || held->behavior.index >= library->behaviors.size()) {
			return std::nullopt;
		}
		const assets::BehaviorEntry& behavior = library->behaviors[held->behavior.index];
		if (!behavior.lowMood->target.has_value()) {
			return std::nullopt;
		}
		held->targetName = keepTargetName(lowMoodTargetName(*world, target));
		return lowMoodLabelText(labelOf(behavior), held->targetName);
	}

	const std::string* AIDecisionSystem::keepTargetName(std::string name) {
		const auto kept = std::ranges::find(episodeTargetNames, name);
		if (kept != episodeTargetNames.end()) {
			return &*kept;
		}
		return &episodeTargetNames.emplace_back(std::move(name));
	}

	void AIDecisionSystem::endEpisode(EntityID colonist, const char* why, bool ranItsCourse) {
		const auto* held = world->getComponent<LowMoodEpisode>(colonist);
		if (held == nullptr) {
			return;
		}
		const LowMoodEpisode		ended = *held;
		const assets::LowMoodEntry& entry = *library->behaviors[ended.behavior.index].lowMood;
		world->removeComponent<LowMoodEpisode>(colonist);
		LOG_INFO(
			Engine, "[AI] Entity %llu: episode %s ends (%s)", static_cast<unsigned long long>(colonist),
			library->behaviors[ended.behavior.index].id.c_str(), why
		);
		const assets::MoodEpisodes& episodes = assets::MoodConfig::Get().episodes();
		const double				now = world->getSystem<TimeSystem>().simulationSeconds();
		// Each behavior rests him for as long as its own kind of episode calls for, however it ended.
		if (auto* tendencies = world->getComponent<MoodTendencies>(colonist)) {
			tendencies->cooldownEndsAt = now + (static_cast<double>(ended.cooldownHours) * kSimulationSecondsPerGameHour);
		}
		// Goods its chain took to set down, and had not when it ended, go down where he stands as its drop would have left
		// them; what a chain keeps (a hoard) stays his.
		if (ended.takenQuantity > 0 && ended.setsDownTaken) {
			if (auto* actions = world->tryGetSystem<ActionSystem>()) {
				actions->dropOnGround(colonist, ended.takenItem, ended.takenQuantity);
			}
		}
		auto* thoughts = world->tryGetSystem<ThoughtSystem>();
		if (thoughts == nullptr) {
			return;
		}
		// Whoever was on his way to what he took is told who took it once he has eaten any of it, however it ended.
		if (!entry.reliefWanted.empty() && ended.ateTaken) {
			if (const std::optional<ThoughtEventTypeId> wanted = thoughts->types().findType(entry.reliefWanted)) {
				for (const EntityID other : ended.wantedBy) {
					if (world->isAlive(other) && world->getComponent<Mood>(other) != nullptr) {
						thoughts->create({.colonist = other, .eventType = *wanted, .subject = ThoughtSubject::aboutEntity(colonist)});
					}
				}
			} else {
				LOG_ERROR(Engine, "[AI] Relief names a thought type the thought types lack (%s)", entry.reliefWanted.c_str());
			}
		}
		// Relief comes from a run that ran its course (its chain to its end, or one of its own ends), never an interruption;
		// an episode in bursts gives its share for the bursts that landed however it ended, none when that rounds to 0. Any
		// relief ends the stack holding it together builds.
		const bool inBursts = ended.bursts > 0;
		if ((!inBursts && !(ended.chainFinished || ranItsCourse)) || entry.relief == assets::Relief::None) {
			return;
		}
		const assets::ReliefSize& size = episodes.relief[static_cast<std::size_t>(entry.relief)];
		const float				  mood = inBursts ? burstAmount(size.mood, ended.landed, ended.bursts) : size.mood;
		if (inBursts && mood == 0.0F) {
			return;
		}
		const std::optional<ThoughtEventTypeId> relief = thoughts->types().findType(entry.reliefThought);
		const std::optional<ThoughtEventTypeId> stack = thoughts->types().findType(episodes.reliefEnds);
		if (!relief.has_value() || !stack.has_value()) {
			LOG_ERROR(Engine, "[AI] Relief names a thought type the thought types lack (%s, %s)", entry.reliefThought.c_str(), episodes.reliefEnds.c_str());
			return;
		}
		// After bursts, a relief whose words name somebody names whom he got most off his chest to, and one whose words
		// name nobody is about nobody.
		const ThoughtType& reliefType = thoughts->types().type(*relief);
		const bool		   namesSubject = reliefType.label.find("{subject}") != std::string::npos ||
								  std::ranges::any_of(reliefType.lines, &ThoughtLine::namesSubject);
		thoughts->endEveryHeld(colonist, *stack);
		thoughts->create({
			.colonist = colonist,
			.eventType = *relief,
			.subject = !inBursts ? subjectOf(ended.target) : namesSubject ? mostHeard(ended) : ThoughtSubject::aboutNothing(),
			.moodEffect = MoodEffect::timed(mood, size.gameHours),
		});
	}

} // namespace ecs
