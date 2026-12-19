#include "TimeTerms.h"

#include "ConditionVocabulary.h"

#include <ecs/DayPhase.h>
#include <ecs/World.h>
#include <ecs/components/Location.h>
#include <ecs/systems/TimeSystem.h>

namespace conditions {

	namespace {

		[[nodiscard]] const ecs::Location* positionOf(const TermCall& call) {
			return call.context.world.getComponent<ecs::Location>(call.context.colonist);
		}

	} // namespace

	void provideTimeTerms(ConditionVocabulary& vocabulary, std::vector<std::string>& errors) {
		const auto hourRefused = vocabulary.provide("hour", ValueType::Number, {}, [](const TermCall& call) {
			const ecs::Location* position = positionOf(call);
			if (position == nullptr) {
				return TermValue::unknown();
			}
			const auto* time = call.context.world.tryGetSystem<ecs::TimeSystem>();
			if (time == nullptr) {
				return TermValue::unknown();
			}
			return TermValue::fromNumber(time->localHoursAt(position->point));
		});
		if (hourRefused.has_value()) {
			errors.push_back(*hourRefused);
		}

		const auto nightRefused = vocabulary.provide("is_night", ValueType::Truth, {}, [](const TermCall& call) {
			const ecs::Location* position = positionOf(call);
			if (position == nullptr) {
				return TermValue::unknown();
			}
			const auto* time = call.context.world.tryGetSystem<ecs::TimeSystem>();
			if (time == nullptr) {
				return TermValue::unknown();
			}
			const ecs::DayPhase phase = ecs::dayPhaseOf(time->sunAt(position->point), ecs::kCivilTwilightElevationRadians);
			return TermValue::fromTruth(ecs::isNight(phase));
		});
		if (nightRefused.has_value()) {
			errors.push_back(*nightRefused);
		}
	}

} // namespace conditions
