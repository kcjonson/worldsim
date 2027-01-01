#include "MarkOrder.h"

#include "scenes/game/world/selection/WorldEntityResolve.h"

#include <ecs/SpawnedThings.h>
#include <ecs/World.h>
#include <ecs/components/WildAnimal.h>

#include <cctype>
#include <variant>

namespace world_sim {

	assets::EntryHandle<assets::MarkEntry> markKindOf(
		const assets::EntryLibrary& entries, const assets::AssetRegistry& registry, std::string_view defName, MarkTargetType type
	) {
		const assets::AssetDefinition* def = registry.getDefinition(std::string(defName));
		if (def == nullptr) {
			return {};
		}
		if (type == MarkTargetType::Placed) {
			return def->capabilities.harvestable.has_value() ? entries.findMark(def->capabilities.harvestable->orderKind)
															 : assets::EntryHandle<assets::MarkEntry>{};
		}
		for (uint32_t index = 0; index < entries.marks.size(); ++index) {
			const assets::CapabilityType on = entries.marks[index].on;
			if (on != assets::CapabilityType::Harvestable && !entries.marks[index].regionOnly && def->capabilities.has(on)) {
				return {.index = index};
			}
		}
		return {};
	}

	bool isForSitesOnly(const assets::AssetRegistry& registry, const assets::MarkEntry& kind) {
		bool isOfASite = false;
		for (const std::string& defName : registry.getDefinitionNames()) {
			const assets::AssetDefinition& def = *registry.getDefinition(defName);
			if (!def.capabilities.harvestable.has_value() || def.capabilities.harvestable->orderKind != kind.id) {
				continue;
			}
			if (!def.isSite()) {
				return false;
			}
			isOfASite = true;
		}
		return isOfASite;
	}

	std::optional<MarkButton>
	markButton(const assets::EntryLibrary& entries, assets::EntryHandle<assets::MarkEntry> kind, const ecs::Mark* mark) {
		if (!kind.valid()) {
			return std::nullopt;
		}
		if (mark == nullptr) {
			return MarkButton{.label = entries.marks[kind.index].label};
		}
		if (mark->owner() != ecs::MarkOwner::Player || !mark->kind.valid()) {
			return std::nullopt;
		}
		std::string lowered = entries.marks[mark->kind.index].label;
		if (!lowered.empty()) {
			lowered[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(lowered[0])));
		}
		return MarkButton{.label = "Cancel " + lowered, .cancels = true};
	}

	MarkPress markPress(const ecs::Mark* mark) {
		if (mark == nullptr) {
			return MarkPress::Mark;
		}
		return mark->owner() == ecs::MarkOwner::Player ? MarkPress::Unmark : MarkPress::Leave;
	}

	std::optional<OrderThing> selectedOrderThing(const OrderWorld& from, const Selection& selection) {
		if (const auto* animal = std::get_if<AnimalSelection>(&selection)) {
			const auto* wild = from.world.getComponent<ecs::WildAnimal>(animal->entityId);
			return wild != nullptr ? orderCreature(from, wild->key) : std::nullopt;
		}
		const auto* thing = std::get_if<WorldEntitySelection>(&selection);
		if (thing == nullptr) {
			return std::nullopt;
		}
		if (const assets::PlacedEntity* placed = resolveWorldEntity(from.placement, *thing)) {
			return orderThing(from, thing->point, *placed);
		}
		if (const ecs::SpawnedHarvestables::Entry* spawned =
				from.spawned.find(ecs::placeKey(thing->point, from.registry.getDefNameId(thing->defName)))) {
			return orderThing(from, spawned->point, spawned->placed);
		}
		return std::nullopt;
	}

	std::optional<MarkButton> markButtonFor(const OrderWorld& from, const Selection& selection) {
		const std::optional<OrderThing> thing = selectedOrderThing(from, selection);
		if (!thing.has_value()) {
			return std::nullopt;
		}
		return markButton(from.entries, thing->kind, thing->mark);
	}

	void toggleMarkOn(const OrderWorld& from, ecs::MarkRegistry& marks, const Selection& selection, double now) {
		const std::optional<OrderThing> thing = selectedOrderThing(from, selection);
		if (!thing.has_value()) {
			return;
		}
		switch (markPress(thing->mark)) {
			case MarkPress::Mark:
				applyOrder(from.world, marks, {.change = OrderChange::Mark, .things = {*thing}}, now);
				return;
			case MarkPress::Unmark:
				applyOrder(from.world, marks, {.change = OrderChange::Unmark, .things = {*thing}}, now);
				return;
			case MarkPress::Leave:
				return;
		}
	}

} // namespace world_sim
