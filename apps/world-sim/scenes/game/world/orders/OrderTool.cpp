#include "OrderTool.h"

#include "MarkOrder.h"

#include <assets/AssetRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <ecs/SpawnedThings.h>
#include <world/coordinates/WorldGrid.h>

#include <algorithm>

namespace world_sim {

	namespace {
		[[nodiscard]] bool playerMarked(const OrderThing& thing) {
			return thing.mark != nullptr && thing.mark->owner() == ecs::MarkOwner::Player;
		}

		// What a thing without a noun counts as; the config load refuses a harvestable without one.
		const assets::Noun kThings{.one = "thing", .other = "things"};
	} // namespace

	OrderPlan planDrag(OrderToolPick tool, bool ctrl, std::span<const OrderThing> inside) {
		const bool unmarks = tool.cancels() || ctrl;
		OrderPlan  plan{.change = unmarks ? OrderChange::Unmark : OrderChange::Mark};
		for (const OrderThing& thing : inside) {
			if (!tool.cancels() && thing.kind != tool.kind) {
				continue;
			}
			const bool takes = unmarks ? playerMarked(thing) && (tool.cancels() || thing.mark->kind == tool.kind) : thing.mark == nullptr;
			if (takes) {
				plan.things.push_back(thing);
			}
		}
		return plan;
	}

	OrderPlan planClick(OrderToolPick tool, bool ctrl, std::span<const OrderThing> under) {
		// The click is on the frontmost thing the tool takes, even when a region's mark is on it: the player pointed at
		// that thing, so a click there changes nothing rather than reaching past it to one behind.
		const auto frontmost = std::ranges::find_if(under, [&](const OrderThing& thing) {
			return tool.cancels() ? playerMarked(thing) : thing.kind == tool.kind;
		});
		if (frontmost == under.end()) {
			return {};
		}
		if (playerMarked(*frontmost)) {
			return {.change = OrderChange::Unmark, .things = {*frontmost}};
		}
		if (tool.cancels() || ctrl || frontmost->mark != nullptr) {
			return {};
		}
		return {.change = OrderChange::Mark, .things = {*frontmost}};
	}

	void applyOrder(ecs::MarkRegistry& marks, const OrderPlan& plan, double now) {
		for (const OrderThing& thing : plan.things) {
			if (plan.change == OrderChange::Mark) {
				marks.mark(thing.kind, thing.defNameId, thing.point, now);
			} else {
				marks.unmark(ecs::placeKey(thing.point, thing.defNameId));
			}
		}
	}

	std::string orderCountLabel(OrderToolPick tool, const OrderPlan& plan, const assets::EntryLibrary& entries) {
		if (plan.things.empty()) {
			return {};
		}
		std::vector<std::pair<const assets::Noun*, std::size_t>> counts;
		for (const OrderThing& thing : plan.things) {
			const assets::Noun* noun = thing.noun != nullptr && !thing.noun->empty() ? thing.noun : &kThings;
			const auto			counted = std::ranges::find_if(counts, [&](const auto& entry) { return entry.first->one == noun->one; });
			if (counted != counts.end()) {
				++counted->second;
			} else {
				counts.emplace_back(noun, 1);
			}
		}
		std::ranges::stable_sort(counts, [](const auto& left, const auto& right) { return left.second > right.second; });

		std::string label;
		if (tool.cancels()) {
			label = "Cancel";
		} else if (plan.change == OrderChange::Unmark) {
			label = "Unmark";
		} else {
			label = tool.kind.index < entries.marks.size() ? entries.marks[tool.kind.index].label : "Mark";
		}
		for (std::size_t index = 0; index < counts.size(); ++index) {
			label += (index == 0 ? " " : ", ") + std::to_string(counts[index].second) + " " + counts[index].first->of(counts[index].second);
		}
		return label;
	}

	std::optional<OrderThing> orderThing(
		const assets::PlacedEntity& placed, const assets::EntryLibrary& entries, const assets::AssetRegistry& registry, const ecs::MarkRegistry& marks
	) {
		const assets::EntryHandle<assets::MarkEntry> kind = markKindOf(entries, registry, placed.defName);
		if (!kind.valid()) {
			return std::nullopt;
		}
		const uint32_t defNameId = registry.getDefNameId(placed.defName);
		return OrderThing{
			.defNameId = defNameId,
			.point = placed.point,
			.kind = kind,
			.noun = &registry.getDefinition(placed.defName)->noun,
			.mark = marks.find(ecs::placeKey(placed.point, defNameId)),
		};
	}

	std::vector<OrderThing> orderThingsInBox(
		const assets::PlacementExecutor&					placement,
		const ecs::SpawnedHarvestables&						spawned,
		const assets::EntryLibrary&							entries,
		const assets::AssetRegistry&						registry,
		const ecs::MarkRegistry&							marks,
		world::WorldPoint									low,
		glm::dvec2											size,
		const std::function<bool(world::WorldPoint point)>& seen
	) {
		std::vector<OrderThing> things;
		const auto				take = [&](const assets::PlacedEntity& placed) {
			   if (seen && !seen(placed.point)) {
				   return;
			   }
			   if (std::optional<OrderThing> thing = orderThing(placed, entries, registry, marks)) {
				   things.push_back(*thing);
			   }
		};
		for (const world::ChunkCoordinate& coord : world::WorldGrid::active().chunksCovering(low, size)) {
			const assets::SpatialIndex* index = placement.getChunkIndex(coord);
			if (index == nullptr) {
				continue;
			}
			for (const assets::PlacedEntity* placed : index->queryBox(low, glm::vec2(size))) {
				take(*placed);
			}
		}
		std::vector<const ecs::SpawnedHarvestables::Entry*> inBox;
		spawned.inBox(low, size, inBox);
		for (const ecs::SpawnedHarvestables::Entry* each : inBox) {
			take(each->placed);
		}
		return things;
	}

	std::vector<OrderThing> orderThingsBetween(
		const assets::PlacementExecutor&					placement,
		const ecs::SpawnedHarvestables&						spawned,
		const assets::EntryLibrary&							entries,
		const assets::AssetRegistry&						registry,
		const ecs::MarkRegistry&							marks,
		world::WorldPoint									corner,
		world::WorldPoint									opposite,
		const std::function<bool(world::WorldPoint point)>& seen
	) {
		const glm::dvec2 span = world::offsetExact(corner, opposite);
		return orderThingsInBox(placement, spawned, entries, registry, marks, corner + glm::min(span, glm::dvec2(0.0)), glm::abs(span), seen);
	}

	void OrderTool::pick(OrderToolPick tool) {
		picked = tool;
		dropPress();
	}

	void OrderTool::leave() {
		cancelledPress = cancelledPress || gesture.pending();
		picked.reset();
		dropPress();
	}

	void OrderTool::escape() {
		if (gesture.pending()) {
			cancelledPress = true;
			dropPress();
			return;
		}
		leave();
	}

	void OrderTool::press(glm::vec2 screen, world::WorldPoint world) {
		gesture.press(screen);
		pressWorld = world;
	}

	void OrderTool::cancelPress() {
		dropPress();
	}

	std::optional<world::WorldPoint> OrderTool::dragAnchor(glm::vec2 pointer, float clickDistancePx) const {
		if (!active() || !pressWorld.has_value() || !gesture.dragging(pointer, clickDistancePx)) {
			return std::nullopt;
		}
		return pressWorld;
	}

	std::optional<OrderRelease> OrderTool::release(glm::vec2 at, float clickDistancePx) {
		const std::optional<world::WorldPoint> pressedAt = pressWorld;
		const std::optional<GestureRelease>	   released = gesture.release(at, clickDistancePx);
		pressWorld.reset();
		if (!released.has_value() || !pressedAt.has_value()) {
			return std::nullopt;
		}
		return OrderRelease{.end = released->end, .press = *pressedAt};
	}

	void OrderTool::dropPress() {
		gesture.cancel();
		pressWorld.reset();
	}

} // namespace world_sim
