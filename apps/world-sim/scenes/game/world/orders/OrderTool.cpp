#include "OrderTool.h"

#include <assets/AssetRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <world/coordinates/WorldGrid.h>

#include <algorithm>
#include <utility>

namespace world_sim {

	namespace {
		[[nodiscard]] bool playerMarked(const OrderThing& thing) {
			return thing.mark != nullptr && thing.mark->owner == ecs::MarkOwner::Player;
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

	std::optional<OrderThing>
	orderThing(const assets::PlacedEntity& placed, const assets::EntryLibrary& entries, const ecs::MarkRegistry& marks) {
		const assets::AssetRegistry&   registry = assets::AssetRegistry::Get();
		const assets::AssetDefinition* definition = registry.getDefinition(placed.defName);
		if (definition == nullptr || !definition->capabilities.harvestable.has_value()) {
			return std::nullopt;
		}
		const assets::EntryHandle<assets::MarkEntry> kind = entries.findMark(definition->capabilities.harvestable->orderKind);
		if (!kind.valid()) {
			return std::nullopt;
		}
		const uint32_t defNameId = registry.getDefNameId(placed.defName);
		return OrderThing{
			.defNameId = defNameId,
			.point = placed.point,
			.kind = kind,
			.noun = &definition->noun,
			.mark = marks.find(ecs::placeKey(placed.point, defNameId)),
		};
	}

	std::vector<OrderThing> orderThingsInBox(
		const assets::PlacementExecutor&					placement,
		const assets::EntryLibrary&							entries,
		const ecs::MarkRegistry&							marks,
		world::WorldPoint									low,
		glm::dvec2											size,
		const std::function<bool(world::WorldPoint point)>& seen
	) {
		std::vector<OrderThing> things;
		for (const world::ChunkCoordinate& coord : world::WorldGrid::active().chunksCovering(low, size)) {
			const assets::SpatialIndex* index = placement.getChunkIndex(coord);
			if (index == nullptr) {
				continue;
			}
			for (const assets::PlacedEntity* placed : index->queryBox(low, glm::vec2(size))) {
				if (seen && !seen(placed->point)) {
					continue;
				}
				if (std::optional<OrderThing> thing = orderThing(*placed, entries, marks)) {
					things.push_back(*thing);
				}
			}
		}
		return things;
	}

	void OrderTool::pick(OrderToolPick tool) {
		picked = tool;
		gesture.cancel();
	}

	void OrderTool::leave() {
		picked.reset();
		gesture.cancel();
	}

	std::optional<std::pair<glm::vec2, glm::vec2>> OrderTool::dragRectangle(glm::vec2 pointer, float clickDistancePx) const {
		if (!active() || !gesture.dragging(pointer, clickDistancePx)) {
			return std::nullopt;
		}
		return std::pair{*gesture.pressPoint(), pointer};
	}

} // namespace world_sim
