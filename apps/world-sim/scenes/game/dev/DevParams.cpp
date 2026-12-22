#include "scenes/game/dev/DevParams.h"

#include <algorithm>
#include <cassert>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <sstream>

namespace world_sim {

	namespace {

		bool isFlagText(std::string_view value) { return devFlag(value) || value == "0" || value == "off" || value == "false" || value == "no"; }

		bool isId(const std::string& text) {
			if (text.empty() || text.find_first_not_of("0123456789") != std::string::npos) {
				return false;
			}
			errno = 0;
			std::strtoull(text.c_str(), nullptr, 10);
			return errno != ERANGE;
		}

		bool isWholeNumberWithin(const std::string& text, double least, double most) {
			if (!isId(text)) {
				return false;
			}
			const auto value = static_cast<double>(std::strtoull(text.c_str(), nullptr, 10));
			return value >= least && value <= most;
		}

		bool isNumberWithin(const std::string& text, double least, double most) {
			char*		 end = nullptr;
			const double value = std::strtod(text.c_str(), &end);
			return !text.empty() && end == text.c_str() + text.size() && std::isfinite(value) && value >= least && value <= most;
		}

		// What the value was to be, when `text` is not one; empty when it is.
		std::string expected(const DevParam& declared, const std::string& text) {
			std::ostringstream range;
			range << std::setprecision(std::numeric_limits<double>::digits10);
			switch (declared.kind) {
				case DevParam::Kind::Text:
					return {};
				case DevParam::Kind::Flag:
					return isFlagText(text) ? "" : "1 or 0 (on/off, true/false, yes/no)";
				case DevParam::Kind::Id:
					return isId(text) ? "" : "an id";
				case DevParam::Kind::Whole:
					if (isWholeNumberWithin(text, declared.least, declared.most)) {
						return {};
					}
					range << "a whole number from " << declared.least << " to " << declared.most;
					return range.str();
				case DevParam::Kind::Number:
					if (isNumberWithin(text, declared.least, declared.most)) {
						return {};
					}
					range << "a number";
					if (declared.most < DevParam::kNoLimit) {
						range << " from " << declared.least << " to " << declared.most;
					} else if (declared.least > -DevParam::kNoLimit) {
						range << ", " << declared.least << " or more";
					}
					return range.str();
			}
			return {};
		}

		// Read by the asserts alone.
		[[maybe_unused]] bool declares(std::span<const DevParam> declared, std::string_view key) {
			return std::ranges::find(declared, key, &DevParam::name) != declared.end();
		}

	} // namespace

	bool devFlag(std::string_view value) { return value == "1" || value == "on" || value == "true" || value == "yes"; }

	std::string
	devParamRefusal(const std::string& verb, std::span<const DevParam> declared, const std::map<std::string, std::string>& params) {
		for (const auto& [name, value] : params) {
			const auto found = std::ranges::find(declared, std::string_view(name), &DevParam::name);
			if (found == declared.end()) {
				std::string known;
				for (const DevParam& each : declared) {
					known += (known.empty() ? "" : ", ") + std::string(each.name);
				}
				return verb + ": unknown parameter '" + name + "' (" + (known.empty() ? "it takes none" : "it takes " + known) + ")";
			}
			if (const std::string wanted = expected(*found, value); !wanted.empty()) {
				return verb + ": " + name + "='" + value + "' is not " + wanted;
			}
		}
		for (const DevParam& each : declared) {
			if (each.isRequired && !params.contains(std::string(each.name))) {
				return verb + ": missing " + std::string(each.name) + "=";
			}
		}
		return {};
	}

	std::string param(const DevCall& call, const std::string& key, const std::string& fallback) {
		assert(declares(call.declared, key) && "a dev verb reads a parameter it does not declare");
		const auto found = call.params.find(key);
		return found != call.params.end() ? found->second : fallback;
	}

	bool hasParam(const DevCall& call, const std::string& key) {
		assert(declares(call.declared, key) && "a dev verb reads a parameter it does not declare");
		return call.params.contains(key);
	}

} // namespace world_sim
