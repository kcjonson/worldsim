#pragma once

#include "Checks.h"

#include <vector>

namespace prototype {

	// What has to be true of a mesh kept in versions, beside Checks.h.
	//
	// Of a smoke case's play, with the budgets given and again with that part of the search:
	// 1. Every version that lands is sound, not only the last.
	// 2. Whoever is told there is no way, though the newest version has one, was asked for once more.
	// 3. Once nobody reads an older version, no memory is counted as held for one.
	//
	// Of a case with walls, on a mesh of its own:
	// 4. A wall lands after its own work and no more, whether chunks were asked before it or with it. The chunks land too, and
	//    the patch that gave way is on the books until it was due. While walls keep coming they land in the order they were asked,
	//    each with one of the four patches with walls after the one it first went out in.
	// 5. A chunk's water isn't in twice while it goes and comes. And as things are, which is no aim: a wall asked while ground
	//    is held for room lands after that ground.
	//
	// What a play can't show is told as "NOT TRIED", with why.
	//
	// And with Kind::Walls, as once is enough, on small meshes made for it:
	// 6. "No way" is asked again once if something opened, and never more.
	// 7. A way that is still open isn't asked again, whatever became of the triangles under it; one that is shut or too narrow
	//    is, and not for ever.
	// 8. A patch copies no more after much has come and gone than before.
	std::vector<CheckResult>
	checkVersions(const VariantEntry& entry, const CountryMap& map, const Play& play, const Budgets& budgets, int slowSearchPart);

	// Not a check: the bytes patches copy, by array, for a box swapped again and again and for a play with no routes asked.
	std::vector<CheckResult> countCopies(const VariantEntry& entry, const CountryMap& map, const Play& play, const Budgets& budgets);

} // namespace prototype
