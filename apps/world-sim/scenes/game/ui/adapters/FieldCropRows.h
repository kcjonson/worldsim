#pragma once

// The two rows of a field's panel that say what grows in it: the picker of its crop, and what seed there is for it
// (docs/technical/crops.md, The field's crop).

#include "scenes/game/ui/components/InfoSlot.h"

#include <ecs/World.h>
#include <fields/FieldStore.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace world_sim {

	/// Grow the plant of definition `crop` in `field`, or nothing (0).
	using CropChosenCallback = std::function<void(fields::FieldId field, std::uint32_t crop)>;

	/// None, or one of the plants that can be grown and that a colonist has seen, by label. What the field has is always listed.
	[[nodiscard]] ChoiceSlot cropChoice(const ecs::World& world, const fields::Field& field, const CropChosenCallback& onCropChosen);

	/// How much of the field its share of the seed in storage covers (StripSystem::seedShareOf), or why there is none to share;
	/// nullopt for a field with no crop.
	[[nodiscard]] std::optional<std::string> seedText(const ecs::World& world, const fields::Field& field);

} // namespace world_sim
