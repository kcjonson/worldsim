#include "OwnerChoice.h"

#include <ecs/ColonyMembership.h>
#include <ecs/UniqueItems.h>
#include <ecs/components/Colonist.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace world_sim {

	namespace {
		constexpr const char* kSharedLabel = "Shared";
		constexpr const char* kCommunalLabel = "Communal";
		constexpr const char* kCommunalValue = "communal";
	} // namespace

	ChoiceSlot ownerChoice(
		const ecs::World&			  world,
		ecs::EntityID				  item,
		const OwnerChosenCallback&	  onOwnerChosen,
		const CommunalChosenCallback& onCommunalChosen
	) {
		const ecs::EntityID owner = ecs::ownerOf(world, item);
		const auto			valueOf = [](ecs::EntityID colonist) {
			 return colonist != ecs::kInvalidEntity ? std::to_string(static_cast<uint64_t>(colonist)) : std::string{};
		};
		ChoiceSlot choice{
			.label = "Owner", .options = {{.label = kSharedLabel, .value = valueOf(ecs::kInvalidEntity)}}, .value = valueOf(owner)
		};
		if (onCommunalChosen) {
			choice.options.push_back({.label = kCommunalLabel, .value = kCommunalValue});
			if (ecs::isCommunal(world, item)) {
				choice.value = kCommunalValue;
			}
		}
		std::vector<ecs::EntityID> colonists;
		world.visitEach<ecs::Colonist>([&](ecs::EntityID entity, const ecs::Colonist&) {
			if (entity == owner || ecs::isColonyMember(world, entity)) {
				colonists.push_back(entity);
			}
			return true;
		});
		std::ranges::sort(colonists);
		for (const ecs::EntityID colonist : colonists) {
			choice.options.push_back({.label = world.getComponent<ecs::Colonist>(colonist)->name, .value = valueOf(colonist)});
		}
		choice.onChoose = [onOwnerChosen, onCommunalChosen, item](const std::string& value) {
			if (value == kCommunalValue) {
				onCommunalChosen(item);
				return;
			}
			onOwnerChosen(item, value.empty() ? ecs::kInvalidEntity : static_cast<ecs::EntityID>(std::stoull(value)));
		};
		return choice;
	}

} // namespace world_sim
