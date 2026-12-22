#pragma once

#include <string>
#include <vector>

namespace conditions {

	class ConditionVocabulary;

	/// hour, the hours since midnight on the planet's clock, the same wherever the colonist is (past 24 on a day
	/// longer than 24 hours), and is_night, night by the sun at the asking colonist's position (ecs::dayPhaseOf),
	/// Unknown for a colonist with no position. Refusals go to `errors`.
	void provideTimeTerms(ConditionVocabulary& vocabulary, std::vector<std::string>& errors);

} // namespace conditions
