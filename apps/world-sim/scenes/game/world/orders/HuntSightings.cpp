#include "HuntSightings.h"

#include "BadgeClusters.h"

#include <ecs/components/Appearance.h>
#include <world/rendering/PosedSprite.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <utility>

namespace world_sim {

	std::optional<world::WorldPoint> followSighting(
		std::optional<world::WorldPoint> last, const ecs::World& world, const worldview::DrawnMovers& movers, ecs::EntityID creature,
		const PlayerSight& sight, worldview::TemplateBoundsCache& boxes, const world::GroundTurn& ground
	) {
		if (!sight.seesCreature(world, movers, creature)) {
			return last;
		}
		const auto* appearance = world.getComponent<ecs::Appearance>(creature);
		if (appearance == nullptr) {
			return last;
		}
		return worldview::spriteTop(*movers.shown(creature), *appearance, boxes, ground);
	}

	void HuntSightings::update(
		const ecs::World& world, const worldview::DrawnMovers& movers, const ecs::MarkRegistry& marks, const PlayerSight& sight,
		worldview::TemplateBoundsCache& boxes, const world::GroundTurn& ground
	) {
		if (marksVersion != marks.version()) {
			marksVersion = marks.version();
			std::erase_if(tops, [&](const auto& entry) { return !marks.marked(entry.first); });
			for (const auto& [target, mark] : marks.creatures()) {
				tops.try_emplace(*mark.creature());
			}
		}
		for (auto& [animal, top] : tops) {
			const ecs::EntityID creature = world.liveAnimals().find(animal);
			const auto*			appearance = world.getComponent<ecs::Appearance>(creature);
			if (appearance != nullptr && sight.seesCreature(world, movers, creature)) {
				top.held = worldview::spriteTop(*movers.at(creature, movers.latest()), *appearance, boxes, ground);
			}
			top.badge = followSighting(top.held, world, movers, creature, sight, boxes, ground);
		}
	}

	std::optional<world::WorldPoint> HuntSightings::lastSeen(const ecs::AnimalKey& creature) const {
		const auto found = tops.find(creature);
		return found != tops.end() ? found->second.badge : std::nullopt;
	}

	std::vector<ecs::AnimalKey> HuntSightings::heldBadgesUnder(
		glm::vec2 at, const BadgeScreen& screen, const ecs::World& world, const worldview::DrawnMovers& movers, const PlayerSight& sight
	) const {
		const float									  radius = badgeRadiusPx(screen.uiScale);
		const float									  lift = badgeLiftPx(screen.uiScale);
		std::vector<std::pair<float, ecs::AnimalKey>> hits;
		for (const auto& [creature, top] : tops) {
			if (!top.badge.has_value() || sight.seesCreature(world, movers, world.liveAnimals().find(creature))) {
				continue;
			}
			const cedar::Vec2 onScreen = screen.camera.worldToScreen(*top.badge, screen.viewportW, screen.viewportH, screen.pixelsPerMeter);
			const float		  distance = glm::length(glm::vec2(onScreen.x, onScreen.y - lift) - at);
			if (distance <= radius) {
				hits.emplace_back(distance, creature);
			}
		}
		std::ranges::sort(hits);
		std::vector<ecs::AnimalKey> creatures;
		creatures.reserve(hits.size());
		for (const auto& [distance, creature] : hits) {
			creatures.push_back(creature);
		}
		return creatures;
	}

} // namespace world_sim
