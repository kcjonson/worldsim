#pragma once

// /api/dev/test-base?at=<x>,<y>&buildings=<n>: a scripted base for timing and for looking at walls. Each building is a
// built foundation with a closed room of built walls and one built door in its south wall. The base is a pure function
// of the world, `at` and `buildings`: building i stands on the cell of rank i in a centre-outward order over a lattice
// whose middle cell is at `at`, and its size, its angle, and whether it is square to the screen come from i alone, so a
// base of n buildings starts with the base of any smaller count. Even ranks are square to the screen, odd ranks stand at
// free angles. Every cell is checked against the ground gate and the foundation validator (so a cell over a standing foundation refuses) before anything is built; one refusal builds nothing.

#include <construction/ConstructionWorld.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>
#include <cedar/math/Types.h> // cedar::Vec2

#include <functional>
#include <string>
#include <vector>

namespace ecs {
	class World;
}

namespace world_sim {

	class DrawingSystem;

	struct TestBaseBuilding {
		// Its places are metres in the base's frame, a frame at the base's centre.
		world::Frame				  frame{world::ChunkCoordinate{}};
		int							  rank = 0;
		cedar::Vec2			  centre;
		float						  turnDegrees = 0.0F; // clockwise on screen; 0 is square to it
		std::vector<cedar::Vec2> footprint;		   // the foundation's ring
		std::vector<cedar::Vec2> room;				   // the walls' corners, in order
		cedar::Vec2			  doorAt;			   // the middle of the south wall
		cedar::Vec2			  doorstepOutside;	   // 1.5 m out from the door
		cedar::Vec2			  doorstepInside;	   // 1.5 m in
	};

	/// The centres of the first `count` cells, rank 0 at `at`, then outward by distance with ties broken by row, then column.
	std::vector<cedar::Vec2> testBaseCells(cedar::Vec2 at, int count);

	/// The building of rank `rank` at `centre`.
	TestBaseBuilding testBaseBuilding(cedar::Vec2 centre, int rank);

	/// A cell the ground refused.
	struct TestBaseRefusal {
		int				  rank = 0;
		world::WorldPoint centre;
		std::string		 reason;
	};

	/// What buildTestBase made, or why it stopped.
	struct TestBaseResult {
		std::vector<TestBaseRefusal>			refused;	// non-empty: nothing was built
		std::string								error;		// non-empty: the base is partly built
		std::vector<construction::FoundationId> foundations;
		std::vector<construction::SegmentId>	walls;
		std::vector<construction::OpeningId>	doors;
		std::vector<TestBaseBuilding>			buildings;
	};

	/// Builds `wanted` buildings round `at`. `groundRefusal` answers a cell's refusal, empty when the ground takes it; if any
	/// cell is refused nothing is built and `refused` names each. Otherwise every building is committed, and one that does
	/// not get its foundation, its four walls, and its door stops the build with `error` naming it.
	TestBaseResult buildTestBase(
		DrawingSystem& drawing, ecs::World& world, world::WorldPoint at, int wanted, const std::function<std::string(const TestBaseBuilding&)>& groundRefusal
	);

	/// The message of a 400 for a result that built nothing or not all of it; empty for one that built everything.
	std::string testBaseFailure(const TestBaseResult& result);

	/// The answer's members, each led by a comma: how many buildings and colonists, the ids of the foundations, the walls,
	/// and the doors, and each building's turn.
	std::string testBaseJson(const TestBaseResult& result, int colonists);

} // namespace world_sim
