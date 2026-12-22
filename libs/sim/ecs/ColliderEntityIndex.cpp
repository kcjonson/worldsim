#include "ColliderEntityIndex.h"

#include "World.h"
#include "components/AgentRadius.h"
#include "components/Appearance.h"
#include "components/Location.h"
#include "components/Packaged.h"
#include "components/Transform.h"

#include "nav/NavInputBuilder.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <world/coordinates/WorldGrid.h>

#include <algorithm>
#include <utility>

namespace ecs {

	namespace {
		// What the collider's outline is built from (nav::placedObstacleOutline).
		bool sameObstacle(const ColliderEntityIndex::Entry& left, const ColliderEntityIndex::Entry& right) {
			return left.placed.defName == right.placed.defName && left.point == right.point &&
				   left.placed.rotation == right.placed.rotation && left.placed.scale == right.placed.scale &&
				   left.placed.traits.ageClass == right.placed.traits.ageClass;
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

	assets::PlacedEntity spawnedPlacement(const World& world, EntityID entity, world::WorldPoint point, const Appearance& appearance) {
		assets::PlacedEntity placed;
		placed.defName = appearance.defName;
		placed.offset = assets::ChunkOffset::of(point);
		placed.scale = appearance.scale;
		placed.traits = appearance.traits;
		if (const Rotation* rotation = world.getComponent<Rotation>(entity); rotation != nullptr) {
			placed.rotation = rotation->radians;
		}
		return placed;
	}

	const ColliderEntityIndex::DefSeen& ColliderEntityIndex::defOf(EntityID entity, const std::string& defName, const assets::AssetRegistry& registry, bool registryMoved) {
		auto [known, inserted] = defsSeen.try_emplace(entity);
		if (inserted || registryMoved || known->second.defName != defName) {
			const assets::AssetDefinition* def = registry.getDefinition(defName);
			known->second.defName = defName;
			known->second.collides = collidesAtAnyAge(def);
			known->second.parts = def != nullptr && def->parts != nullptr;
		}
		known->second.pass = pass;
		return known->second;
	}

	bool ColliderEntityIndex::keepEntry(std::map<EntityID, Entry>& items, Entry&& made, std::vector<Entry>* removed, std::vector<Entry>* added) {
		const auto [held, inserted] = items.try_emplace(made.entity);
		if (!inserted && sameObstacle(held->second, made)) {
			// What else the entry carries follows the entity, as a rebuilt entry would, without counting as a change.
			held->second.placed.traits = made.placed.traits;
			return false;
		}
		if (!inserted && removed != nullptr) {
			removed->push_back(std::move(held->second));
		}
		if (added != nullptr) {
			added->push_back(made);
		}
		held->second = std::move(made);
		return true;
	}

	ColliderEntityIndex::Changes ColliderEntityIndex::refresh(World& world, const assets::AssetRegistry& registry) {
		++pass;
		// The entries are kept in place and only what differs from them is made, so a refresh that finds nothing
		// changed allocates nothing. Each entry or parts item the walk confirms is counted; when the counts fall short of
		// what is held, the rest are of entities the walk passed by (gone, a mover, packaged) and leave.
		const bool	registryMoved = registry.generation() != registryGeneration;
		registryGeneration		  = registry.generation();
		Changes		changes;
		bool		partsChanged = false;
		std::size_t entriesSeen	 = 0;
		std::size_t partsSeen	 = 0;
		std::size_t defsStamped	 = 0;
		// Each entity is asked for three components: the pools are looked up once.
		const ComponentPool<AgentRadius>* movers	= world.poolOf<AgentRadius>();
		const ComponentPool<Packaged>*	  packed	= world.poolOf<Packaged>();
		const ComponentPool<Rotation>*	  rotations = world.poolOf<Rotation>();
		for (auto [entity, location, appearance] : world.view<Location, Appearance>()) {
			// A mover is never an obstacle, and a packaged thing is not installed: it is carried or waits
			// to be placed, and leaves the mesh until it is.
			if ((movers != nullptr && movers->has(entity)) || (packed != nullptr && packed->has(entity))) {
				continue;
			}
			const DefSeen& seen = defOf(entity, appearance.defName, registry, registryMoved);
			++defsStamped;
			const Rotation* rotation = rotations != nullptr ? rotations->get(entity) : nullptr;
			const float		radians	 = rotation != nullptr ? rotation->radians : 0.0F;
			if (seen.parts) {
				const auto held = partsItems.find(entity);
				if (held == partsItems.end() || held->second.point != location.point || held->second.placed.defName != appearance.defName ||
					held->second.placed.rotation != radians) {
					Entry item{.entity = entity, .point = location.point};
					item.placed.defName	 = appearance.defName;
					item.placed.offset	 = assets::ChunkOffset::of(location.point);
					item.placed.rotation = radians;
					partsChanged		 = keepEntry(partsItems, std::move(item), nullptr, nullptr) || partsChanged;
				}
				++partsSeen;
			} else if (const auto stale = partsItems.find(entity); stale != partsItems.end()) {
				// Its def is no parts def now.
				partsItems.erase(stale);
				partsChanged = true;
			}
			const auto held = entries.find(entity);
			const bool same = held != entries.end() && !registryMoved && held->second.point == location.point &&
							  held->second.placed.defName == appearance.defName && held->second.placed.rotation == radians &&
							  held->second.placed.scale == appearance.scale && held->second.placed.traits == appearance.traits;
			if (same) {
				++entriesSeen;
				continue;
			}
			const assets::AssetDefinition* def = seen.collides ? registry.getDefinition(appearance.defName) : nullptr;
			if (def == nullptr || nav::placedObstacleColliders(*def, appearance.traits.ageClass).empty()) {
				// Held until now: it leaves.
				if (held != entries.end()) {
					changes.removed.push_back(std::move(held->second));
					entries.erase(held);
				}
				continue;
			}
			static_cast<void>(keepEntry(
				entries, Entry{.entity = entity, .point = location.point, .placed = spawnedPlacement(world, entity, location.point, appearance)},
				&changes.removed, &changes.added
			));
			++entriesSeen;
		}

		// Whatever the walk did not confirm belongs to an entity it passed by: its def was not looked up this pass.
		const auto passedBy = [this](EntityID entity) {
			const auto known = defsSeen.find(entity);
			return known == defsSeen.end() || known->second.pass != pass;
		};
		if (entriesSeen != entries.size()) {
			for (auto held = entries.begin(); held != entries.end();) {
				if (passedBy(held->first)) {
					changes.removed.push_back(std::move(held->second));
					held = entries.erase(held);
				} else {
					++held;
				}
			}
		}
		if (partsSeen != partsItems.size()) {
			partsChanged = std::erase_if(partsItems, [&passedBy](const auto& held) { return passedBy(held.first); }) > 0 || partsChanged;
		}
		if (defsStamped != defsSeen.size()) {
			std::erase_if(defsSeen, [this](const auto& known) { return known.second.pass != pass; });
		}

		// Reported in entity order, as one diff of the old entries against the new would list them.
		const auto byEntity = [](const Entry& left, const Entry& right) { return left.entity < right.entity; };
		std::sort(changes.removed.begin(), changes.removed.end(), byEntity);
		std::sort(changes.added.begin(), changes.added.end(), byEntity);
		if (!changes.removed.empty() || !changes.added.empty()) {
			++revisionCount;
			indexByChunk();
		}
		if (partsChanged) {
			++partsRevisionCount;
		}
		return changes;
	}

	void ColliderEntityIndex::indexByChunk() {
		byChunk.clear();
		const world::WorldGrid& grid = world::WorldGrid::active();
		for (const auto& [entity, entry] : entries) {
			byChunk[grid.cell(entry.point, kChunkCell)].push_back(&entry);
		}
	}

	const ColliderEntityIndex::Entry* ColliderEntityIndex::find(EntityID entity) const {
		const auto it = entries.find(entity);
		return it != entries.end() ? &it->second : nullptr;
	}

	void ColliderEntityIndex::queryBox(world::WorldPoint low, glm::vec2 size, std::vector<const Entry*>& out) const {
		if (byChunk.empty()) {
			return;
		}
		// The chunks are found exactly and the test is the float offset: a point the offset's rounding puts on the
		// box's edge may stand a hair past it, in a chunk beside the box's, so the chunks are read a centimetre wider.
		constexpr double  kChunkSlackMeters = 0.01;
		const std::size_t first				= out.size();
		std::size_t		  chunksRead		= 0;
		world::WorldGrid::active().eachCellCovering(
			low + glm::dvec2(-kChunkSlackMeters), glm::dvec2(size) + glm::dvec2(2.0 * kChunkSlackMeters), kChunkCell,
			[&](const world::WorldCell& chunk) {
				const auto held = byChunk.find(chunk);
				if (held == byChunk.end()) {
					return true;
				}
				++chunksRead;
				for (const Entry* entry : held->second) {
					const glm::vec2 at = world::offset(low, entry->point);
					if (at.x >= 0.0F && at.x <= size.x && at.y >= 0.0F && at.y <= size.y) {
						out.push_back(entry);
					}
				}
				return true;
			}
		);
		if (chunksRead > 1) {
			std::sort(out.begin() + static_cast<std::ptrdiff_t>(first), out.end(), [](const Entry* left, const Entry* right) {
				return left->entity < right->entity;
			});
		}
	}

} // namespace ecs
