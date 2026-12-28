#include "OrderTool.h"

#include "HuntSightings.h"
#include "MarkOrder.h"

#include "scenes/game/world/selection/SelectionSystem.h"

#include <assets/AssetRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <ecs/EntityPosition.h>
#include <ecs/SpawnedThings.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/WildAnimal.h>
#include <world/coordinates/CornerBox.h>

#include <glm/common.hpp>
#include <glm/vector_relational.hpp>

#include <algorithm>
#include <variant>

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

	std::size_t applyOrder(const ecs::World& world, ecs::MarkRegistry& marks, const OrderPlan& plan, double now) {
		std::size_t changed = 0;
		for (const OrderThing& thing : plan.things) {
			if (plan.change == OrderChange::Unmark) {
				changed += marks.unmark(thing.target) ? 1U : 0U;
				continue;
			}
			if (const auto* creature = std::get_if<ecs::AnimalKey>(&thing.target)) {
				const ecs::EntityID entity = world.liveAnimals().find(*creature);
				if (entity == ecs::kInvalidEntity) {
					continue;
				}
				marks.markCreature(thing.kind, *creature, thing.defNameId, ecs::placeOf(world, entity), now);
			} else {
				marks.mark(thing.kind, thing.defNameId, thing.point, now);
			}
			++changed;
		}
		return changed;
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

	OrderBox OrderBox::between(const world::Frame& frame, world::WorldPoint corner, world::WorldPoint opposite) {
		const glm::dvec2 one = frame.metersExact(corner);
		const glm::dvec2 other = frame.metersExact(opposite);
		return {.frame = frame, .low = glm::min(one, other), .high = glm::max(one, other)};
	}

	OrderBox OrderBox::round(world::WorldPoint middle, double meters) {
		return {.frame = world::Frame::at(middle), .low = glm::dvec2(-meters), .high = glm::dvec2(meters)};
	}

	bool OrderBox::holds(world::WorldPoint point) const {
		constexpr double kRoundingMeters = 0.001;
		if (!frame.reaches(point)) {
			return false;
		}
		const glm::dvec2 at = frame.metersExact(point);
		return glm::all(glm::greaterThanEqual(at, low - kRoundingMeters)) && glm::all(glm::lessThanEqual(at, high + kRoundingMeters));
	}

	world::PointRing OrderBox::corners() const {
		return {frame.point(low), frame.point(glm::dvec2(high.x, low.y)), frame.point(high), frame.point(glm::dvec2(low.x, high.y))};
	}

	std::optional<OrderThing> orderThing(const OrderWorld& from, world::WorldPoint point, const assets::PlacedEntity& placed) {
		const assets::EntryHandle<assets::MarkEntry> kind = markKindOf(from.entries, from.registry, placed.defName, MarkTargetType::Placed);
		if (!kind.valid()) {
			return std::nullopt;
		}
		const uint32_t		defNameId = from.registry.getDefNameId(placed.defName);
		const ecs::PlaceKey target = ecs::placeKey(point, defNameId);
		return OrderThing{
			.target = target,
			.defNameId = defNameId,
			.point = point,
			.kind = kind,
			.noun = &from.registry.getDefinition(placed.defName)->noun,
			.mark = from.marks.find(target),
		};
	}

	std::optional<OrderThing> orderCreature(const OrderWorld& from, const ecs::AnimalKey& creature) {
		const ecs::EntityID				 entity = from.world.liveAnimals().find(creature);
		const auto*						 appearance = from.world.getComponent<ecs::Appearance>(entity);
		const ecs::Mark*				 mark = from.marks.find(creature);
		uint32_t						 defNameId = 0;
		std::optional<world::WorldPoint> point;
		if (appearance != nullptr && from.sight.seesCreature(from.world, from.movers, entity)) {
			defNameId = from.registry.getDefNameId(appearance->defName);
			point = from.movers.shown(entity)->place;
		} else if (mark != nullptr && mark->owner() == ecs::MarkOwner::Player && from.sightings != nullptr) {
			defNameId = mark->defNameId;
			point = from.sightings->lastSeen(creature);
		}
		if (!point.has_value()) {
			return std::nullopt;
		}
		const std::string&							 defName = from.registry.getDefName(defNameId);
		const assets::EntryHandle<assets::MarkEntry> kind = markKindOf(from.entries, from.registry, defName, MarkTargetType::Creature);
		if (!kind.valid()) {
			return std::nullopt;
		}
		return OrderThing{
			.target = creature,
			.defNameId = defNameId,
			.point = *point,
			.kind = kind,
			.noun = &from.registry.getDefinition(defName)->noun,
			.mark = mark,
		};
	}

	std::vector<OrderThing> placedOrderThings(const OrderWorld& from, const OrderBox& box) {
		std::vector<OrderThing> things;
		const auto				take = [&](world::WorldPoint point, const assets::PlacedEntity& placed) {
			   if (!box.holds(point) || !from.sight.hasSeen(point)) {
				   return;
			   }
			   if (std::optional<OrderThing> thing = orderThing(from, point, placed)) {
				   things.push_back(*thing);
			   }
		};
		const world::CornerBox around = world::boxRound(box.corners());
		for (const assets::PlacementExecutor::PlacedHit& hit : from.placement.placedIn(around.low, glm::vec2(around.size))) {
			take(hit.point, *hit.entity);
		}
		for (const ecs::SpawnedHarvestables::Entry& each : from.spawned.all()) {
			take(each.point, each.placed);
		}
		return things;
	}

	std::vector<OrderThing> creatureOrderThings(const OrderWorld& from, const OrderBox& box) {
		std::vector<OrderThing> things;
		const auto				take = [&](const ecs::AnimalKey& creature) {
			 if (std::optional<OrderThing> thing = orderCreature(from, creature); thing.has_value() && box.holds(thing->point)) {
				 things.push_back(*thing);
			 }
		};
		for (auto [entity, animal] : from.world.view<ecs::WildAnimal>()) {
			// A creature is looked at only when its feet, or the badge the player last saw it under, may be in the box.
			const std::optional<worldview::DrawnMover> shown = from.movers.shown(entity);
			if ((shown.has_value() && box.holds(shown->place)) ||
				(from.sightings != nullptr && from.sightings->lastSeen(animal.key).has_value())) {
				take(animal.key);
			}
		}
		for (const auto& [target, mark] : from.marks.creatures()) {
			if (from.world.liveAnimals().find(*mark.creature()) == ecs::kInvalidEntity) {
				take(*mark.creature());
			}
		}
		return things;
	}

	std::vector<OrderThing> orderThingsIn(const OrderWorld& from, const OrderBox& box) {
		std::vector<OrderThing> things = placedOrderThings(from, box);
		std::vector<OrderThing> creatures = creatureOrderThings(from, box);
		things.insert(things.end(), creatures.begin(), creatures.end());
		return things;
	}

	std::vector<OrderThing> orderThingsUnder(
		const OrderWorld& from, std::span<const ecs::EntityID> animals, std::span<const ecs::AnimalKey> heldBadges,
		std::span<const ThingUnder> placed
	) {
		std::vector<OrderThing> under;
		const auto				take = [&](const ecs::AnimalKey& creature) {
			 if (std::optional<OrderThing> thing = orderCreature(from, creature)) {
				 under.push_back(*thing);
			 }
		};
		std::ranges::for_each(heldBadges, take);
		for (const ecs::EntityID entity : animals) {
			if (const auto* animal = from.world.getComponent<ecs::WildAnimal>(entity)) {
				take(animal->key);
			}
		}
		for (const ThingUnder& clicked : placed) {
			if (std::optional<OrderThing> thing = orderThing(from, clicked.point, clicked.placed)) {
				under.push_back(*thing);
			}
		}
		return under;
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
