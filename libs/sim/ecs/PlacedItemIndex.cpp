#include "PlacedItemIndex.h"

#include "World.h"
#include "ColliderEntityIndex.h"
#include "components/Appearance.h"
#include "components/Packaged.h"
#include "components/Transform.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/ItemOverlays.h>
#include <assets/PartsAsset.h>

#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cstddef>
#include <limits>
#include <tuple>
#include <utility>

namespace ecs {

	ItemOutlines itemOutlines(const assets::AssetDefinition& def) {
		ItemOutlines outlines;
		if (def.parts == nullptr) {
			return outlines;
		}
		for (const assets::CollisionShape& collider : def.partsColliders) {
			outlines.collider.push_back(collider.pointsMeters);
		}
		for (const assets::AreaPolygon& polygon : assets::reservedRegion(def)) {
			outlines.reserved.push_back(polygon.outer);
		}
		for (const assets::PartPlacement& placement : def.parts->placements) {
			const assets::PartDefinition& part = def.parts->parts[placement.part];
			if (!part.flat() || part.footprint.empty()) {
				continue;
			}
			outlines.flat.push_back(assets::placedRing(part.footprint, placement.offsetMeters, placement.turnRadians));
		}
		for (const assets::ItemArea& area : def.parts->useAreas) {
			if (!area.polygons.empty()) {
				outlines.useAreas.push_back(area.polygons);
				outlines.erodedAreas.push_back(assets::erodedArea(area.polygons, assets::kLargestColonistRadiusMeters));
			}
		}
		return outlines;
	}

	ItemOutlines placedOutlines(const ItemOutlines& local, glm::vec2 position, float turnRadians) {
		// Every outline through the one turn of a shape (assets::placedRing), which nav carves the collider by as well.
		const auto place = [&](const std::vector<std::vector<glm::vec2>>& rings) {
			std::vector<std::vector<glm::vec2>> out;
			out.reserve(rings.size());
			for (const std::vector<glm::vec2>& ring : rings) {
				out.push_back(assets::placedRing(ring, position, turnRadians));
			}
			return out;
		};
		ItemOutlines out{.collider = place(local.collider), .reserved = place(local.reserved), .flat = place(local.flat)};
		for (const std::vector<assets::AreaPolygon>& area : local.useAreas) {
			out.useAreas.push_back(assets::placedArea(area, position, turnRadians));
		}
		for (const assets::StandingRegion& eroded : local.erodedAreas) {
			out.erodedAreas.push_back(assets::placedRegion(eroded, position, turnRadians));
		}
		return out;
	}

	namespace {
		void boxOf(PlacedItemIndex::Entry& entry) {
			const auto grow = [](glm::vec2& lower, glm::vec2& upper, bool& first, const std::vector<glm::vec2>& ring) {
				for (const glm::vec2 point : ring) {
					lower = first ? point : glm::min(lower, point);
					upper = first ? point : glm::max(upper, point);
					first = false;
				}
			};
			const glm::vec2 position = entry.frame.meters(entry.position);
			entry.useLower = position;
			entry.useUpper = position;
			bool firstUse = true;
			for (const std::vector<assets::AreaPolygon>& area : entry.world.useAreas) {
				for (const assets::AreaPolygon& polygon : area) {
					grow(entry.useLower, entry.useUpper, firstUse, polygon.outer);
				}
			}
			// The whole box holds the position too, so installedAt finds an item whose outlines all lie off its pivot.
			entry.lower = glm::min(entry.useLower, position);
			entry.upper = glm::max(entry.useUpper, position);
			bool first = false;
			for (const std::vector<std::vector<glm::vec2>>* rings : {&entry.world.collider, &entry.world.reserved, &entry.world.flat}) {
				for (const std::vector<glm::vec2>& ring : *rings) {
					grow(entry.lower, entry.upper, first, ring);
				}
			}
		}

		std::pair<world::WorldPoint, world::WorldPoint> worldBoxOf(const PlacedItemIndex::Entry& entry) {
			return {entry.frame.point(entry.lower), entry.frame.point(entry.upper)};
		}

		// The box round `corners` as the entry's frame has them, which near a pole is turned from the asker's.
		bool boxesMeet(const PlacedItemIndex::Entry& entry, const world::PointRing& corners) {
			glm::vec2 lower = entry.frame.meters(corners.front());
			glm::vec2 upper = lower;
			for (const world::WorldPoint& corner : corners) {
				const glm::vec2 meters = entry.frame.meters(corner);
				lower = glm::min(lower, meters);
				upper = glm::max(upper, meters);
			}
			return entry.lower.x <= upper.x && entry.upper.x >= lower.x && entry.lower.y <= upper.y && entry.upper.y >= lower.y;
		}
	} // namespace

	bool PlacedItemIndex::Key::operator<(const Key& other) const {
		return std::tie(entity, pending) < std::tie(other.entity, other.pending);
	}

	const ItemOutlines& PlacedItemIndex::outlinesOf(const std::string& defName, const assets::AssetRegistry& registry) const {
		if (registry.generation() != outlinesGeneration) {
			outlinesByDef.clear();
			outlinesGeneration = registry.generation();
		}
		const auto known = outlinesByDef.find(defName);
		if (known != outlinesByDef.end()) {
			return known->second;
		}
		const assets::AssetDefinition* def = registry.getDefinition(defName);
		return outlinesByDef.emplace(defName, def != nullptr ? itemOutlines(*def) : ItemOutlines{}).first->second;
	}

	bool PlacedItemIndex::place(Key key, const std::string& defName, world::WorldPoint position, float turnRadians, const assets::AssetRegistry& registry) {
		const auto held = entries.find(key);
		// A moved item keeps its use state until it is worked out again, so leaving one blocked spot for another is no
		// new blocking.
		UseState use = UseState::Usable;
		bool	 judged = false;
		if (held != entries.end()) {
			Entry& entry = held->second;
			entry.pass = pass;
			if (entry.defName == defName && entry.position == position && entry.turnRadians == turnRadians) {
				return false;
			}
			use = entry.use;
			judged = entry.judged;
			unlist(key, entry);
			entries.erase(held);
		}
		Entry entry{
			.entity = key.entity,
			.defName = defName,
			.position = position,
			.frame = world::Frame::at(position),
			.turnRadians = turnRadians,
			.pending = key.pending,
			.use = use,
			.judged = judged,
			.pass = pass
		};
		entry.world = placedOutlines(outlinesOf(defName, registry), entry.frame.meters(position), turnRadians);
		boxOf(entry);
		const auto [lower, upper] = worldBoxOf(entry);
		eachBucket(lower, upper, [&](BucketKey bucket) { buckets[bucket].push_back(key); });
		changed.emplace_back(lower, upper);
		entries.emplace(key, std::move(entry));
		return true;
	}

	void PlacedItemIndex::refresh(const ColliderEntityIndex& obstacles, World& world, const assets::AssetRegistry& registry) {
		++pass;
		// What changed since the last refresh stays, to be told with this one's.
		changed.erase(changed.begin(), changed.begin() + static_cast<std::ptrdiff_t>(changedAtRefresh));
		bool moved = !heldSpawns.empty();
		for (const Entry& held : heldSpawns) {
			changed.push_back(worldBoxOf(held));
		}
		heldSpawns.clear();
		// Its own record of the registry's generation: outlinesOf, read by placement between refreshes, keeps another.
		const bool reloaded = registry.generation() != registrySeen;
		registrySeen = registry.generation();
		if (reloaded) {
			for (const auto& [key, entry] : entries) {
				unlist(key, entry);
			}
			entries.clear();
			moved = true;
		}
		// The installed items are the walk ColliderEntityIndex already makes, re-read only when it found a change.
		const bool rereadInstalled = reloaded || obstacles.partsRevision() != partsSeen;
		partsSeen = obstacles.partsRevision();
		if (rereadInstalled) {
			for (const auto& [entity, item] : obstacles.placedParts()) {
				if (!outlinesOf(item.placed.defName, registry).empty()) {
					moved = place({entity, false}, item.placed.defName, item.point, item.placed.rotation, registry) || moved;
				}
			}
		}
		for (auto [entity, packaged, appearance] : world.view<Packaged, Appearance>()) {
			// A crate waiting for the player stands nowhere yet; one with a target stands at its target.
			if (!packaged.targetPosition.has_value() || outlinesOf(appearance.defName, registry).empty()) {
				continue;
			}
			const Rotation* rotation = world.getComponent<Rotation>(entity);
			const float		turn = packaged.targetRotation.value_or(rotation != nullptr ? rotation->radians : 0.0F);
			moved = place({entity, true}, appearance.defName, *packaged.targetPosition, turn, registry) || moved;
		}
		for (auto held = entries.begin(); held != entries.end();) {
			// An installed entry is kept until the installed items are read again; a pending one only while its crate is.
			if (held->second.pass == pass || (!held->first.pending && !rereadInstalled)) {
				++held;
				continue;
			}
			unlist(held->first, held->second);
			held = entries.erase(held);
			moved = true;
		}
		changedAtRefresh = changed.size();
		if (moved) {
			++revisionCount;
		}
	}

	void PlacedItemIndex::hold(const std::string& defName, world::WorldPoint position, float turnRadians, const assets::AssetRegistry& registry) {
		Entry entry{.defName = defName, .position = position, .frame = world::Frame::at(position), .turnRadians = turnRadians, .pending = true};
		entry.world = placedOutlines(outlinesOf(defName, registry), entry.frame.meters(position), turnRadians);
		boxOf(entry);
		heldSpawns.push_back(std::move(entry));
		++revisionCount;
	}

	void PlacedItemIndex::setInstalled(
		EntityID item, const std::string& defName, world::WorldPoint position, float turnRadians, const assets::AssetRegistry& registry
	) {
		if (!outlinesOf(defName, registry).empty() && place({item, false}, defName, position, turnRadians, registry)) {
			++revisionCount;
		}
	}

	void PlacedItemIndex::setTarget(
		EntityID crate, const std::string& defName, world::WorldPoint position, float turnRadians, const assets::AssetRegistry& registry
	) {
		if (outlinesOf(defName, registry).empty()) {
			return;
		}
		const bool moved = place({crate, true}, defName, position, turnRadians, registry);
		const bool cleared = std::exchange(entries.at({crate, true}).use, UseState::Usable) != UseState::Usable;
		if (moved || cleared) {
			++revisionCount;
		}
	}

	void PlacedItemIndex::takeOut(EntityID item) {
		for (const bool pending : {false, true}) {
			const auto held = entries.find({item, pending});
			if (held == entries.end()) {
				continue;
			}
			unlist(held->first, held->second);
			entries.erase(held);
			++revisionCount;
		}
	}

	// Each chunk a box meets.
	template <typename Visit> void PlacedItemIndex::eachBucket(world::WorldPoint lower, world::WorldPoint upper, Visit&& visit) {
		for (const world::ChunkCoordinate& chunk : world::WorldGrid::active().chunksCovering(lower, world::offsetExact(lower, upper))) {
			visit(chunk);
		}
	}

	void PlacedItemIndex::unlist(const Key& key, const Entry& entry) {
		const auto [lower, upper] = worldBoxOf(entry);
		changed.emplace_back(lower, upper);
		eachBucket(lower, upper, [&](BucketKey bucket) {
			std::vector<Key>& listed = buckets.at(bucket);
			std::erase_if(listed, [&key](const Key& other) { return other.entity == key.entity && other.pending == key.pending; });
			if (listed.empty()) {
				buckets.erase(bucket);
			}
		});
	}

	void PlacedItemIndex::query(const world::Frame& asked, glm::vec2 lower, glm::vec2 upper, std::vector<const Entry*>& out) const {
		const world::PointRing corners{asked.point(lower), asked.point(glm::vec2{upper.x, lower.y}), asked.point(upper), asked.point(glm::vec2{lower.x, upper.y})};
		std::vector<Key>	   found;
		for (const world::ChunkCoordinate& chunk : world::WorldGrid::active().chunksCovering(corners)) {
			if (const auto listed = buckets.find(chunk); listed != buckets.end()) {
				found.insert(found.end(), listed->second.begin(), listed->second.end());
			}
		}
		std::sort(found.begin(), found.end());
		const auto sameKey = [](const Key& left, const Key& right) { return left.entity == right.entity && left.pending == right.pending; };
		found.erase(std::unique(found.begin(), found.end(), sameKey), found.end());
		for (const Key& key : found) {
			const Entry& entry = entries.at(key);
			if (boxesMeet(entry, corners)) {
				out.push_back(&entry);
			}
		}
		for (const Entry& held : heldSpawns) {
			if (boxesMeet(held, corners)) {
				out.push_back(&held);
			}
		}
	}

	const PlacedItemIndex::Entry* PlacedItemIndex::installedAt(world::WorldPoint position) const {
		std::vector<const Entry*> near;
		query(world::Frame::at(position), {0.0F, 0.0F}, {0.0F, 0.0F}, near);
		for (const Entry* entry : near) {
			if (!entry->pending && entry->entity != kInvalidEntity && entry->position == position) {
				return entry;
			}
		}
		return nullptr;
	}

	std::optional<UseState> PlacedItemIndex::setUse(EntityID entity, bool pending, UseState use, assets::StandingRegion standing, bool reachesUnexplored) {
		const auto found = entries.find({entity, pending});
		if (found == entries.end()) {
			return std::nullopt;
		}
		Entry& entry = found->second;
		// Nothing was known before the first judgement (a load, a reload, a new item), so it changes nothing.
		const std::optional<UseState> before = entry.judged ? std::optional<UseState>(entry.use) : std::nullopt;
		if (entry.use != use) {
			++revisionCount;
		}
		entry.use = use;
		entry.judged = true;
		entry.reachesUnexplored = reachesUnexplored;
		entry.standing = std::move(standing);
		return before;
	}

	const PlacedItemIndex::Entry* PlacedItemIndex::find(EntityID entity) const {
		const auto installed = entries.find({entity, false});
		if (installed != entries.end()) {
			return &installed->second;
		}
		const auto pending = entries.find({entity, true});
		return pending != entries.end() ? &pending->second : nullptr;
	}

	float metersFromItem(const PlacedItemIndex::Entry& item, world::WorldPoint point) {
		const glm::vec2 asked = item.frame.meters(point);
		float			nearest = std::numeric_limits<float>::infinity();
		const auto		measure = [asked, &nearest](const std::vector<glm::vec2>& ring) {
			 bool inside = false;
			 for (std::size_t index = 0, before = ring.size() - 1; index < ring.size(); before = index++) {
				 const glm::vec2 start = ring[before];
				 const glm::vec2 edge = ring[index] - start;
				 const glm::vec2 from = asked - start;
				 if ((start.y > asked.y) != (ring[index].y > asked.y) && from.x < edge.x * from.y / edge.y) {
					 inside = !inside;
				 }
				 const float squared = glm::dot(edge, edge);
				 const float along = squared > 0.0F ? glm::clamp(glm::dot(from, edge) / squared, 0.0F, 1.0F) : 0.0F;
				 nearest = std::min(nearest, glm::length(from - edge * along));
			 }
			 nearest = inside ? 0.0F : nearest;
		};
		std::ranges::for_each(item.world.collider, measure);
		std::ranges::for_each(item.world.flat, measure);
		for (const std::vector<assets::AreaPolygon>& area : item.world.useAreas) {
			std::ranges::for_each(area, measure, &assets::AreaPolygon::outer);
		}
		return nearest;
	}

} // namespace ecs
