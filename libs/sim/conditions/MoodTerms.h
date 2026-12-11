#pragma once

#include <assets/Entries.h>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace conditions {

	class ConditionVocabulary;

	/// A low-mood behavior of the behavior library: its full id, which a condition names it by, its index there, and the
	/// shifts of a colonist's baseline affinity for it.
	struct NamedBehavior {
		std::string						   id;
		uint32_t						   index = 0;
		std::vector<assets::AffinityShift> shifts;
	};

	/// The terms a colonist's mood and its episodes answer: mood_cause (a need's id or a thought type's id, the names
	/// `needIds` and `thoughtTypeIds` fill its set with), colony_mood (the members' average, from MoodSystem),
	/// time_below(value, hours) (from the roll's record of when mood was last at or above each whole value), and
	/// affinity (his baseline from his attributes and traits with what the roll's tendencies learned) and in_a_row (from
	/// the tendencies), which take the library's low-mood behaviors `lowMoodBehaviors`
	/// by their full ids. Refusals go to `errors`.
	void provideMoodTerms(
		ConditionVocabulary&			   vocabulary,
		std::span<const std::string>	   needIds,
		std::span<const std::string>	   thoughtTypeIds,
		std::span<const NamedBehavior>	   lowMoodBehaviors,
		std::vector<std::string>&		   errors
	);

} // namespace conditions
