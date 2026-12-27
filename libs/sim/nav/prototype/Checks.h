#pragma once

#include "MeshVariant.h"

#include <string>
#include <vector>

// What has to be true of every variant, however fast it is. None of it is timed.

namespace prototype {

	struct CheckResult {
		std::string name;
		bool		isPassed = false;
		std::string detail;
	};

	// Every route of a play answered with all that was asked for in the mesh, tick by tick: what a mesh nobody waits for would
	// say. In the order they were asked.
	std::vector<RouteReply> settledAnswers(const VariantEntry& entry, const CountryMap& map, const Play& play);

	// With everything finished at every tick:
	// 1. While chunks are active, and again when all have gone, the mesh is what one made fresh of the same things is, and its
	//    widths, doors, and labels are what its triangles now give.
	// 2. When all have gone, it is what the game's own mesh of the detailed ground alone is, put together here from the
	//    recorded country, and colonists' ways are as long as on that one.
	// 3. Every colonist's answer is what it is with no sparse ground, and every animal's what it is with one kind of ground. Where
	//    they differ, the better of a search from the start and one from the goal counts for each mesh. The game's own search is
	//    known to miss the shortest way now and then, and that is let through up to a limit and in few, where the mesh with the longer
	//    way is shown to have a shorter one than it gave. A way against none never is.
	//    A variant with VariantEntry::waysWithin has AnimalWays.h's checks for its animals instead.
	// 4. No way touches what is solid, by plain distances. How many come nearer than the walker's radius is only told: the
	//    game's own do (WalkCheck.h), and two meshes of the same ground can then differ by a few centimetres.
	std::vector<CheckResult> checkSettled(const VariantEntry& entry, const CountryMap& map, const Play& play);

	// With work landing when it is due, while more is asked:
	// 1. Every answer names the version its search began on, and is to the bit what the same search gives there again. Its walk
	//    touches nothing solid there, nor on the newest version as it lands.
	// 2. Every ground asked for lands once, and every route has an answer.
	// 3. The same happens at the same steps with pauses put between them.
	// 4. The work is within the budgets, all patches together, and nothing is due sooner than its work allows (WorkBook.h).
	//
	// Kind::Walls is made for 1, and is a check of its own that it can show it: the lengths of its way have to differ from
	// version to version, and its walls to have moved while it was searched for.
	std::vector<CheckResult> checkUnsettled(const VariantEntry& entry, const CountryMap& map, const Play& play, const Budgets& budgets);

	// That MeshVariant and AskQueue hold a variant with several batches out at once, by FakeMesh.h, which has no mesh.
	std::vector<CheckResult> checkInterface(const CountryMap& map, const Play& play);

	// That AskQueue gives the edits the game's own NavFeed gives, tick by tick, for the same movers.
	CheckResult compareWithNavFeed(const CountryMap& map, const Play& play);

} // namespace prototype
