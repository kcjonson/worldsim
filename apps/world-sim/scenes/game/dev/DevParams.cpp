#include "scenes/game/dev/DevParams.h"

#include <ecs/figure/BodyRoll.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <sstream>
#include <vector>

namespace world_sim {

	namespace {

		enum class Kind : std::uint8_t {
			Text,	// the verb reads it, and refuses what it can't
			Flag,	// devFlag's words
			Id,		// a whole number, 0 or more: an entity or construction id
			Whole,	// a whole number, 0 or more
			Count,	// a whole number, 1 or more
			Number, // a finite number from least to most
		};

		struct Param {
			std::string_view name;
			Kind			 kind = Kind::Text;
			bool			 required = false;
			double			 least = -std::numeric_limits<double>::max();
			double			 most = std::numeric_limits<double>::max();
		};

		constexpr bool kRequired = true;

		std::vector<Param> colonistParams() {
			std::vector<Param> params{{"at"},		 {"n", Kind::Count}, {"name"}, {"skin"}, {"hairColor"},
									  {"hairStyle"}, {"beard"},			 {"turn"}};
			for (const ecs::BodyField& field : ecs::kBodyFields) {
				params.push_back({field.id});
			}
			return params;
		}

		const std::map<std::string_view, std::vector<Param>>& verbs() {
			static const std::map<std::string_view, std::vector<Param>> table{
				{"attribute", {{"colonist", Kind::Id, kRequired}, {"attribute", Kind::Text, kRequired}, {"value", Kind::Text, kRequired}}},
				{"colonist", colonistParams()},
				{"complete", {{"id", Kind::Id, kRequired}}},
				{"construction", {{"on", Kind::Flag}, {"freebuild", Kind::Flag}}},
				{"craft", {{"recipe"}, {"n", Kind::Count}, {"at"}}},
				{"episode", {{"colonist", Kind::Id, kRequired}, {"behavior", Kind::Text, kRequired}, {"target", Kind::Id}}},
				{"flora", {{"rect"}, {"age"}, {"near"}, {"def"}}},
				{"foundation", {{"pts"}, {"material"}, {"built", Kind::Flag}}},
				{"foundation-modify", {{"id"}, {"pts"}, {"subtract"}}},
				{"freebuild", {{"on", Kind::Flag}, {"freebuild", Kind::Flag}}},
				{"give", {{"material"}, {"n", Kind::Count}, {"where"}, {"at"}, {"slot"}}},
				{"ground", {{"pts"}}},
				{"kill", {{"colonist", Kind::Id, kRequired}}},
				{"leave-colony", {{"colonist", Kind::Id, kRequired}}},
				{"mark", {{"kind"}, {"at"}, {"box"}, {"clear", Kind::Flag}}},
				{"mood", {{"colonist", Kind::Id, kRequired}, {"value", Kind::Text, kRequired}}},
				{"need", {{"colonist", Kind::Id, kRequired}, {"need", Kind::Text, kRequired}, {"value", Kind::Number, false, 0.0, 100.0}}},
				{"opening",
				 {{"seg", Kind::Id}, {"pt"}, {"type"}, {"t", Kind::Number, false, 0.0, 1.0}, {"thickness"}, {"built", Kind::Flag}}},
				{"order", {{"colonist", Kind::Id, kRequired}, {"order", Kind::Text, kRequired}, {"at"}}},
				{"package", {{"def", Kind::Text, kRequired}, {"at"}, {"target"}, {"turn"}}},
				{"place", {{"def", Kind::Text, kRequired}}},
				{"posture", {{"colonist", Kind::Id, kRequired}, {"posture", Kind::Text, kRequired}}},
				{"reveal", {{"on", Kind::Flag}}},
				{"select", {{"colonist", Kind::Id}, {"at"}, {"entity", Kind::Id}}},
				{"sight", {{"name"}, {"value"}, {"reset", Kind::Flag}}},
				{"spawn", {{"def"}, {"at"}, {"n", Kind::Count}, {"scatter", Kind::Number, false, 0.0}, {"turn"}}},
				{"storage",
				 {{"at"}, {"item"}, {"category"}, {"priority"}, {"min", Kind::Whole}, {"max", Kind::Whole}}},
				{"teleport", {{"colonist", Kind::Id, kRequired}, {"to"}}},
				{"test-base", {{"at"}, {"buildings"}, {"colonists"}}},
				{"thought", {{"colonist", Kind::Id, kRequired}, {"type", Kind::Text, kRequired}, {"subject", Kind::Id}}},
				{"time", {{"speed", Kind::Whole}, {"set"}, {"skip"}}},
				{"tunable", {{"name"}, {"value"}, {"reset"}}},
				{"view-config", {}},
				{"visibility", {{"x", Kind::Number}, {"y", Kind::Number}}},
				{"wall-view", {{"view"}}},
				{"walls",
				 {{"pts"},
				  {"material"},
				  {"thickness"},
				  {"host", Kind::Id},
				  {"built", Kind::Flag},
				  {"close", Kind::Flag}}},
				{"wear", {{"colonist", Kind::Id, kRequired}, {"outfit", Kind::Text, kRequired}}},
				{"work", {{"id", Kind::Id, kRequired}, {"done", Kind::Text, kRequired}, {"down"}}},
			};
			return table;
		}

		bool isFlagText(std::string_view value) { return devFlag(value) || value == "0" || value == "off" || value == "false" || value == "no"; }

		bool isWholeNumber(const std::string& text, unsigned long long least) {
			if (text.empty() || text.find_first_not_of("0123456789") != std::string::npos) {
				return false;
			}
			errno = 0;
			const unsigned long long value = std::strtoull(text.c_str(), nullptr, 10);
			return errno != ERANGE && value >= least;
		}

		bool isNumberWithin(const std::string& text, double least, double most) {
			char*		 end = nullptr;
			const double value = std::strtod(text.c_str(), &end);
			return !text.empty() && end == text.c_str() + text.size() && std::isfinite(value) && value >= least && value <= most;
		}

		// What the value was to be, when `text` is not one; empty when it is.
		std::string expected(const Param& param, const std::string& text) {
			switch (param.kind) {
				case Kind::Text:
					return {};
				case Kind::Flag:
					return isFlagText(text) ? "" : "1 or 0 (on/off, true/false, yes/no)";
				case Kind::Id:
					return isWholeNumber(text, 0) ? "" : "an id";
				case Kind::Whole:
					return isWholeNumber(text, 0) ? "" : "a whole number, 0 or more";
				case Kind::Count:
					return isWholeNumber(text, 1) ? "" : "a whole number, 1 or more";
				case Kind::Number: {
					if (isNumberWithin(text, param.least, param.most)) {
						return {};
					}
					std::ostringstream range;
					range << "a number";
					if (param.most < std::numeric_limits<double>::max()) {
						range << " from " << param.least << " to " << param.most;
					} else if (param.least > -std::numeric_limits<double>::max()) {
						range << ", " << param.least << " or more";
					}
					return range.str();
				}
			}
			return {};
		}

	} // namespace

	bool devFlag(std::string_view value) { return value == "1" || value == "on" || value == "true" || value == "yes"; }

	std::string devParamRefusal(const std::string& verb, const std::map<std::string, std::string>& params) {
		const auto found = verbs().find(verb);
		if (found == verbs().end()) {
			return verb + ": the verb declares no parameters (DevParams.cpp)";
		}
		const std::vector<Param>& takes = found->second;
		for (const auto& [name, value] : params) {
			const auto param = std::ranges::find(takes, std::string_view(name), &Param::name);
			if (param == takes.end()) {
				std::string known;
				for (const Param& each : takes) {
					known += (known.empty() ? "" : ", ") + std::string(each.name);
				}
				return verb + ": unknown parameter '" + name + "' (" + (known.empty() ? "it takes none" : "it takes " + known) + ")";
			}
			if (const std::string wanted = expected(*param, value); !wanted.empty()) {
				return verb + ": " + name + "='" + value + "' is not " + wanted;
			}
		}
		for (const Param& param : takes) {
			if (param.required && !params.contains(std::string(param.name))) {
				return verb + ": missing " + std::string(param.name) + "=";
			}
		}
		return {};
	}

} // namespace world_sim
