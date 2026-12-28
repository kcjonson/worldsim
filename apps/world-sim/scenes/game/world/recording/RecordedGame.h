#pragma once

// What a player did in one game, in the order and at the times he did it, and what that game began from: enough to run it
// again without him. A recording is lines of text, `<seconds of play> <verb> name=value ...`, after a header of the same
// kind. OrderRecorder.h writes one and OrderReplay.h gives its orders again.
//
// Nothing in it goes by an entity's id, which another run may give to something else. A colonist is his place among the
// colonists, in the order they came. Anything else is its definition and where it stands, and a wall, a floor, or a field
// is two corners of it.

#include "NewGameSetup.h"

#include <ecs/AnimalKey.h>
#include <polygon/Polygon.h>
#include <world/coordinates/WorldPoint.h>
#include <worldgen/orbit/PlanetClock.h>

#include <cstdint>
#include <istream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace world_sim {

	struct RecordedLine {
		std::string										 verb;
		std::vector<std::pair<std::string, std::string>> values;

		/// Empty when there is none of that name.
		[[nodiscard]] std::string_view value(std::string_view name) const;
	};

	struct RecordedOrder {
		/// How long the game had run, in the seconds its updates were given and not in seconds of play at the chosen speed.
		double		 seconds = 0.0;
		RecordedLine line;
	};

	struct RecordedStart {
		std::uint64_t			 sessionSeed = 0;
		std::uint64_t			 worldSeed = 0; // of the planet it was played on
		world::WorldPoint		 drop;
		worldgen::ClockStart	 clockStart;
		std::vector<PartyMember> party; // names and skills, which are all that reach the ground
	};

	struct RecordedGame {
		RecordedStart			   start;
		std::vector<RecordedOrder> orders;
	};

	/// An order the recorder saw the effect of and has no words for, so a replay goes its own way from there on.
	inline constexpr const char* kUnrecordedVerb = "unrecorded";

	[[nodiscard]] std::string textOf(const RecordedStart& start);
	[[nodiscard]] std::string textOf(const RecordedOrder& order);

	/// The recording, or why it isn't one.
	struct RecordingRead {
		std::optional<RecordedGame> game;
		std::string					problem;
	};
	[[nodiscard]] RecordingRead readRecording(std::istream& from);

	// Values as a line holds them. Each reads back as it was, to the last bit.
	[[nodiscard]] std::string					   pointValue(const world::WorldPoint& point);
	[[nodiscard]] std::string					   numberValue(double number);
	[[nodiscard]] std::string					   animalValue(const ecs::AnimalKey& animal);
	[[nodiscard]] std::optional<world::WorldPoint> readPoint(std::string_view text);
	[[nodiscard]] std::optional<ecs::AnimalKey>	   readAnimal(std::string_view text);
	[[nodiscard]] std::optional<double>			   readNumber(std::string_view text);
	// Whole millimetres in a frame the line gives beside them.
	[[nodiscard]] std::string					ringValue(const geometry::Ring& ring);
	[[nodiscard]] std::optional<geometry::Ring> readRing(std::string_view text);
	[[nodiscard]] std::vector<std::string_view>	   splitValue(std::string_view text, char separator);

} // namespace world_sim
