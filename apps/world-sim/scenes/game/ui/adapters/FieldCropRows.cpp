#include "FieldCropRows.h"

#include <assets/AssetRegistry.h>
#include <ecs/ColonyMembership.h>
#include <ecs/FieldSeed.h>
#include <ecs/components/Knowledge.h>
#include <ecs/systems/StripSystem.h>
#include <polygon/Polygon.h>

#include <algorithm>
#include <cmath>
#include <tuple>
#include <vector>

namespace world_sim {

	ChoiceSlot cropChoice(const ecs::World& world, const fields::Field& field, const CropChosenCallback& onCropChosen) {
		const auto&				   registry = assets::AssetRegistry::Get();
		std::vector<std::uint32_t> crops;
		const auto				   list = [&](std::uint32_t plant) {
			if (ecs::seedOf(plant).has_value() && std::ranges::find(crops, plant) == crops.end()) {
				crops.push_back(plant);
			}
		};
		list(field.crop);
		world.visitEach<ecs::ColonyMember>([&](ecs::EntityID colonist, const ecs::ColonyMember&) {
			if (const auto* knowledge = world.getComponent<ecs::Knowledge>(colonist); knowledge != nullptr) {
				std::ranges::for_each(knowledge->knownDefs, list);
			}
			return true;
		});
		ChoiceSlot choice{
			.label = "Crop",
			.options = {{.label = "None", .value = {}}},
			.value = registry.getDefName(field.crop),
			.onChoose = [onCropChosen, id = field.id](const std::string& plant
						) { onCropChosen(id, plant.empty() ? 0U : assets::AssetRegistry::Get().getDefNameId(plant)); },
		};
		for (const std::uint32_t crop : crops) {
			const std::string& name = registry.getDefName(crop);
			choice.options.push_back({.label = registry.labelOf(name), .value = name});
		}
		std::ranges::sort(choice.options.begin() + 1, choice.options.end(), {}, [](const ChoiceSlot::Option& option) {
			return std::tie(option.label, option.value);
		});
		return choice;
	}

	std::optional<std::string> seedText(const ecs::World& world, const fields::Field& field) {
		const std::optional<ecs::CropSeed> seed = ecs::seedOf(field.crop);
		const auto*						   strips = world.tryGetSystem<ecs::StripSystem>();
		const auto						   share = strips != nullptr ? strips->seedShareOf(field) : std::nullopt;
		if (!seed.has_value() || !share.has_value()) {
			return std::nullopt;
		}
		if (share->onHand == 0) {
			return ecs::isSourceKnown(world, seed->item) ? "none in storage" : "No known source";
		}
		// Both down, so that the fields of a crop never add up to more than is stored.
		const auto wholeSquareMeters = [](double squareMeters) {
			constexpr double kRoundingError = 0.01;
			return std::to_string(static_cast<std::int64_t>(std::floor(squareMeters + kRoundingError)));
		};
		return "covers about " + wholeSquareMeters(share->squareMeters) + " of " +
			   wholeSquareMeters(std::abs(geometry::signedAreaSquareMeters(field.ring))) + " m\xC2\xB2";
	}

} // namespace world_sim
