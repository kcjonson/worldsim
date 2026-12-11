#pragma once

// /api/dev/test-base?at=<x>,<y>&buildings=<n>: a scripted base for timing and for looking at walls. Each building is a
// built foundation with a closed room of built walls and one built door in its south wall; half are square to the screen
// and half stand at free angles. The layout is a grid of cells round `at`, a building to a cell, a cell the ground
// refuses skipped, so a base on rough ground has fewer buildings than asked rather than none.

#include "scenes/game/world/construction/DrawingSystem.h"

#include <construction/ConstructionWorld.h>
#include <math/Types.h> // Foundation::Vec2

#include <functional>
#include <string>
#include <vector>

namespace ecs {
	class World;
}

namespace world_sim {

	struct TestBaseBuilding {
		Foundation::Vec2			  centre;
		float						  turnDegrees = 0.0F; // clockwise on screen; 0 is square to it
		std::vector<Foundation::Vec2> footprint;		   // the foundation's ring
		std::vector<Foundation::Vec2> room;				   // the walls' corners, in order
		Foundation::Vec2			  doorAt;			   // the middle of the south wall
		Foundation::Vec2			  doorstepOutside;	   // 1.5 m out from the door
		Foundation::Vec2			  doorstepInside;	   // 1.5 m in
	};

	/// The centre of cell `cell` of a square grid `columns` wide and as many rows tall, centred on `at`, numbered row by row.
	Foundation::Vec2 testBaseCellCentre(Foundation::Vec2 at, int cell, int columns);

	/// The building `ordinal` (counted over the buildings built, not the cells tried) at `centre`: even ones square to the
	/// screen, odd ones at one of a few angles that are no multiple of 45 degrees.
	TestBaseBuilding testBaseBuilding(Foundation::Vec2 centre, int ordinal);

	/// What buildTestBase made.
	struct TestBaseResult {
		int										cellsSkipped = 0;
		std::vector<construction::FoundationId> foundations;
		std::vector<construction::SegmentId>	walls;
		std::vector<construction::OpeningId>	doors;
		std::vector<TestBaseBuilding>			buildings;
	};

	/// Builds up to `wanted` buildings round `at`, trying at most four times as many cells. `groundTakes` says whether a
	/// building may stand on its cell (the verb passes the ground gates). A cell whose foundation the construction world
	/// refuses is skipped.
	TestBaseResult buildTestBase(
		DrawingSystem& drawing, ecs::World& world, Foundation::Vec2 at, int wanted, const std::function<bool(const TestBaseBuilding&)>& groundTakes
	);

	/// The answer's members, each led by a comma: how many buildings, cells skipped and colonists, the ids of the
	/// foundations, the walls, and the doors, and each building's turn.
	std::string testBaseJson(const TestBaseResult& result, int colonists);

} // namespace world_sim
