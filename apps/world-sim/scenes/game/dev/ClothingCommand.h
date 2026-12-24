#pragma once

// The player's clothing setup (ecs/ColonyClothing.h) for the dev server: /api/dev/outfit makes outfits, /api/dev/condition
// says when one is worn, /api/dev/clothing sets up one colonist, and /api/state?what=clothing reads it all back, with what
// each colonist chose and why.

#include <ecs/EntityID.h>

#include <functional>
#include <string>

namespace assets {
	struct EntryLibrary;
}
namespace ecs {
	class World;
}

namespace world_sim {

	/// A request's value for the parameter of that name; empty when it was left out.
	using ClothingParam = std::function<std::string(const char*)>;

	/// Each of these returns the message of the 400, and then nothing was changed; empty when it was done.

	/// `name=`, and `slot=` with `types=` (clothingCommand's), or `delete=1`. An outfit of that name is made when there is none.
	std::string outfitCommand(ecs::World& world, const ClothingParam& param);

	/// `is=<definition>&outfits=<names>` with `work=<row>` or `from=<hour>&to=<hour>` where the definition asks for them, for the
	/// colony or for `colonist=`; or `delete=<id>`.
	std::string conditionCommand(ecs::World& world, const assets::EntryLibrary& library, const ClothingParam& param);

	/// `colonist=` with any of `outfit=<name>` (assigned; `none` for none), `slot=` with `types=`, and `wear=<item>` (told to wear
	/// that one). `types=` lists the names of garment defs and of branches of the slot's tree, `Nothing`, or `auto` alone.
	std::string clothingCommand(ecs::World& world, const ClothingParam& param);

	/// `{"outfits":[{"id","name","slots":{slot:[types]}}],"conditions":[...],"colonists":[{"colonist","name","assigned","slots",
	/// "told","conditions","activities","reason","wear":[{"id","garment","for"}],"answers":{slot:{"metFor","notWorn","why"}}}]}`.
	/// `reason` is why they last chose, and `answers` holds the slots something was asked for in.
	std::string clothingJson(const ecs::World& world, const assets::EntryLibrary& library);

} // namespace world_sim
