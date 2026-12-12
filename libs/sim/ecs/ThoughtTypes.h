#pragma once

// The thought types and feelings, built from data with their conditions parsed, which ThoughtSystem
// creates thoughts from. See /docs/design/game-systems/colonists/thoughts.md.

#include "NeedLevels.h"
#include "ThoughtPruning.h"
#include "components/Mood.h"
#include "components/Thoughts.h"

#include <conditions/Condition.h>

#include <assets/AssetDefinition.h>
#include <assets/Entries.h>
#include <assets/ThoughtConfig.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace conditions {
	class ConditionVocabulary;
}

namespace ecs {

	class World;

	struct FeelingDefinition {
		std::string name;
		std::string label;
	};

	/// One feeling a thought type can produce. `whileCondition` and `cause`, what the log calls the condition
	/// ("soaked"), are set when the mood effect lasts while it holds.
	struct ThoughtFeeling {
		FeelingId							 feeling = 0;
		std::optional<conditions::Condition> when;
		uint32_t							 specificity = 0;
		std::optional<MoodEffect>			 moodEffect;
		std::optional<conditions::Condition> whileCondition;
		std::string							 cause;
	};

	struct ThoughtLine {
		std::string							 text;
		std::optional<FeelingId>			 feeling;
		std::optional<conditions::Condition> when;
		uint32_t							 specificity = 0;
		/// The text names the subject with {subject}.
		bool namesSubject = false;
	};

	using ThoughtTrigger = assets::ThoughtTrigger;

	/// Which things an action source or a first sight counts: any, only an action about no thing, or only
	/// a kind of thing with a capability.
	enum class ThingFilter : uint8_t { Any, Ground, Capability };

	/// A <source>: a change in the sim that creates a thought of type `thought`. A trigger reads only its
	/// own fields.
	struct ThoughtSource {
		ThoughtEventTypeId thought = 0;
		ThoughtTrigger	   trigger = ThoughtTrigger::Idle;
		/// The need a need source watches, set by ThoughtTypes::resolveEntries.
		assets::NeedId need;
		/// The threshold a need crosses: an index into assets::kNeedThresholdNames, highest first.
		std::size_t threshold = 0;
		/// The action entry an action source names, set by ThoughtTypes::resolveEntries.
		assets::EntryHandle<assets::ActionEntry> action;
		ThingFilter				thing = ThingFilter::Any;
		assets::CapabilityType	capability{};
		bool					first = false;
		/// The lowest quality tier of `capability` that counts; nothing for any.
		std::optional<assets::QualityTier> qualityAtLeast;
		double					rollEverySimulationSeconds = 0.0;
		float					chance = 0.0F;
	};

	/// Feelings and lines are kept most specific first, file order within the same specificity.
	struct ThoughtType {
		std::string						  name;
		std::string						  label;
		ThoughtImportance				  importance = ThoughtImportance::Normal;
		bool							  stacks = false;
		std::vector<ThoughtFeeling>		  feelings;
		std::vector<ThoughtLine>		  lines;
		std::optional<ThoughtEventTypeId> ends;
	};

	/// The number of terms a condition names; a feeling or line with more is more specific. None is 0.
	[[nodiscard]] uint32_t specificityOf(const std::optional<conditions::Condition>& condition);

	class ThoughtTypes {
	  public:
		/// Conditions are parsed with `vocabulary`, which must be frozen and outlive these types.
		explicit ThoughtTypes(const conditions::ConditionVocabulary& vocabulary);

		/// Replaces everything with `config`. Returns every error: an unknown feeling, a type with no
		/// feeling, a line limited to a feeling its type cannot produce, a condition that does not parse
		/// (with its position), an <ends> naming no type or making a cycle, a line longer than the tuning
		/// allows. Nothing is kept when there are errors. The sources' needs and actions are entries of the behavior
		/// library, which resolveEntries resolves once both have loaded.
		std::vector<std::string> load(const assets::ThoughtConfig& config);

		/// Resolve each need source's need, by its need id, and each action source's action, by its action entry id, in
		/// `entries`. Returns one error for each that names no need a behavior or creature brings, names no action, or
		/// names an action group.
		std::vector<std::string> resolveEntries(const assets::EntryLibrary& entries);

		[[nodiscard]] std::optional<ThoughtEventTypeId>		 findType(std::string_view name) const;
		[[nodiscard]] std::optional<FeelingId>				 findFeeling(std::string_view name) const;
		[[nodiscard]] const ThoughtType&					 type(ThoughtEventTypeId id) const { return types[id]; }
		[[nodiscard]] const FeelingDefinition&				 feeling(FeelingId id) const { return feelings[id]; }
		[[nodiscard]] std::size_t							 typeCount() const { return types.size(); }
		/// Every type's sources, in type order and then file order.
		[[nodiscard]] const std::vector<ThoughtSource>&		 sources() const { return thoughtSources; }
		[[nodiscard]] std::size_t							 maxSubjectNameLength() const { return subjectNameLength; }
		[[nodiscard]] double								 whileCheckSimulationSeconds() const { return whileCheckSeconds; }
		[[nodiscard]] const ThoughtKeeping&					 keeping() const { return thoughtKeeping; }
		[[nodiscard]] const conditions::ConditionVocabulary& vocabulary() const { return conditionVocabulary; }
		/// The need sources' needs, by the library resolveEntries read, in each colonist's need list.
		[[nodiscard]] const NeedSlots& needSlots() const { return sourceNeedSlots; }

	  private:
		/// A source's need or action as written, and where, until resolveEntries resolves it.
		struct EntryName {
			std::size_t source = 0;
			std::string written;
			std::string place;
		};

		const conditions::ConditionVocabulary&				conditionVocabulary;
		std::vector<EntryName>								needNames;
		NeedSlots											sourceNeedSlots;
		std::vector<EntryName>								actionNames;
		std::vector<FeelingDefinition>						feelings;
		std::vector<ThoughtType>							types;
		std::vector<ThoughtSource>							thoughtSources;
		std::unordered_map<std::string, FeelingId>			feelingsByName;
		std::unordered_map<std::string, ThoughtEventTypeId> typesByName;
		double												whileCheckSeconds = 0.0;
		std::size_t											subjectNameLength = 0;
		ThoughtKeeping										thoughtKeeping;
	};

	/// The name a line gives the subject: a colonist's own name, or another entity's or a kind's asset label
	/// (its definition name when it has no label). None for a place, nothing, an entity that is gone or has
	/// neither, a synthetic kind, or a colonist with an empty name, who is never named by his definition.
	[[nodiscard]] std::optional<std::string> thoughtSubjectName(const World& world, const ThoughtSubject& subject);

	/// The first `maxCharacters` UTF-8 characters of `name` with trailing spaces dropped; the whole name when
	/// it fits.
	[[nodiscard]] std::string shortenSubjectName(std::string_view name, std::size_t maxCharacters);

	/// The thought's line with {subject} filled in by the name the thought was given, shortened to the
	/// tuning's maxSubjectNameLength; empty when it has no line.
	[[nodiscard]] std::string renderThoughtLine(const ThoughtTypes& types, const Thoughts& thoughts, const Thought& thought);

	/// The thought's label with {subject} filled in as a line's is ("Got an earful from Bob"), "someone" for a subject
	/// with no name.
	[[nodiscard]] std::string renderThoughtLabel(const ThoughtTypes& types, const Thoughts& thoughts, const Thought& thought);

	/// A thought type's label read with no thought behind it (a list of the types): {subject} as "someone".
	[[nodiscard]] std::string thoughtTypeLabel(const ThoughtType& type);

	/// His mood cause by its words, as the player reads it: a need by its label ("Hunger"), a thought by its type's label
	/// ("Bottled up"); empty when nothing pulls his mood down.
	[[nodiscard]] std::string moodCauseLabel(const Mood& mood, const NeedsComponent& needs, const Thoughts* thoughts, const ThoughtTypes& types);

} // namespace ecs
