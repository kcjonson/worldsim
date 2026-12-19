#include "ColliderEntityIndex.h"

#include "World.h"
#include "components/AgentRadius.h"
#include "components/Appearance.h"
#include "components/Packaged.h"
#include "components/Transform.h"

#include "nav/NavInputBuilder.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>

#include <algorithm>
#include <utility>
#include <ecs/components/Location.h>
#include <ecs/EntityPosition.h>

namespace ecs {

	namespace {
		// What the collider's outline is built from (nav::placedObstacleOutline).
		bool sameObstacle(const assets::PlacedEntity& left, const assets::PlacedEntity& right) {
			return left.defName == right.defName && left.position == right.position && left.rotation == right.rotation &&
				   left.scale == right.scale && left.traits.ageClass == right.traits.ageClass;
		}

		bool collidesAtAnyAge(const assets::AssetDefinition* def) {
			if (def == nullptr) {
				return false;
			}
			if (!def->partsColliders.empty()) {
				return true;
			}
			for (std::size_t ageClass = 0; ageClass < def->collisions.size(); ++ageClass) {
				if (def->collisions[ageClass].blocks()) {
					return true;
				}
			}
			return false;
		}
	} // namespace

	assets::PlacedEntity spawnedPlacement(const World& world, EntityID entity, glm::vec2 position, const Appearance& appearance) {
		assets::PlacedEntity placed;
		placed.defName = appearance.defName;
		placed.position = position;
		placed.scale = appearance.scale;
		placed.traits = appearance.traits;
		if (const Rotation* rotation = world.getComponent<Rotation>(entity); rotation != nullptr) {
			placed.rotation = rotation->radians;
		}
		return placed;
	}

	const ColliderEntityIndex::DefSeen& ColliderEntityIndex::defOf(EntityID entity, const std::string& defName, const assets::AssetRegistry& registry) {
		auto [known, inserted] = defsSeen.try_emplace(entity);
		if (inserted || known->second.defName != defName) {
			const assets::AssetDefinition* def = registry.getDefinition(defName);
			known->second.defName = defName;
			known->second.collides = collidesAtAnyAge(def);
			known->second.parts = def != nullptr && def->parts != nullptr;
		}
		known->second.pass = pass;
		return known->second;
	}

	ColliderEntityIndex::Changes ColliderEntityIndex::refresh(World& world, const assets::AssetRegistry& registry) {
		++pass;
		std::map<EntityID, Entry> current;
		std::map<EntityID, Entry> currentParts;
		for (auto [entity, positionLocation, appearance] : world.view<Location, Appearance>()) {
			const glm::vec2 position = ecs::playFrameMeters(positionLocation.point);
			// A mover is never an obstacle, and a packaged thing is not installed: it is carried or waits
			// to be placed, and leaves the mesh until it is.
			if (world.getComponent<AgentRadius>(entity) != nullptr || world.getComponent<Packaged>(entity) != nullptr) {
				continue;
			}
			const DefSeen& seen = defOf(entity, appearance.defName, registry);
			if (seen.parts) {
				Entry item{.entity = entity};
				item.placed.defName = appearance.defName;
				item.placed.position = position;
				if (const Rotation* rotation = world.getComponent<Rotation>(entity); rotation != nullptr) {
					item.placed.rotation = rotation->radians;
				}
				currentParts.emplace(entity, std::move(item));
			}
			if (!seen.collides) {
				continue;
			}
			const assets::AssetDefinition* def = registry.getDefinition(appearance.defName);
			if (def == nullptr || nav::placedObstacleColliders(*def, appearance.traits.ageClass).empty()) {
				continue;
			}
			current.emplace(entity, Entry{.entity = entity, .placed = spawnedPlacement(world, entity, position, appearance)});
		}

		Changes changes;
		auto	before = entries.begin();
		auto	now = current.begin();
		while (before != entries.end() || now != current.end()) {
			if (now == current.end() || (before != entries.end() && before->first < now->first)) {
				changes.removed.push_back(std::move(before->second));
				++before;
			} else if (before == entries.end() || now->first < before->first) {
				changes.added.push_back(now->second);
				++now;
			} else {
				if (!sameObstacle(before->second.placed, now->second.placed)) {
					changes.removed.push_back(std::move(before->second));
					changes.added.push_back(now->second);
				}
				++before;
				++now;
			}
		}
		entries = std::move(current);
		if (!changes.removed.empty() || !changes.added.empty()) {
			++revisionCount;
		}
		const bool partsChanged =
			currentParts.size() != partsItems.size() ||
			!std::equal(currentParts.begin(), currentParts.end(), partsItems.begin(), [](const auto& now, const auto& before) {
				return now.first == before.first && sameObstacle(now.second.placed, before.second.placed);
			});
		if (partsChanged) {
			partsItems = std::move(currentParts);
			++partsRevisionCount;
		}
		std::erase_if(defsSeen, [this](const auto& known) { return known.second.pass != pass; });
		return changes;
	}

	const ColliderEntityIndex::Entry* ColliderEntityIndex::find(EntityID entity) const {
		const auto it = entries.find(entity);
		return it != entries.end() ? &it->second : nullptr;
	}

	void ColliderEntityIndex::queryBox(world::WorldPoint low, glm::vec2 size, std::vector<const Entry*>& out) const {
		for (const auto& held : entries) {
			const glm::vec2 at = world::offset(low, held.second.placed.point());
			if (at.x >= 0.0F && at.x <= size.x && at.y >= 0.0F && at.y <= size.y) {
				out.push_back(&held.second);
			}
		}
	}

} // namespace ecs
