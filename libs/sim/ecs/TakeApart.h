#pragma once

// Taking a placed item, or its crate, apart. An item under the order carries a StructureBlueprint and no Structure, for as
// long as the order stands: the materials its recipe takes count as delivered, and the work to undo takes its craft time at
// Construction skill 0, less with more, so the Deconstruct work tears it down and its refund falls as a wall's does. An item
// made of nothing has nothing to give back, so GameSimulation::takeApart removes it as it is ordered.

#include "DropResourceCallback.h"
#include "EntityID.h"
#include "Goods.h"
#include "World.h"
#include "components/Structure.h"
#include "components/StructureBlueprint.h"

#include <cstdint>
#include <string>

namespace ecs {

	/// Whether `item` is a placed item, or one in its crate, that the player has ordered taken apart.
	[[nodiscard]] inline bool isOrderedApart(const World& world, EntityID item) {
		const auto* blueprint = world.getComponent<StructureBlueprint>(item);
		return blueprint != nullptr && blueprint->demolishing && !world.hasComponent<Structure>(item);
	}

	/// Whether the player can take `item` apart or remove it: a placed item or its crate, out of anybody's hands, that a
	/// recipe makes. One already ordered apart still can be.
	[[nodiscard]] bool canBeTakenApart(const World& world, EntityID item);

	/// Whether the recipe for `defName` takes nothing, so there is nothing to take apart and it is removed at once.
	[[nodiscard]] bool isMadeOfNothing(const std::string& defName);

	/// Orders `item` taken apart: the goals it holds go, and so does the spot a crate waits to be installed at. False, with
	/// nothing changed, for one already ordered or that canBeTakenApart refuses.
	bool orderApart(World& world, EntityID item);

	/// Takes the order back before its first work. False, with nothing changed, once work has begun or with no order.
	bool cancelApart(World& world, EntityID item);

	/// `quantity` of `defName` given back by what the player ordered taken down or apart (Goods::askedFor).
	[[nodiscard]] Goods makeSalvage(World& world, const std::string& defName, std::uint32_t quantity);

	/// Puts all `item`, which is ordered apart, holds into storage within reach of it, else on the ground beside it; somebody's own stays his.
	void putDownContents(World& world, EntityID item, const DropResourceCallback& drop);

} // namespace ecs
