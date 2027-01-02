#pragma once

// The pieces of `/api/state?what=construction` that read the construction world or the fields alone, kept apart
// from the dev server so a test can build them. Points are {x, y} in meters from the landing,
// printed to three decimals.

#include <construction/ConstructionWorld.h>
#include <ecs/EntityID.h>
#include <ecs/systems/CropSystem.h>
#include <ecs/systems/StripSystem.h>
#include <fields/FieldStore.h>
#include <fields/WorkedGround.h>

#include <functional>
#include <string>
#include <vector>

namespace world_sim {

	/// What a blueprint entity adds to its entry, as a fragment that starts with a comma (its phase and
	/// material progress), or empty when the entity carries no blueprint.
	using BlueprintFragment = std::function<std::string(ecs::EntityID entity)>;

	/// A ring (a foundation's, a removal's part) as a JSON array of corners, in the ring's order, the first not
	/// repeated at the end.
	std::string cornersJson(const world::PointRing& ring);

	/// The holes of a foundation or of a removal's part or outline as a JSON array of corner arrays, empty for none.
	std::string holesJson(const std::vector<world::PointRing>& holes);

	/// Every pending floor removal as a JSON array: its foundation (`target`), the part's area, corners, and holes,
	/// the outline it leaves and that one's holes, how many walls on the foundation still reach over the part (`wallsLeft`), `state`
	/// ("waitingOnWalls" while any does, then "removing"), and with an entity its blueprint fragment, whose
	/// workDone counts down as the floor is taken off.
	std::string removalsJson(const construction::ConstructionWorld& world, const BlueprintFragment& blueprintFragment);

	/// Every opening as a JSON array: its own thickness (`thicknessPreset`, and `thicknessMeters` as the registry
	/// resolves it, 0 for a preset it does not hold), its wall, `fractionAlongWall` (0 at the wall's first vertex, 1 at its
	/// second) and the point that is on the wall, in meters from the landing, with the blueprint fragment of an opening that has an entity.
	std::string openingsJson(const construction::ConstructionWorld& world, const BlueprintFragment& blueprintFragment);

	/// Every field as a JSON array: its id, name, entity, rows in degrees clockwise from east, how many of its strips could
	/// be worked now, what was sown in it and still stands, and corners. A planting's last stage is told once its
	/// slowest stand is in it, for it may be cut then; `shareLeft` is of its yield.
	std::string fieldsJson(
		const fields::FieldStore& store, const ecs::StripSystem& strips, const ecs::CropSystem& crops, const fields::WorkedGround& worked
	);

} // namespace world_sim
