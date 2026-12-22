#pragma once

// What each dev verb (/api/dev/<verb>) takes, checked before the verb runs: a parameter it does not know, a required
// one left out, and a value of the wrong kind each answer a 400 naming it, so no verb runs on a request it would have
// half read. What a value means (a def, an entity, a coordinate) is the verb's own to refuse.

#include <map>
#include <string>
#include <string_view>

namespace world_sim {

	/// The message of the 400, led by the verb; empty when the request is one the verb reads. A verb with no table
	/// here is refused, so a new one declares its parameters.
	std::string devParamRefusal(const std::string& verb, const std::map<std::string, std::string>& params);

	/// Whether a yes-or-no parameter's text says yes (1, on, true, yes); the others it may say are 0, off, false, no.
	bool devFlag(std::string_view value);

} // namespace world_sim
