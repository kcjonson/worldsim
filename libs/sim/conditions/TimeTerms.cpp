#include "TimeTerms.h"

#include "ConditionVocabulary.h"

#include <ecs/DayPhase.h>
#include <ecs/EntityPosition.h>
#include <ecs/World.h>
#include <ecs/components/Location.h>
#include <ecs/systems/TimeSystem.h>

namespace conditions {

	namespace {

		[[nodiscard]] const ecs::Location* positionOf(const TermCall& call) {
			return call.context.world.getComponent<ecs::Location>(call.context.colonist);
		}

		[[nodiscard]] world::WorldPosition worldPositionOf(const ecs::Location& location) {
			const glm::vec2 meters = ecs::playFrameMeters(location.point);
			return {meters.x, meters.y};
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
			return TermValue::fromNumber(time->localHoursAt(worldPositionOf(*position)));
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
			const ecs::DayPhase phase = ecs::dayPhaseOf(time->sunAt(worldPositionOf(*position)), ecs::kCivilTwilightElevationRadians);
			return TermValue::fromTruth(ecs::isNight(phase));
		});
		if (nightRefused.has_value()) {
			errors.push_back(*nightRefused);
		}
	}

} // namespace conditions
