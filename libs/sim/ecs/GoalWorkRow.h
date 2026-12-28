#pragma once

// The row of the player's work table a goal's work falls under (assets/WorkRows.h), read from the goal, what it is for,
// and what is taken for it. See /docs/technical/queries-and-chains.md (The work table's rows).

#include "GoalTaskRegistry.h"

#include <assets/Entries.h>

#include <cstdint>
#include <optional>

namespace assets {
	class AssetRegistry;
	class RecipeRegistry;
} // namespace assets

namespace ecs {

	class World;

	/// The kind of root a goal is: a build site, a crafting station, a storage container, or a field; none for any other.
	[[nodiscard]] std::optional<assets::WorkRoot> workRootOf(const GoalTask& root);

	/// Whether goods are brought to a root of this kind: every one but a field.
	[[nodiscard]] constexpr bool takesGoods(assets::WorkRoot root) {
		return root != assets::WorkRoot::Field;
	}
	/// Whether `root` is a goal of such a kind.
	[[nodiscard]] bool takesGoods(const GoalTask& root);

	/// What goalWorkRow reads.
	struct GoalWorkReading {
		const World&				  world;
		const assets::EntryLibrary&	  library;
		const assets::AssetRegistry&  definitions;
		const assets::RecipeRegistry& recipes;
	};

	/// Work entry `work` done for `goal`, whose root is `root`.
	struct GoalWork {
		assets::EntryHandle<assets::WorkEntry> work;
		const GoalTask&						   goal;
		const GoalTask&						   root;
		/// The item it brings the goal; 0 for none. A placing's is the thing placed, read from its goal.
		uint32_t item = 0;
		/// The definition of what it takes; 0 while none is found, which leaves the kind of a cut unknown. A marked goal
		/// names its own.
		uint32_t source = 0;
	};

	/// The row `work` falls under; always one.
	[[nodiscard]] assets::EntryHandle<assets::WorkRow> goalWorkRow(const GoalWorkReading& reading, const GoalWork& work);

} // namespace ecs
