#pragma once

// Reading the tables an asset script hands a binding: a key the binding has no field for and a number that is not
// one are Lua errors naming the key, so a typo never passes silently.

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace assets::luatables {

	/// Refuses a key the table's element has no field for, naming it.
	inline void onlyKeys(const sol::table& table, std::initializer_list<std::string_view> allowed, const char* what) {
		for (const auto& [key, value] : table) {
			const std::string name = key.is<std::string>() ? key.as<std::string>() : "(not a name)";
			if (std::find(allowed.begin(), allowed.end(), name) == allowed.end()) {
				throw std::runtime_error(std::string("unknown key '") + name + "' in " + what);
			}
		}
	}

	/// A key's number as a float. Infinity and NaN pass, for the caller to name with what holds them; a finite number
	/// past a float's range is refused here, since narrowing it is undefined.
	inline float field(const sol::table& table, const char* key, std::optional<float> fallback = std::nullopt) {
		const sol::object value = table[key];
		if (value.get_type() == sol::type::lua_nil) {
			if (!fallback.has_value()) {
				throw std::runtime_error(std::string("missing number '") + key + "'");
			}
			return *fallback;
		}
		if (value.get_type() != sol::type::number) {
			throw std::runtime_error(std::string("'") + key + "' is a " + sol::type_name(value.lua_state(), value.get_type()) + ", not a number");
		}
		const double number = value.as<double>();
		if (std::isfinite(number) && std::abs(number) > static_cast<double>(std::numeric_limits<float>::max())) {
			throw std::runtime_error(std::string("'") + key + "' is past the largest number a float holds");
		}
		return static_cast<float>(number);
	}

	inline std::string text(const sol::table& table, const char* key) {
		const sol::optional<std::string> value = table[key];
		return value.value_or("");
	}

} // namespace assets::luatables
