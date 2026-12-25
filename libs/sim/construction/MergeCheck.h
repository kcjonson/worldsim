#pragma once

// MergeCheck
//
// Whether two foundations becoming one (ConstructionWorld::mergeTouching) leaves all that stood on them. A merge that
// doesn't is not made, and the tools refuse a drawing that would come to one.

#include "ConstructionWorld.h"

namespace construction {

	// Whether what stands in structure `of` in `before` is still there in `after`, where foundations of it became one:
	// each wall where one stood and on the foundation, none across or run into another, no gap or corner between two that
	// is too narrow and was not before, and every room and opening.
	[[nodiscard]] bool mergeLosesNothing(const ConstructionWorld& before, const ConstructionWorld& after, StructureId of);

} // namespace construction
