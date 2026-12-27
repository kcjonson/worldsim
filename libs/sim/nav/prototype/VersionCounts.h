#pragma once

#include "Clock.h"
#include "KindMesh.h"
#include "MeshVariant.h"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

// What only a mesh kept in versions has to tell of a play, beside what the bench counts for all.

namespace prototype {

	struct SearchCounts {
		std::int64_t  noWayAskedAgain = 0; // "no way", with something opened since that search began
		std::int64_t  noWayThenFound = 0;  // of those: there was one by then
		std::int64_t  wayClosed = 0;	   // found, and no longer open on the newest version
		std::int64_t  closedAtCap = 0;	   // handed out all the same, having been asked again as often as is allowed
		std::int64_t  mayBeLonger = 0;	   // open still, with something opened since that search began
		std::uint32_t mostRestarts = 0;	   // of any one route
	};

	// Of what was asked, and waited because the sparse chunks its ground rests on were more than the budget had room for.
	struct HoldCounts {
		std::int64_t steps = 0;		 // in which something waited so
		std::int64_t wallsHeld = 0;	 // asks for walls that waited with such ground, having been gathered with it
		std::int64_t wallsAsked = 0; // while something waited, which were not even gathered. Trees are felled for walls alone.
	};

	// What patches copied, by array. Only where versions are kept for the checks, and nothing of what was there before the play.
	struct CopyCounts {
		std::map<std::string, geometry::globe::CopiedPages> byArray;
		std::int64_t										forkBytes = 0; // the lists of branches
		std::int64_t										allBytes = 0;  // as the patches' own records have it, forks too
		std::int64_t										mostBytes = 0; // of all versions together, at the most

		void add(const geometry::globe::KindMesh& made, const geometry::globe::KindMesh& base, std::int64_t copiedBytes);
	};

	struct VersionCounts {
		SearchCounts		  searches;
		HoldCounts			  holds;
		CopyCounts			  copies;
		std::int64_t		  gaveWay = 0; // patches of sparse chunks that were made again with what couldn't wait
		std::int64_t		  scratchBytes = 0;
		std::vector<WorkTime> freeing; // each turn of the thread that lets go of old versions
	};

	using PutColumn = std::function<void(const std::string& name, const std::string& value)>;

	// The columns of a row for all that, which are there for every variant. `patches` are in the order they landed in.
	void putVersionColumns(const PutColumn& put, const VersionCounts& counts, const std::vector<PatchRecord>& patches);

} // namespace prototype
