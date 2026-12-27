#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

// What a turn of the search did, by kind of work. What each kind costs beside an expansion of the path search is a guess
// (Seam.cpp, JoinedSearch.cpp), and set by holding these against the processor time of the turns.

namespace prototype {

	enum class WorkKind : std::uint8_t {
		Search,	 // the path search, colonists' and animals'
		Flood,	 // JoinedArgs::spendsAsOneMesh
		Leg,	 // to begin one
		Seam,	 // gates and places to turn, made anew
		Solids,	 // edges looked at for a way that keeps clear of them
		Gates,	 // gates taken in by a search
		Entries, // of the search over the gates
		Lookups, // of labels and triangles
		Boxes,	 // looks for gates in one
	};
	inline constexpr std::array<const char*, 9> kWorkKindNames{
		"search", "flood", "leg", "seam", "solids", "gates", "entries", "lookups", "boxes"
	};

	// A unit of work, which is an expansion of the path search, is so many parts.
	inline constexpr std::int64_t kPartsOfWork = 16;

	// All that was done, with what isn't charged for: the part of a flood that is under detailed ground.
	struct WorkTally {
		std::array<std::int64_t, kWorkKindNames.size()> parts{};

		std::int64_t legs = 0;			 // searched for
		std::int64_t straightLegs = 0;	 // not searched for, as something solid is in the straight way over open ground
		std::int64_t legsWithoutRoom = 0; // over detailed ground, found and then turned down (Room.h)
		std::int64_t wholeSeams = 0;	 // times all gates were made anew

		void add(WorkKind kind, std::int64_t more) { parts[static_cast<std::size_t>(kind)] += more; }

		WorkTally& operator+=(const WorkTally& other) {
			for (std::size_t kind = 0; kind < parts.size(); ++kind) {
				parts[kind] += other.parts[kind];
			}
			legs += other.legs;
			straightLegs += other.straightLegs;
			legsWithoutRoom += other.legsWithoutRoom;
			wholeSeams += other.wholeSeams;
			return *this;
		}
	};

} // namespace prototype
