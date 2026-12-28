#pragma once

// Bodies and clearance among placed items and walls (rotatable-placed-items.md 13, 14.2). An item's body (its
// collider) stays out of every other item's body, installed or pending, and out of every wall, built or blueprint; it
// stays out of every other item's reserved region (collider unioned with clearance), and no other body and no wall
// enters its own. Two clearances may overlap. The same pair of shapes is read whichever was placed first, so the
// placement check and the wall tool refuse alike.
//
// The indoor height rule (walls-with-height.md 12) is the placement check's alone: an item taller than a wall is not
// set up inside a room, and a wall built round one already standing is not refused.
//
// Two shapes meet when they share ground deeper than kFlushToleranceMm: a box flush against another, or an item
// backed onto a wall face, does not meet it, since turned shapes slid flush land on each other's edge only to within
// float rounding. A ring that is degenerate once rounded to the micrometre meets everything.

#include "ConstructionWorld.h"
#include "RoomDetection.h"

#include <ecs/EntityID.h>
#include <ecs/PlacedItemIndex.h>
#include <world/coordinates/Frame.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace construction {

	class DrawnAreas;
	struct DrawnArea;

	/// Why an item can't go where the ghost stands (rotatable-placed-items 14.2), in the order the checks run; NotPlaceable,
	/// before them all, for a def that is not a parts def (validation rule 14).
	enum class PlacementRefusal : std::uint8_t {
		OverlapsItem,
		WallInTheWay,
		TooTallIndoors,
		BeingRemoved,
		OnField,
		NotBuildableGround,
		Unexplored,
		TooClose,
		NoRoomToUse,
		UseAreaUnexplored,
		BlocksAnotherItem,
		TooCloseToPole,
		NotPlaceable
	};

	/// The short label the ghost shows (14.4).
	[[nodiscard]] std::string_view placementRefusalLabel(PlacementRefusal refusal);

	/// How deep two shapes may share ground at their edges and still not meet.
	inline constexpr std::int64_t kFlushToleranceMm = 2;

	/// Whether two rings in metres, either winding, share ground deeper than kFlushToleranceMm. Each is taken in by half
	/// the tolerance (by a quarter where a part is too narrow for that, and not at all where too narrow for a quarter),
	/// so the answer is the same in either order. Two small convex rings plainly apart, or plainly over each other, are
	/// told so at once; the rest are tested exactly, in micrometres. A ring with under three distinct micrometre points,
	/// or one that crosses itself there, meets anything.
	[[nodiscard]] bool ringsMeet(const std::vector<glm::vec2>& first, const std::vector<glm::vec2>& second);

	/// Whether `ring` meets the ground inside `outer` and outside `holes`, as ringsMeet has it: one that lies in a hole, or
	/// flush against its edge from inside it, doesn't.
	[[nodiscard]] bool ringMeetsRegion(
		const std::vector<glm::vec2>&			   ring,
		const std::vector<glm::vec2>&			   outer,
		const std::vector<std::vector<glm::vec2>>& holes
	);

	/// `ring` in metres, either winding, taken in by the whole tolerance (half where too narrow, none where too narrow
	/// for that): what a test of the ground under an item reads, so an obstacle or a wall in the mesh that only touches
	/// the item's edge doesn't refuse it.
	[[nodiscard]] std::vector<glm::vec2> takenIn(const std::vector<glm::vec2>& ring);

	/// Which walls an outline takes: every wall, blueprint and built, or the built ones only.
	enum class WallsOf : std::uint8_t { Every, Built };

	/// The walls of `world` that `which` takes, as the offsetter outlines them (wallBandsClearOfOpenings over each
	/// connected wall graph: trimmed bands and the junctions that fill their corners, so an L joint's outer corner is
	/// wall), in `frame`'s metres, and the fills of the seam closures between them (SeamClosure.h). A band runs whole
	/// across its openings. A structure the frame does not reach is left out.
	[[nodiscard]] std::vector<std::vector<glm::vec2>>
	wallOutlines(const ConstructionWorld& world, const world::Frame& frame, WallsOf which = WallsOf::Every);
	/// wallOutlines' outlines of one structure in `frame`'s metres, appended to `outlines`.
	void appendWallOutlines(
		const ConstructionWorld& world, const StructureGroup& structure, const world::Frame& frame, WallsOf which,
		std::vector<std::vector<glm::vec2>>& outlines
	);

	/// The outline the last segment of `chain` (`frame`'s millimetres, its walls `halfThicknessMm` each side) would have
	/// among the walls of `world` and the chain's earlier segments: the offsetter resolves the graph with the chain
	/// added, and this is the segment's trimmed band and the junctions at its ends, the same outline wallOutlines gives
	/// it once it is built, at any joint angle, in `frame`'s metres. Empty for a chain of under two distinct points.
	[[nodiscard]] std::vector<std::vector<glm::vec2>> drawnWallOutline(
		const ConstructionWorld& world, const world::Frame& frame, const geometry::Ring& chain, std::int64_t halfThicknessMm
	);

	/// Rules 1 and 2 of 14.2 for an item whose outlines are `held` (metres in `frame`, the item's), against every other
	/// item `items` holds (installed and pending, `ignore` aside: the crate being moved) and the walls `wallRings`
	/// (wallOutlines in the same frame): OverlapsItem when its collider or a flat footprint of its meets another item's collider or flat footprint,
	/// WallInTheWay when its collider or a flat footprint meets a wall.
	[[nodiscard]] std::optional<PlacementRefusal> bodyRefusal(
		const ecs::PlacedItemIndex& items, const world::Frame& frame, const std::vector<std::vector<glm::vec2>>& wallRings,
		const ecs::ItemOutlines& held, ecs::EntityID ignore
	);

	/// Whether an item `itemHeightMeters` tall (assets::partsHeightMeters) is over a wall `wallHeightMm` tall. Both are
	/// whole millimetres, the item's rounded to the nearest as the wall's is when its config is read, so an item
	/// authored at the wall's height is never over it whatever the two floats hold: 2.5004 m is 2.5 m, 2.5006 m is over.
	[[nodiscard]] bool isOverWallHeight(float itemHeightMeters, std::int64_t wallHeightMm);

	/// Rule 3 of 14.2, the indoor height rule (walls-with-height.md 12): TooTallIndoors when the item is over the wall
	/// height (isOverWallHeight) and stands indoors, that is, when a ring of `held`'s collider or a flat footprint of
	/// it (metres in `frame`), taken in by kFlushToleranceMm, shares ground with one of `rooms` (detectRooms, each in its own frame: the rooms built
	/// walls enclose, each its ring less its holes, a door or a window in a wall leaving it a room). An item exactly as
	/// tall as the wall stands indoors. A footprint degenerate once rounded to the micrometre stands in every room its box
	/// meets.
	[[nodiscard]] std::optional<PlacementRefusal> indoorHeightRefusal(
		const ecs::ItemOutlines&  held,
		const world::Frame&		  frame,
		float					  itemHeightMeters,
		std::span<const RoomFace> rooms,
		std::int64_t			  wallHeightMm
	);

	/// Rule 7: TooClose when another item's collider meets `held`'s reserved region, `held`'s collider meets another's
	/// reserved region, or a wall meets `held`'s reserved region; `held` and `wallRings` in `frame`'s metres.
	[[nodiscard]] std::optional<PlacementRefusal> clearanceRefusal(
		const ecs::PlacedItemIndex& items, const world::Frame& frame, const std::vector<std::vector<glm::vec2>>& wallRings,
		const ecs::ItemOutlines& held, ecs::EntityID ignore
	);

	/// Whether the wall outline `wall` (rings in `frame`'s metres, drawnWallOutline's) meets the reserved region or a flat
	/// footprint of any item `items` holds.
	[[nodiscard]] bool wallMeetsItems(const ecs::PlacedItemIndex& items, const world::Frame& frame, const std::vector<std::vector<glm::vec2>>& wall);

	/// Whether the collider or a flat footprint of any item `items` holds, installed or pending, meets `area` (a ring in
	/// `frame`'s metres): a cut on a built foundation over it is refused until uninstalling exists.
	[[nodiscard]] bool itemMeetsArea(const ecs::PlacedItemIndex& items, const world::Frame& frame, const std::vector<glm::vec2>& area);

	/// The "Being removed" rule of 14.2: whether `held`'s collider or a flat footprint (metres in `frame`) meets the part a
	/// pending removal in `world` is taking off a foundation.
	[[nodiscard]] bool bodyMeetsRemoval(const ConstructionWorld& world, const world::Frame& frame, const ecs::ItemOutlines& held);

	/// The first field that `held`'s collider or a flat footprint (metres in `frame`, which stands at the item) meets, or
	/// null. Good until the areas change.
	[[nodiscard]] const DrawnArea* fieldUnder(const DrawnAreas& areas, const world::Frame& frame, const ecs::ItemOutlines& held);

} // namespace construction
