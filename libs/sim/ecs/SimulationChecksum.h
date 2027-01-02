#pragma once

// A checksum of the simulation's state, one sum for each part of it, so two runs that differ say where they first did.
// The same state gives the same sums whatever order the component pools and hash maps hold it in.
// docs/technical/simulation-threading.md (Checking a game against itself) says what it is for.
//
// Left out, so a difference that begins there shows only in what comes of it:
// - which plants stand, what they still hold, and when they grow back, the outfits and conditions the player
//   has made, and whether the dev tools let building go on for nothing
// - the counters for the next entity, goal, and claim ids
// - what systems keep for themselves from one update to the next (timers, which doors stand open, how far a pass over the movers has
//   come, which owned things wait to be hauled), but for the marks, the jobs held for colonists who are
//   dressing, how far the looks at the ground at the ends of fields' strips have come, how far the look for
//   ways to fields has, and what came of each look for a cutter's own way to a pile
// - what is only drawn, shown, or read by the drawing tools
// - caches, indexes, and version numbers, and the nav mesh, but for the revision of a colonist's thoughts, which their
//   lines are drawn by

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace construction {
	class ConstructionWorld;
}

namespace fields {
	class FieldStore;
	class WorkedGround;
}

namespace ecs {

	class World;

	/// In the order a difference tends to spread, so of the parts that differ in one update the first is nearest the cause.
	enum class ChecksumPart : uint8_t {
		Clock,
		Random, // the session's seed and the number of updates, which every draw is made from (EntityDraws.h)
		Routes, // what each mover is walking to and along, what he has no way to, and how far the look for that is
		Positions,
		Memories,	 // of places and things, and what is known at all
		People,		 // skills, attributes, traits, the work they have done, and who is of the colony
		Needs,		 // needs, mood, thoughts, and low-mood episodes
		Tasks,		 // tasks, their chains, the actions running, and what each has chosen to wear
		Inventories, // what is carried, stored, and lying about, and whose it is
		Goals,		 // goals, claims, marks, the work done on crafts and part-cut plants, and what the player set that makes them
		Construction,
		Fields, // as they are drawn, how much is known of the ground at their strips' ends, and what has been sown and how it grows
		Ground, // what has been worked, and for what
	};
	inline constexpr std::size_t kChecksumParts = static_cast<std::size_t>(ChecksumPart::Ground) + 1;

	[[nodiscard]] const char* checksumPartName(ChecksumPart part);

	struct SimulationChecksum {
		std::array<uint64_t, kChecksumParts> parts{};

		[[nodiscard]] uint64_t	of(ChecksumPart part) const { return parts[static_cast<std::size_t>(part)]; }
		[[nodiscard]] uint64_t& of(ChecksumPart part) { return parts[static_cast<std::size_t>(part)]; }

		[[nodiscard]] std::vector<ChecksumPart> partsUnlike(const SimulationChecksum& other) const;

		bool operator==(const SimulationChecksum&) const = default;
	};

	/// The state as it stands between two updates. All but `world` may be null for a world with none. The goals are the
	/// process's (GoalTaskRegistry), so only one world's sum means anything at a time.
	[[nodiscard]] SimulationChecksum checksumOf(
		const World&						   world,
		const construction::ConstructionWorld* construction,
		const fields::FieldStore*			   fields,
		const fields::WorkedGround*			   worked
	);

} // namespace ecs
