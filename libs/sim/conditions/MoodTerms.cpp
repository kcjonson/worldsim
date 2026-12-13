#include "MoodTerms.h"

#include "ConditionVocabulary.h"
#include "SymbolBindings.h"

#include <ecs/World.h>
#include <ecs/components/LowMood.h>
#include <ecs/components/Mood.h>
#include <ecs/components/Needs.h>
#include <ecs/components/Thoughts.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/MoodSystem.h>
#include <ecs/systems/ThoughtSystem.h>
#include <ecs/systems/TimeSystem.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <unordered_map>
#include <utility>

namespace conditions {

	namespace {

		void record(std::vector<std::string>& errors, std::optional<std::string> refused) {
			if (refused.has_value()) {
				errors.push_back(std::move(*refused));
			}
		}

		/// mood_cause: the name of the largest negative contributor to the colonist's mood, a need's id or the thought type
		/// of a held thought; Unknown with nothing negative, or no mood.
		void provideMoodCause(
			ConditionVocabulary& vocabulary, std::span<const std::string> needIds, std::span<const std::string> thoughtTypeIds, std::vector<std::string>& errors
		) {
			std::vector<std::string> names(needIds.begin(), needIds.end());
			names.insert(names.end(), thoughtTypeIds.begin(), thoughtTypeIds.end());
			record(errors, vocabulary.addOwnedSymbols(assets::kMoodCauseSymbols, names));
			auto symbols = std::make_shared<std::unordered_map<std::string, SymbolId>>();
			for (const DeclaredSymbol& symbol : vocabulary.namedSymbols(assets::kMoodCauseSymbols)) {
				symbols->emplace(symbol.name, symbol.id);
			}
			record(errors, vocabulary.provide("mood_cause", ValueType::Symbol, {}, [symbols](const TermCall& call) {
				const ecs::World& world = call.context.world;
				const ecs::Mood*  mood = world.getComponent<ecs::Mood>(call.context.colonist);
				const std::string* name = nullptr;
				if (mood != nullptr && mood->cause.kind == ecs::MoodCauseKind::Need) {
					const auto* needs = world.getComponent<ecs::NeedsComponent>(call.context.colonist);
					name = needs != nullptr && mood->cause.needSlot < needs->all().size() ? &needs->nameOf(mood->cause.needSlot) : nullptr;
				} else if (mood != nullptr && mood->cause.kind == ecs::MoodCauseKind::Thought) {
					const auto*			thoughts = world.getComponent<ecs::Thoughts>(call.context.colonist);
					const auto*			system = world.tryGetSystem<ecs::ThoughtSystem>();
					const ecs::Thought* thought = thoughts != nullptr ? ecs::findThought(*thoughts, mood->cause.thought) : nullptr;
					name = thought != nullptr && system != nullptr ? &system->types().type(thought->eventType).name : nullptr;
				}
				const auto found = name != nullptr ? symbols->find(*name) : symbols->end();
				return found != symbols->end() ? TermValue::fromSymbol(found->second) : TermValue::unknown();
			}));
		}

		/// colony_mood: the colony members' average mood, 0 to 100.
		void provideColonyMood(ConditionVocabulary& vocabulary, std::vector<std::string>& errors) {
			record(errors, vocabulary.provide("colony_mood", ValueType::Number, {}, [](const TermCall& call) {
				const auto*				   moods = call.context.world.tryGetSystem<ecs::MoodSystem>();
				const std::optional<float> average = moods != nullptr ? moods->colonyMood() : std::nullopt;
				return average.has_value() ? TermValue::fromNumber(*average) : TermValue::unknown();
			}));
		}

		/// roll_line: the mood under which he may roll for an episode, the tuning's line slid by his personality as the roll
		/// slides it (ecs::episodeShift); Unknown with no mood tuning loaded.
		void provideRollLine(ConditionVocabulary& vocabulary, std::vector<std::string>& errors) {
			record(errors, vocabulary.provide("roll_line", ValueType::Number, {}, [](const TermCall& call) {
				const assets::MoodConfig& config = assets::MoodConfig::Get();
				if (!config.loaded()) {
					return TermValue::unknown();
				}
				const assets::MoodEpisodes& episodes = config.episodes();
				return TermValue::fromNumber(
					static_cast<float>(episodes.roll.below) + ecs::episodeShift(call.context.world, call.context.colonist, episodes.shift)
				);
			}));
		}

		/// time_below(value, hours): mood is under `value` and has not been at or above it for `hours` game hours, as the
		/// roll recorded it each game hour since it first saw him.
		void provideTimeBelow(ConditionVocabulary& vocabulary, std::vector<std::string>& errors) {
			record(errors, vocabulary.provide("time_below", ValueType::Truth, {ValueType::Number, ValueType::Number}, [](const TermCall& call) {
				const ecs::World& world = call.context.world;
				const auto*		  mood = world.getComponent<ecs::Mood>(call.context.colonist);
				const auto*		  tendencies = world.getComponent<ecs::MoodTendencies>(call.context.colonist);
				const auto*		  time = world.tryGetSystem<ecs::TimeSystem>();
				if (mood == nullptr || tendencies == nullptr || time == nullptr) {
					return TermValue::unknown();
				}
				const double value = call.arguments[0].number();
				const double level = std::clamp(std::ceil(value), 0.0, static_cast<double>(ecs::kMoodLevels - 1));
				const double since = time->simulationSeconds() - tendencies->lastAtOrAbove[static_cast<std::size_t>(level)];
				return TermValue::fromTruth(mood->value < value && since >= call.arguments[1].number() * ecs::kSimulationSecondsPerGameHour);
			}));
		}

		/// affinity(behavior): his baseline, worked out from his attributes and traits as it is read, with what his episodes
		/// taught him (none before the roll first sees him). in_a_row(behavior), from his tendencies; Unknown before the roll
		/// first sees him.
		void provideTendencies(ConditionVocabulary& vocabulary, std::span<const NamedBehavior> behaviors, std::vector<std::string>& errors) {
			std::vector<std::string> ids;
			for (const NamedBehavior& behavior : behaviors) {
				ids.push_back(behavior.id);
			}
			record(errors, vocabulary.addOwnedSymbols(assets::kBehaviorSymbols, ids));
			auto named = std::make_shared<std::vector<NamedBehavior>>(behaviors.begin(), behaviors.end());
			auto bindings = std::make_shared<SymbolBindings<std::size_t>>();
			for (const DeclaredSymbol& symbol : vocabulary.namedSymbols(assets::kBehaviorSymbols)) {
				const auto found = std::ranges::find(*named, symbol.name, &NamedBehavior::id);
				if (found != named->end()) {
					bindings->bind(symbol.id, static_cast<std::size_t>(found - named->begin()));
				}
			}
			const auto tendenciesOf = [](const TermCall& call) { return call.context.world.getComponent<ecs::MoodTendencies>(call.context.colonist); };
			record(errors, vocabulary.provide("affinity", ValueType::Number, {ValueType::Symbol}, [named, bindings, tendenciesOf](const TermCall& call) {
				const std::size_t* position = bindings->find(call.arguments[0].symbol());
				if (position == nullptr) {
					return TermValue::unknown();
				}
				// Before he has learned anything of it, his affinity is his baseline, as the roll weighs it.
				const NamedBehavior&		 behavior = (*named)[*position];
				const auto*					 tendencies = tendenciesOf(call);
				const ecs::BehaviorAffinity* held = tendencies != nullptr ? tendencies->affinityFor({behavior.index}) : nullptr;
				const assets::EpisodeAffinity& tuning = assets::MoodConfig::Get().episodes().affinity;
				return TermValue::fromNumber(
					ecs::affinityOf(call.context.world, call.context.colonist, behavior.shifts, held != nullptr ? held->learned : 0.0F, tuning)
				);
			}));
			record(errors, vocabulary.provide("in_a_row", ValueType::Number, {ValueType::Symbol}, [named, bindings, tendenciesOf](const TermCall& call) {
				const std::size_t* position = bindings->find(call.arguments[0].symbol());
				const auto*		   tendencies = tendenciesOf(call);
				if (position == nullptr || tendencies == nullptr) {
					return TermValue::unknown();
				}
				const assets::EntryHandle<assets::BehaviorEntry> behavior{(*named)[*position].index};
				return TermValue::fromNumber(tendencies->lastPicked == behavior ? tendencies->inARow : 0U);
			}));
		}

	} // namespace

	void provideMoodTerms(
		ConditionVocabulary&		   vocabulary,
		std::span<const std::string>   needIds,
		std::span<const std::string>   thoughtTypeIds,
		std::span<const NamedBehavior> lowMoodBehaviors,
		std::vector<std::string>&	   errors
	) {
		provideMoodCause(vocabulary, needIds, thoughtTypeIds, errors);
		provideColonyMood(vocabulary, errors);
		provideTimeBelow(vocabulary, errors);
		provideRollLine(vocabulary, errors);
		provideTendencies(vocabulary, lowMoodBehaviors, errors);
	}

} // namespace conditions
