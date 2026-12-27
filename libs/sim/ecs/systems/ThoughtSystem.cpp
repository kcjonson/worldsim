#include "ThoughtSystem.h"

#include "../World.h"
#include "TimeSystem.h"

#include <conditions/ConditionVocabulary.h>

#include <cedar/utils/Log.h>

#include <algorithm>
#include <tuple>
#include <utility>

namespace ecs {

	namespace {
		bool hasRunOut(const Thought& thought, double now) {
			return isHeld(thought) && thought.moodEffect->lasts == MoodEffectLasts::ForDuration && thought.expiresAt <= now;
		}

		bool isCheckDue(const Thought& thought, double now) {
			return isHeld(thought) && thought.moodEffect->lasts == MoodEffectLasts::WhileCauseHolds && thought.nextCheckAt <= now;
		}

		/// A timed thought that has run out is no fold target; the next pass ends it.
		Thought* findHeld(Thoughts& thoughts, ThoughtEventTypeId eventType, const ThoughtSubject& subject, double now) {
			for (const ThoughtId id : thoughts.heldIds) {
				Thought* thought = findThought(thoughts, id);
				if (thought->eventType == eventType && thought->subject == subject && !hasRunOut(*thought, now)) {
					return thought;
				}
			}
			return nullptr;
		}

		double expiryFor(const MoodEffect& effect, double from) {
			if (effect.lasts != MoodEffectLasts::ForDuration) {
				return 0.0;
			}
			return from + static_cast<double>(effect.durationGameHours) * kSimulationSecondsPerGameHour;
		}

		EntityID targetOf(const ThoughtSubject& subject) {
			const bool isEntity = subject.kind == ThoughtSubjectKind::Colonist || subject.kind == ThoughtSubjectKind::Entity;
			return isEntity ? subject.entity : kInvalidEntity;
		}

		/// `name`'s index in `names`, added the first time it is given.
		uint32_t intern(std::vector<std::string>& names, const std::string& name) {
			const auto found = std::ranges::find(names, name);
			if (found != names.end()) {
				return static_cast<uint32_t>(found - names.begin());
			}
			names.push_back(name);
			return static_cast<uint32_t>(names.size() - 1);
		}

		bool holds(
			const conditions::ConditionVocabulary&		vocabulary,
			const std::optional<conditions::Condition>& condition,
			const conditions::ConditionContext&			context
		) {
			return !condition.has_value() || vocabulary.evaluate(*condition, context) == conditions::Truth::True;
		}
	} // namespace

	ThoughtSystem::ThoughtSystem(const ThoughtTypes& types)
		: thoughtTypes(types) {}

	void ThoughtSystem::update(float /*deltaTime*/) {
		const double now = world->getSystem<TimeSystem>().simulationSeconds();
		dueScratch.clear();
		for (auto [colonist, thoughts] : world->view<Thoughts>()) {
			for (const ThoughtId id : thoughts.heldIds) {
				const Thought* thought = findThought(thoughts, id);
				if (hasRunOut(*thought, now)) {
					dueScratch.push_back({.dueAt = thought->expiresAt, .colonist = colonist, .thought = id});
				} else if (isCheckDue(*thought, now)) {
					dueScratch.push_back({.dueAt = thought->nextCheckAt, .colonist = colonist, .thought = id});
				}
			}
		}
		std::sort(dueScratch.begin(), dueScratch.end(), [](const DueThought& left, const DueThought& right) {
			return std::tie(left.dueAt, left.colonist, left.thought) < std::tie(right.dueAt, right.colonist, right.thought);
		});
		// Handled after the walk, and each one looked up again: an ended observer, or an <ends> thought, may
		// create or end thoughts or destroy the colonist.
		for (const DueThought& due : dueScratch) {
			Thoughts* thoughts = world->getComponent<Thoughts>(due.colonist);
			if (thoughts == nullptr) {
				continue;
			}
			Thought* thought = findThought(*thoughts, due.thought);
			if (thought == nullptr) {
				continue;
			}
			if (hasRunOut(*thought, now)) {
				endHeld(due.colonist, *thoughts, *thought, thought->expiresAt);
			} else if (isCheckDue(*thought, now)) {
				if (causeHasPassed(due.colonist, *thought)) {
					endHeld(due.colonist, *thoughts, *thought, now);
				} else {
					thought->nextCheckAt = now + thoughtTypes.whileCheckSimulationSeconds();
				}
			}
		}
	}

	ThoughtHandle ThoughtSystem::create(const CreateThoughtArgs& args) {
		if (!world->isAlive(args.colonist)) {
			LOG_ERROR(
				Engine,
				"ThoughtSystem::create: colonist %llu is not alive; thought type %u dropped",
				static_cast<unsigned long long>(args.colonist),
				args.eventType
			);
			return {};
		}
		if (args.eventType >= thoughtTypes.typeCount()) {
			LOG_ERROR(Engine, "ThoughtSystem::create: no thought type %u", args.eventType);
			return {};
		}
		const ThoughtType&				   type = thoughtTypes.type(args.eventType);
		const conditions::ConditionContext context{.world = *world, .colonist = args.colonist, .target = targetOf(args.subject)};
		const std::optional<uint16_t>	   typeFeeling = chooseFeeling(type, context);
		if (!typeFeeling.has_value()) {
			LOG_DEBUG(
				Engine,
				"Thought '%s' on colonist %llu: none of its feelings applies, nothing recorded",
				type.name.c_str(),
				static_cast<unsigned long long>(args.colonist)
			);
			return {};
		}
		const ThoughtFeeling&	   feeling = type.feelings[*typeFeeling];
		std::optional<MoodEffect> moodEffect = args.moodEffect.has_value() ? args.moodEffect : feeling.moodEffect;
		// A burst's share of the effect, at least 1 once it has any: one burst heard stings a little.
		if (args.burst.has_value() && moodEffect.has_value() && moodEffect->amount != 0.0F) {
			const float shared = burstAmount(moodEffect->amount, args.burst->heard, args.burst->count);
			moodEffect->amount = shared != 0.0F ? shared : std::copysign(1.0F, moodEffect->amount);
		}
		const uint32_t burstsHeard = args.burst.has_value() ? args.burst->heard : 0U;
		const TimeSystem&				 time = world->getSystem<TimeSystem>();
		const double					 now = time.simulationSeconds();

		// A repeat the colonist feels nothing about ends what he held. Ending it may run observers and its
		// <ends> thought, so the record is looked up after.
		if (Thoughts* existing = world->getComponent<Thoughts>(args.colonist); existing != nullptr && !moodEffect.has_value()) {
			if (Thought* held = findHeld(*existing, args.eventType, args.subject, now); held != nullptr) {
				endHeld(args.colonist, *existing, *held, now);
				if (!world->isAlive(args.colonist)) {
					return {};
				}
			}
		}

		Thoughts* thoughts = world->getComponent<Thoughts>(args.colonist);
		if (thoughts == nullptr) {
			thoughts = &world->addComponent<Thoughts>(args.colonist);
		}

		const std::optional<std::string> subjectName = thoughtSubjectName(*world, args.subject);
		std::optional<uint16_t>			 lastLine;
		if (const auto found = thoughts->lastLines.find(args.eventType); found != thoughts->lastLines.end()) {
			lastLine = found->second;
		}
		const std::optional<uint16_t> line = chooseLine(type, feeling.feeling, context, subjectName.has_value(), lastLine, thoughts->revision);
		if (line.has_value()) {
			thoughts->lastLines[args.eventType] = *line;
		}
		const std::optional<uint32_t> subjectNameIndex = subjectName.has_value() ? std::optional(intern(thoughts->subjectNames, *subjectName)) : std::nullopt;
		const std::optional<uint32_t> moodCauseIndex = args.moodCause.empty() ? std::nullopt : std::optional(intern(thoughts->causeNames, args.moodCause));
		const double				  nextCheckAt = now + thoughtTypes.whileCheckSimulationSeconds();

		if (moodEffect.has_value()) {
			if (Thought* held = findHeld(*thoughts, args.eventType, args.subject, now); held != nullptr) {
				// A burst never lowers what he holds: a smaller share keeps the held effect, its hours started again, and the
				// bursts that gave it, which are the count the Log reads beside it. A burst's count is its own, not a stack's.
				if (args.burst.has_value()) {
					if (held->moodEffect.has_value() && std::abs(held->moodEffect->amount) > std::abs(moodEffect->amount) &&
						std::signbit(held->moodEffect->amount) == std::signbit(moodEffect->amount)) {
						moodEffect->amount = held->moodEffect->amount;
					} else {
						held->burstsHeard = burstsHeard;
					}
				} else {
					held->burstsHeard = 0;
					if (type.stacks) {
						++held->count;
					}
				}
				held->feeling = feeling.feeling;
				held->typeFeeling = *typeFeeling;
				held->line = line;
				held->subjectName = subjectNameIndex;
				// A repeat given without a cause leaves the one the held thought has.
				if (moodCauseIndex.has_value()) {
					held->moodCause = moodCauseIndex;
				}
				held->moodEffect = moodEffect;
				held->importance = type.importance;
				held->lastRepeatedAt = now;
				held->lastRepeatedClock = time.clockTime();
				held->expiresAt = expiryFor(*moodEffect, now);
				held->nextCheckAt = nextCheckAt;
				++thoughts->revision;
				// Observers get a copy: one that creates a thought of its own may grow the record under them.
				const Thought repeated = *held;
				for (size_t index = 0, count = arrivedObservers.size(); index < count; ++index) {
					arrivedObservers[index](args.colonist, repeated, ThoughtArrival::Repeat);
				}
				return {.colonist = args.colonist, .thought = repeated.id};
			}
		}

		const Thought thought{
			.id = thoughts->nextId++,
			.eventType = args.eventType,
			.subject = args.subject,
			.feeling = feeling.feeling,
			.typeFeeling = *typeFeeling,
			.line = line,
			.subjectName = subjectNameIndex,
			.moodCause = moodCauseIndex,
			.moodEffect = moodEffect,
			.importance = type.importance,
			.arrivedAt = now,
			.arrivedClock = time.clockTime(),
			.lastRepeatedAt = now,
			.lastRepeatedClock = time.clockTime(),
			.expiresAt = moodEffect.has_value() ? expiryFor(*moodEffect, now) : 0.0,
			.nextCheckAt = nextCheckAt,
			.burstsHeard = burstsHeard,
		};
		if (thought.moodEffect.has_value()) {
			thoughts->heldIds.push_back(thought.id);
		}
		thoughts->record.push_back(thought);
		++thoughts->revision;
		pruneThoughts(*thoughts, thoughtTypes.keeping(), now, pruneScratch);

		for (size_t index = 0, count = arrivedObservers.size(); index < count; ++index) {
			arrivedObservers[index](args.colonist, thought, ThoughtArrival::New);
		}
		return {.colonist = args.colonist, .thought = thought.id};
	}

	std::optional<uint16_t> ThoughtSystem::chooseFeeling(const ThoughtType& type, const conditions::ConditionContext& context) const {
		for (std::size_t index = 0; index < type.feelings.size(); ++index) {
			if (holds(thoughtTypes.vocabulary(), type.feelings[index].when, context)) {
				return static_cast<uint16_t>(index);
			}
		}
		return std::nullopt;
	}

	std::optional<uint16_t> ThoughtSystem::chooseLine(
		const ThoughtType&					type,
		FeelingId							feeling,
		const conditions::ConditionContext& context,
		bool								subjectHasName,
		std::optional<uint16_t>				lastLine,
		uint64_t							revision
	) {
		lineScratch.clear();
		// Lines are most specific first: the first specificity with a line that fits is the one picked from.
		for (std::size_t index = 0; index < type.lines.size(); ++index) {
			const ThoughtLine& line = type.lines[index];
			if (!lineScratch.empty() && line.specificity < type.lines[lineScratch.front()].specificity) {
				break;
			}
			const bool fits = (!line.feeling.has_value() || *line.feeling == feeling) && (!line.namesSubject || subjectHasName) &&
							  holds(thoughtTypes.vocabulary(), line.when, context);
			if (fits) {
				lineScratch.push_back(static_cast<uint16_t>(index));
			}
		}
		if (lineScratch.empty()) {
			return std::nullopt;
		}
		if (lineScratch.size() > 1 && lastLine.has_value()) {
			std::erase(lineScratch, *lastLine);
		}
		foundation::Pcg32 draws = world->drawsFor(context.colonist, DrawPurpose::ThoughtLine, revision);
		return lineScratch[draws.nextRange(static_cast<uint32_t>(lineScratch.size()))];
	}

	bool ThoughtSystem::causeHasPassed(EntityID colonist, const Thought& thought) const {
		const std::optional<conditions::Condition>& condition =
			thoughtTypes.type(thought.eventType).feelings[thought.typeFeeling].whileCondition;
		if (!condition.has_value()) {
			return false;
		}
		if (targetOf(thought.subject) != kInvalidEntity && !world->isAlive(thought.subject.entity)) {
			return true;
		}
		const conditions::ConditionContext context{.world = *world, .colonist = colonist, .target = targetOf(thought.subject)};
		return thoughtTypes.vocabulary().evaluate(*condition, context) == conditions::Truth::False;
	}

	bool ThoughtSystem::end(ThoughtHandle handle) {
		Thoughts* thoughts = world->getComponent<Thoughts>(handle.colonist);
		if (thoughts == nullptr) {
			return false;
		}
		Thought* thought = findThought(*thoughts, handle.thought);
		if (thought == nullptr || !isHeld(*thought)) {
			return false;
		}
		endHeld(handle.colonist, *thoughts, *thought, world->getSystem<TimeSystem>().simulationSeconds());
		return true;
	}

	bool ThoughtSystem::endByCause(EntityID colonist, ThoughtEventTypeId eventType, const ThoughtSubject& subject) {
		Thoughts* thoughts = world->getComponent<Thoughts>(colonist);
		if (thoughts == nullptr) {
			return false;
		}
		const double now = world->getSystem<TimeSystem>().simulationSeconds();
		Thought*	 thought = findHeld(*thoughts, eventType, subject, now);
		if (thought == nullptr) {
			return false;
		}
		endHeld(colonist, *thoughts, *thought, now);
		return true;
	}

	std::size_t ThoughtSystem::endEveryHeld(EntityID colonist, ThoughtEventTypeId eventType) {
		std::size_t ended = 0;
		const double now = world->getSystem<TimeSystem>().simulationSeconds();
		// Ending one may run observers and its <ends> thought, which can change the record, so it is searched again each time.
		for (;;) {
			Thoughts* thoughts = world->getComponent<Thoughts>(colonist);
			if (thoughts == nullptr) {
				return ended;
			}
			const auto held = std::ranges::find_if(thoughts->heldIds, [&](ThoughtId id) { return findThought(*thoughts, id)->eventType == eventType; });
			if (held == thoughts->heldIds.end()) {
				return ended;
			}
			endHeld(colonist, *thoughts, *findThought(*thoughts, *held), now);
			++ended;
		}
	}

	void ThoughtSystem::addArrivedObserver(ThoughtArrivedObserver observer) {
		arrivedObservers.push_back(std::move(observer));
	}

	void ThoughtSystem::addEndedObserver(ThoughtEndedObserver observer) {
		endedObservers.push_back(std::move(observer));
	}

	void ThoughtSystem::endHeld(EntityID colonist, Thoughts& thoughts, Thought& thought, double endedAt) {
		thought.endedAt = endedAt;
		thoughts.heldIds.erase(std::find(thoughts.heldIds.begin(), thoughts.heldIds.end(), thought.id));
		++thoughts.revision;
		const Thought ended = thought;
		for (size_t index = 0, count = endedObservers.size(); index < count; ++index) {
			endedObservers[index](colonist, ended);
		}
		const std::optional<ThoughtEventTypeId> endsWith = thoughtTypes.type(ended.eventType).ends;
		if (endsWith.has_value() && world->isAlive(colonist)) {
			create({.colonist = colonist, .eventType = *endsWith, .subject = ended.subject});
		}
	}

} // namespace ecs
