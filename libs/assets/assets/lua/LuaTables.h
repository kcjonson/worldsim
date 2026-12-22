#pragma once

// Reading the tables an asset script hands a binding: a key the binding has no field for and a number that is not
// one are Lua errors naming the key, so a typo never passes silently. Every read is raw, and a table with a metatable is
// refused: a metamethod is the script's own code, run from inside the binding.

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace assets::luatables {

	/// The longest text a binding keeps a copy of: a name, a file, a colour.
	constexpr size_t kMostText = 1024;

	/// `value` as a table a binding reads, named `what` when it isn't one.
	inline sol::table plainTable(const sol::object& value, const std::string& what) {
		if (value.get_type() != sol::type::table) {
			throw std::runtime_error(what + " is a " + sol::type_name(value.lua_state(), value.get_type()) + ", not a table");
		}
		value.push();
		const bool hasMetatable = lua_getmetatable(value.lua_state(), -1) != 0;
		lua_pop(value.lua_state(), hasMetatable ? 2 : 1);
		if (hasMetatable) {
			throw std::runtime_error(what + " is a table with a metatable, which isn't read");
		}
		return value.as<sol::table>();
	}

	/// The table under a key; nothing when there is none.
	inline std::optional<sol::table> tableField(const sol::table& table, const char* key) {
		const sol::object value = table.raw_get<sol::object>(key);
		if (value.get_type() == sol::type::lua_nil) {
			return std::nullopt;
		}
		return plainTable(value, std::string("'") + key + "'");
	}

	/// A plain list's length, which a caller checks before it loops over it.
	inline size_t lengthOf(const sol::table& list) {
		list.push();
		const size_t length = lua_rawlen(list.lua_state(), -1);
		lua_pop(list.lua_state(), 1);
		return length;
	}

	/// Refuses anything but a plain table, and a key the table's element has no field for, naming it.
	inline void onlyKeys(const sol::table& table, std::initializer_list<std::string_view> allowed, const char* what) {
		plainTable(table, what);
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
		const sol::object value = table.raw_get<sol::object>(key);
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
		const std::string value = table.raw_get<sol::optional<std::string>>(key).value_or("");
		if (value.size() > kMostText) {
			throw std::runtime_error(std::string("'") + key + "' is longer than " + std::to_string(kMostText) + " characters");
		}
		return value;
	}

} // namespace assets::luatables
