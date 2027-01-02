#include "RecordedGame.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <map>
#include <system_error>

namespace world_sim {

	namespace {

		constexpr std::string_view kReserved = " %=\r\n\t";
		constexpr int			   kHexadecimal = 16;
		// The first ones had none, and gave an order's time in seconds.
		constexpr std::string_view kVersion = "2";

		std::string escaped(std::string_view text) {
			constexpr std::string_view kDigits = "0123456789ABCDEF";
			std::string				   out;
			for (const char letter : text) {
				if (kReserved.find(letter) == std::string_view::npos) {
					out += letter;
				} else {
					const auto code = static_cast<unsigned char>(letter);
					out += '%';
					out += kDigits[code / kHexadecimal];
					out += kDigits[code % kHexadecimal];
				}
			}
			return out;
		}

		std::string unescaped(std::string_view text) {
			std::string out;
			for (std::size_t index = 0; index < text.size(); ++index) {
				int code = 0;
				if (text[index] == '%' && index + 2 < text.size() &&
					std::from_chars(text.data() + index + 1, text.data() + index + 3, code, kHexadecimal).ec == std::errc{}) {
					out += static_cast<char>(code);
					index += 2;
				} else {
					out += text[index];
				}
			}
			return out;
		}

		template <typename Number>
		std::optional<Number> parsed(std::string_view text) {
			Number	   number{};
			const auto result = std::from_chars(text.data(), text.data() + text.size(), number);
			if (text.empty() || result.ec != std::errc{} || result.ptr != text.data() + text.size()) {
				return std::nullopt;
			}
			return number;
		}

		std::string textOf(const RecordedLine& line) {
			std::string out = line.verb;
			for (const auto& [name, value] : line.values) {
				out += ' ' + name + '=' + escaped(value);
			}
			return out + '\n';
		}

		RecordedLine readLine(const std::vector<std::string_view>& words, std::size_t from) {
			RecordedLine line{.verb = std::string(words[from]), .values = {}};
			for (std::size_t index = from + 1; index < words.size(); ++index) {
				const std::size_t equals = words[index].find('=');
				if (equals != std::string_view::npos) {
					line.values.emplace_back(words[index].substr(0, equals), unescaped(words[index].substr(equals + 1)));
				}
			}
			return line;
		}

		std::optional<PartyMember> readMember(const RecordedLine& line) {
			PartyMember member;
			member.name = line.value("name");
			for (const std::string_view skill : splitValue(line.value("skills"), ';')) {
				const std::size_t colon = skill.rfind(':');
				const auto		  level = colon != std::string_view::npos ? readNumber(skill.substr(colon + 1)) : std::nullopt;
				if (!level) {
					return std::nullopt;
				}
				member.skills.emplace(skill.substr(0, colon), static_cast<float>(*level));
			}
			return member;
		}

	} // namespace

	std::string_view RecordedLine::value(std::string_view name) const {
		const auto found = std::ranges::find(values, name, [](const auto& held) -> std::string_view { return held.first; });
		return found != values.end() ? std::string_view(found->second) : std::string_view();
	}

	std::string numberValue(double number) {
		std::array<char, 32> digits{};
		const auto			 result = std::to_chars(digits.data(), digits.data() + digits.size(), number);
		return {digits.data(), result.ptr};
	}

	std::string pointValue(const world::WorldPoint& point) {
		const geometry::globe::Place place = point.place();
		return std::to_string(place.x) + ',' + std::to_string(place.y) + ',' + std::to_string(place.z);
	}

	std::string animalValue(const ecs::AnimalKey& animal) {
		return world::chunkText(animal.chunk) + ',' + std::to_string(animal.group) + ',' + std::to_string(animal.number);
	}

	std::vector<std::string_view> splitValue(std::string_view text, char separator) {
		std::vector<std::string_view> parts;
		while (!text.empty()) {
			const std::size_t end = std::min(text.find(separator), text.size());
			parts.push_back(text.substr(0, end));
			text.remove_prefix(std::min(end + 1, text.size()));
		}
		return parts;
	}

	std::optional<double> readNumber(std::string_view text) {
		return parsed<double>(text);
	}

	std::optional<world::WorldPoint> readPoint(std::string_view text) {
		const std::vector<std::string_view> parts = splitValue(text, ',');
		if (parts.size() != 3) {
			return std::nullopt;
		}
		const auto x = parsed<std::int64_t>(parts[0]);
		const auto y = parsed<std::int64_t>(parts[1]);
		const auto z = parsed<std::int64_t>(parts[2]);
		if (!x || !y || !z) {
			return std::nullopt;
		}
		return world::WorldPoint(geometry::globe::Place(*x, *y, *z));
	}

	std::optional<ecs::AnimalKey> readAnimal(std::string_view text) {
		const std::vector<std::string_view> parts = splitValue(text, ',');
		if (parts.size() != 4) {
			return std::nullopt;
		}
		const auto band = parsed<std::int32_t>(parts[0]);
		const auto chunk = parsed<std::int32_t>(parts[1]);
		const auto group = parsed<std::uint32_t>(parts[2]);
		const auto number = parsed<std::uint32_t>(parts[3]);
		if (!band || !chunk || !group || !number) {
			return std::nullopt;
		}
		return ecs::AnimalKey({.band = *band, .number = *chunk}, *group, *number);
	}

	std::string ringValue(const geometry::Ring& ring) {
		std::string text;
		for (const geometry::Vec2i64& corner : ring) {
			text += (text.empty() ? "" : ";") + std::to_string(corner.x) + ',' + std::to_string(corner.y);
		}
		return text;
	}

	std::optional<geometry::Ring> readRing(std::string_view text) {
		geometry::Ring ring;
		for (const std::string_view corner : splitValue(text, ';')) {
			const std::vector<std::string_view> parts = splitValue(corner, ',');
			const auto							x = parts.size() == 2 ? parsed<std::int64_t>(parts[0]) : std::nullopt;
			const auto							y = parts.size() == 2 ? parsed<std::int64_t>(parts[1]) : std::nullopt;
			if (!x || !y) {
				return std::nullopt;
			}
			ring.push_back({*x, *y});
		}
		return ring;
	}

	std::string textOf(const RecordedStart& start) {
		std::string out = textOf(RecordedLine{
			.verb = "game",
			.values =
				{
					{"version", std::string(kVersion)},
					{"sessionSeed", std::to_string(start.sessionSeed)},
					{"worldSeed", std::to_string(start.worldSeed)},
					{"drop", pointValue(start.drop)},
					{"orbitFraction", numberValue(start.clockStart.planetTimeOrigin.startOrbitFraction)},
					{"planetSeconds", numberValue(start.clockStart.planetTimeOrigin.secondsSinceStart)},
					{"clockSeconds", numberValue(start.clockStart.clockSecondsAtStart)},
				}
		});
		for (const PartyMember& member : start.party) {
			std::string skills;
			for (const auto& [skill, level] : std::map(member.skills.begin(), member.skills.end())) {
				skills += (skills.empty() ? "" : ";") + skill + ':' + numberValue(static_cast<double>(level));
			}
			out += textOf(RecordedLine{.verb = "member", .values = {{"name", member.name}, {"skills", skills}}});
		}
		return out;
	}

	std::string textOf(const RecordedOrder& order) {
		return std::to_string(order.updates) + ' ' + textOf(order.line);
	}

	RecordingRead readRecording(std::istream& from) {
		RecordedGame game;
		bool		 started = false;
		std::string	 text;
		for (std::size_t number = 1; std::getline(from, text); ++number) {
			if (!text.empty() && text.back() == '\r') {
				text.pop_back();
			}
			const std::vector<std::string_view> words = splitValue(text, ' ');
			if (words.empty()) {
				continue;
			}
			const std::string where = "line " + std::to_string(number) + ": ";
			if (words[0] == "game") {
				const RecordedLine line = readLine(words, 0);
				if (line.value("version") != kVersion) {
					return {.game = std::nullopt, .problem = where + "another version of the game recorded it, in a form this one can't play"};
				}
				const auto		   sessionSeed = parsed<std::uint64_t>(line.value("sessionSeed"));
				const auto		   worldSeed = parsed<std::uint64_t>(line.value("worldSeed"));
				const auto		   drop = readPoint(line.value("drop"));
				const auto		   orbitFraction = readNumber(line.value("orbitFraction"));
				const auto		   planetSeconds = readNumber(line.value("planetSeconds"));
				const auto		   clockSeconds = readNumber(line.value("clockSeconds"));
				if (!sessionSeed || !worldSeed || !drop || !orbitFraction || !planetSeconds || !clockSeconds) {
					return {.game = std::nullopt, .problem = where + "the game's start is incomplete"};
				}
				game.start.sessionSeed = *sessionSeed;
				game.start.worldSeed = *worldSeed;
				game.start.drop = *drop;
				game.start.clockStart = {
					.planetTimeOrigin = {.startOrbitFraction = *orbitFraction, .secondsSinceStart = *planetSeconds},
					.clockSecondsAtStart = *clockSeconds
				};
				started = true;
			} else if (words[0] == "member") {
				std::optional<PartyMember> member = readMember(readLine(words, 0));
				if (!member) {
					return {.game = std::nullopt, .problem = where + "a member's skills can't be read"};
				}
				game.start.party.push_back(std::move(*member));
			} else {
				const auto updates = parsed<std::uint64_t>(words[0]);
				if (!updates || words.size() < 2) {
					return {.game = std::nullopt, .problem = where + "neither a start nor an order"};
				}
				game.orders.push_back({.updates = *updates, .line = readLine(words, 1)});
			}
		}
		if (!started) {
			return {.game = std::nullopt, .problem = "it has no line that starts a game"};
		}
		return {.game = std::move(game), .problem = {}};
	}

} // namespace world_sim
