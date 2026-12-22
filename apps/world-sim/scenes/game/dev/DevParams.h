#pragma once

// What a dev verb (/api/dev/<verb>) takes, declared where the verb is registered (DevCommandHandler::registerWith) and
// checked before it runs: a parameter it does not know, a required one left out, and a value of the wrong kind or out
// of its range each answer a 400 naming it, so no verb runs on a request it would have half read. The verb reads its
// parameters through the same declaration, so one it reads and does not declare asserts. What a value means (a def, an
// entity, a coordinate) is the verb's own to refuse.

#include <cstdint>
#include <limits>
#include <map>
#include <span>
#include <string>
#include <string_view>

namespace world_sim {

	struct DevParam {
		enum class Kind : std::uint8_t {
			Text,	// the verb reads it, and refuses what it can't
			Flag,	// devFlag's words
			Id,		// a whole number, 0 or more: an entity or construction id
			Whole,	// a whole number from least to most
			Number, // a finite number from least to most
		};

		/// The most a count may be unless its verb says less, so that no request loops the game for ever or wraps.
		static constexpr double kMostWhole = 1'000'000.0;
		static constexpr double kNoLimit = std::numeric_limits<double>::max();

		std::string_view name;
		Kind			 kind = Kind::Text;
		double			 least = -kNoLimit;
		double			 most = kNoLimit;
		bool			 isRequired = false;

		static constexpr DevParam text(std::string_view name) { return {.name = name}; }
		static constexpr DevParam flag(std::string_view name) { return {.name = name, .kind = Kind::Flag}; }
		static constexpr DevParam id(std::string_view name) { return {.name = name, .kind = Kind::Id}; }
		static constexpr DevParam whole(std::string_view name, double least = 0.0, double most = kMostWhole) {
			return {.name = name, .kind = Kind::Whole, .least = least, .most = most};
		}
		static constexpr DevParam number(std::string_view name, double least = -kNoLimit, double most = kNoLimit) {
			return {.name = name, .kind = Kind::Number, .least = least, .most = most};
		}
		[[nodiscard]] constexpr DevParam required() const {
			DevParam copy = *this;
			copy.isRequired = true;
			return copy;
		}
	};

	/// The message of the 400, led by the verb; empty when `params` is a request the verb reads.
	std::string
	devParamRefusal(const std::string& verb, std::span<const DevParam> declared, const std::map<std::string, std::string>& params);

	/// A request the verb's declaration has accepted, as the verb is given it.
	struct DevCall {
		const std::string&						  name;
		const std::map<std::string, std::string>& params;
		std::span<const DevParam>				  declared;
	};

	/// The text given for `key`, or `fallback` when it was left out. Asserts that the verb declares `key`.
	std::string param(const DevCall& call, const std::string& key, const std::string& fallback = "");
	/// Whether `key` was given. Asserts that the verb declares it.
	bool hasParam(const DevCall& call, const std::string& key);

	/// Whether a yes-or-no parameter's text says yes (1, on, true, yes); the others it may say are 0, off, false, no.
	bool devFlag(std::string_view value);

} // namespace world_sim
