#include "GoalTaskRegistry.h"

#include "Ownership.h"
#include "UniqueItems.h"
#include "World.h"
#include "components/Inventory.h"
#include "components/Packaged.h"
#include "components/StructureBlueprint.h"
#include "components/WorkQueue.h"
#include "systems/StripSystem.h"

#include "nav/NavInputBuilder.h"
#include <assets/AssetRegistry.h>
#include <assets/PriorityConfig.h>
#include <assets/RecipeRegistry.h>
#include <assets/placement/SpatialIndex.h>
#include <construction/ItemClearance.h>
#include <construction/StructureFrame.h>
#include <core/Vec2d.h>
#include <core/Vec2i64.h>
#include <polygon/Region.h>
#include <predicates/Predicates.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <iterator>
#include <limits>

namespace ecs {

	namespace {

		uint64_t needHash(uint64_t root, uint32_t item) {
			const uint64_t hash = (root * 0x9E3779B97F4A7C15ULL) ^ uint64_t{item};
			return hash ^ (hash >> 29);
		}

		/// The level of `item` in `container` as the colony may stock it. A packaged storage container is being moved: it takes
		/// nothing until it is placed again. The colony stocks no container that is somebody's.
		std::optional<StorageLevel>
		stockedLevel(const World& world, EntityID container, uint32_t item, std::optional<CategoryTotals>* totals = nullptr) {
			if (world.hasComponent<Packaged>(container) || ownerOf(world, container) != kInvalidEntity) {
				return std::nullopt;
			}
			return storageLevelOf(world, assets::AssetRegistry::Get(), container, item, totals);
		}

		uint32_t leftOf(
			const RootNeed& need, const ClaimIndex& claims, uint64_t root, uint32_t item, NeedBasis basis, ClaimExclusion self, const Task* his
		) {
			if (need.left(basis) == 0) {
				return 0;
			}
			const uint32_t ofItem = need.storage.has_value() ? 0U : claims.inFlight(root, item, self);
			return need.left(
				basis,
				need.storage.has_value() ? arrivingAt(claims, assets::AssetRegistry::Get(), *need.storage, root, item, self, his)
										 : Moving{.ofItem = ofItem, .ofCategory = ofItem}
			);
		}

	} // namespace

	MarkedFor markedFor(const GoalTask& goal) {
		return goal.marked.has_value() ? goal.marked->purpose : MarkedFor::Player;
	}

	int16_t markBonusOf(const GoalTask& goal) {
		if (goal.type != GoalType::Marked) {
			return 0;
		}
		switch (markedFor(goal)) {
			case MarkedFor::Player:
				return assets::PriorityConfig::Get().getMarkBonus();
			case MarkedFor::Doorway:
				return assets::PriorityConfig::Get().getDoorwayBonus();
			case MarkedFor::BuildSite:
			case MarkedFor::FloorRemoval:
			case MarkedFor::Field:
			case MarkedFor::Placement:
				break;
		}
		return 0;
	}

	std::optional<MarkedPlaceGroup> MarkedPlaceGroup::of(const GoalTask& goal) {
		const auto* place = goal.marked.has_value() ? std::get_if<PlaceKey>(&goal.marked->key) : nullptr;
		return place != nullptr
				   ? std::optional(MarkedPlaceGroup{.defNameId = place->defNameId, .purpose = markedFor(goal)})
				   : std::nullopt;
	}

	uint32_t craftStationNeed(World& world, EntityID station, uint32_t itemDefNameId) {
		const auto*		   queue = world.getComponent<WorkQueue>(station);
		const CraftingJob* job = queue != nullptr ? queue->getNextJob() : nullptr;
		const auto*		   recipe = job != nullptr ? assets::RecipeRegistry::Get().getRecipe(job->recipeDefName) : nullptr;
		if (recipe == nullptr) {
			return 0;
		}
		// A unit that hasn't settled wants each material it may settle on, and the first to be brought settles it.
		const bool	   open = job->material() == 0 && std::ranges::find(job->openMaterials, itemDefNameId) != job->openMaterials.end();
		const uint32_t wanted = recipe->countOf(itemDefNameId, open ? itemDefNameId : job->material());
		const auto*	   store = wanted > 0 ? world.getComponent<Inventory>(station) : nullptr;
		const uint32_t held = store != nullptr ? sharedQuantity(world, *store, assets::AssetRegistry::Get().getDefName(itemDefNameId)) : 0U;
		return wanted > held ? wanted - held : 0U;
	}

	FootprintBounds::FootprintBounds(const world::PointRing& footprintRing, std::span<const world::PointRing> footprintHoles) {
		if (footprintRing.empty()) {
			return;
		}
		// Wound counter-clockwise first, so the frame is anchored at the stored ring's first vertex.
		ring = footprintRing;
		if (geometry::windingOrder(construction::ringFrame(ring).millimeters(ring)) == geometry::Winding::Clockwise) {
			std::ranges::reverse(ring);
		}
		frame = construction::ringFrame(ring);
		millimeters.outer = frame.millimeters(ring);
		holes.assign(footprintHoles.begin(), footprintHoles.end());
		for (world::PointRing& hole : holes) {
			if (geometry::windingOrder(frame.millimeters(hole)) == geometry::Winding::CounterClockwise) {
				std::ranges::reverse(hole);
			}
			millimeters.holes.push_back(frame.millimeters(hole));
		}
		lowest = millimeters.outer.front();
		highest = millimeters.outer.front();
		for (const geometry::Vec2i64& corner : millimeters.outer) {
			lowest = {std::min(lowest.x, corner.x), std::min(lowest.y, corner.y)};
			highest = {std::max(highest.x, corner.x), std::max(highest.y, corner.y)};
		}
	}

	bool FootprintBounds::contains(const world::WorldPoint& position) const {
		if (millimeters.outer.empty() || !frame.reaches(position)) {
			return false;
		}
		const geometry::Vec2i64 point = frame.millimeters(position);
		if (point.x < lowest.x || point.x > highest.x || point.y < lowest.y || point.y > highest.y) {
			return false;
		}
		return geometry::pointInRegion(point, millimeters) != geometry::PointInPolygon::Outside;
	}

	bool anyFootprintContains(std::span<const FootprintBounds> sites, const world::WorldPoint& position) {
		return std::any_of(sites.begin(), sites.end(), [&position](const FootprintBounds& site) { return site.contains(position); });
	}

	world::WorldPoint FootprintBounds::interiorPoint() const {
		if (millimeters.outer.size() < 3) {
			return frame.point(lowest);
		}
		const geometry::Vec2d inside = geometry::interiorPoint(millimeters);
		const auto			  millimetersPerMeter = static_cast<double>(geometry::kMillimetersPerMeter);
		return frame.point(glm::dvec2{inside.x / millimetersPerMeter, inside.y / millimetersPerMeter});
	}

	world::WorldPoint FootprintBounds::nearestOutside(const world::WorldPoint& position, float margin) const {
		if (millimeters.outer.size() < 3 || !frame.reaches(position)) {
			return position;
		}
		const geometry::Vec2i64 point = frame.millimeters(position);
		const auto				reach = static_cast<std::int64_t>(std::ceil(margin * static_cast<float>(geometry::kMillimetersPerMeter)));
		if (point.x < lowest.x - reach || point.x > highest.x + reach || point.y < lowest.y - reach || point.y > highest.y + reach) {
			return position;
		}
		struct Edge {
			double		distanceMm;
			double		along;
			const geometry::Ring* corners;
			std::size_t start;
		};
		std::vector<Edge> edges;
		edges.reserve(millimeters.outer.size());
		for (const geometry::Ring& corners : geometry::RegionRings{millimeters}) {
			for (std::size_t index = 0; index < corners.size(); ++index) {
				const geometry::SegmentPoint nearest =
					geometry::closestOnSegment(point, corners[index], corners[(index + 1) % corners.size()]);
				edges.push_back({nearest.distanceMm, nearest.t, &corners, index});
			}
		}
		// Of two as near, the one that comes first in the outline, the holes after it.
		std::ranges::stable_sort(edges, {}, &Edge::distanceMm);
		const auto millimetersPerMeter = static_cast<double>(geometry::kMillimetersPerMeter);
		const double marginMm = static_cast<double>(margin) * millimetersPerMeter;
		// Outside by less than the margin is pushed too: a pile dropped there would lie across the edge.
		if (edges.front().distanceMm >= marginMm && !contains(position)) {
			return position;
		}
		// The ring is counter-clockwise and its holes clockwise, so the outside lies to the right of each edge.
		const auto outwardNormal = [](const geometry::Ring& corners, std::size_t start) {
			const geometry::Vec2i64& from = corners[start];
			const geometry::Vec2i64& to = corners[(start + 1) % corners.size()];
			const double			 edgeX = static_cast<double>(to.x - from.x);
			const double			 edgeY = static_cast<double>(to.y - from.y);
			const double			 edgeLength = std::sqrt(edgeX * edgeX + edgeY * edgeY);
			return glm::dvec2{edgeY / edgeLength, -edgeX / edgeLength};
		};
		const auto pastEdge = [&](const Edge& edge) {
			const geometry::Ring&	 corners = *edge.corners;
			const geometry::Vec2i64& from = corners[edge.start];
			const geometry::Vec2i64& to = corners[(edge.start + 1) % corners.size()];
			const double edgeX = static_cast<double>(to.x - from.x);
			const double edgeY = static_cast<double>(to.y - from.y);
			const double spotX = static_cast<double>(from.x) + edgeX * edge.along;
			const double spotY = static_cast<double>(from.y) + edgeY * edge.along;
			// The push is the boundary's outward direction at the spot: the edge's normal along its interior,
			// and at a vertex the bisector of the two edges meeting there, which leaves a reflex corner into
			// its notch and a convex one diagonally.
			const double edgeLength = std::sqrt(edgeX * edgeX + edgeY * edgeY);
			const double alongMm = edge.along * edgeLength;
			glm::dvec2	 push = outwardNormal(corners, edge.start);
			if (alongMm <= 1.0 || edgeLength - alongMm <= 1.0) {
				const std::size_t other = alongMm <= 1.0 ? (edge.start + corners.size() - 1) % corners.size() : (edge.start + 1) % corners.size();
				const glm::dvec2  bisector = push + outwardNormal(corners, other);
				if (glm::length(bisector) > 1e-6) {
					push = glm::normalize(bisector);
				}
			}
			const double pastX = spotX + push.x * marginMm;
			const double pastY = spotY + push.y * marginMm;
			return frame.point(glm::dvec2{pastX / millimetersPerMeter, pastY / millimetersPerMeter});
		};
		for (const Edge& edge : edges) {
			const world::WorldPoint out = pastEdge(edge);
			if (!contains(out)) {
				return out;
			}
		}
		return pastEdge(edges.front());
	}

	float FootprintBounds::metersToEdge(const world::WorldPoint& position) const {
		double nearestMm = std::numeric_limits<double>::infinity();
		if (frame.reaches(position)) {
			const geometry::Vec2i64 point = frame.millimeters(position);
			for (const geometry::Ring& corners : geometry::RegionRings{millimeters}) {
				for (std::size_t index = 0; index < corners.size(); ++index) {
					nearestMm = std::min(nearestMm, geometry::closestOnSegment(point, corners[index], corners[(index + 1) % corners.size()]).distanceMm);
				}
			}
		}
		return static_cast<float>(nearestMm / static_cast<double>(geometry::kMillimetersPerMeter));
	}

	bool FootprintBounds::overlappedBy(const assets::AssetRegistry& registry, world::WorldPoint at, const assets::PlacedEntity& placed) const {
		if (contains(at)) {
			return true;
		}
		if (millimeters.outer.size() < 3 || !frame.reaches(at)) {
			return false;
		}
		// Rounded up: a box a millimetre too wide only costs a polygon test.
		const auto				reachMm = static_cast<std::int64_t>(std::ceil(nav::placedObstacleReachMeters(registry) * 1000.0F));
		const geometry::Vec2i64 place = frame.millimeters(at);
		if (place.x < lowest.x - reachMm || place.x > highest.x + reachMm || place.y < lowest.y - reachMm || place.y > highest.y + reachMm) {
			return false;
		}
		const assets::AssetDefinition* def = registry.getDefinition(placed.defName);
		if (def == nullptr) {
			return false;
		}
		const auto metersOf = [](const geometry::Ring& corners) {
			std::vector<glm::vec2> ringMeters;
			ringMeters.reserve(corners.size());
			for (const geometry::Vec2i64& corner : corners) {
				const auto meters = geometry::dequantize(corner);
				ringMeters.emplace_back(meters.x, meters.y);
			}
			return ringMeters;
		};
		std::vector<glm::vec2>				footprint;
		std::vector<std::vector<glm::vec2>> footprintHoles;
		for (const assets::CollisionShape& collider : nav::placedObstacleColliders(*def, placed.traits.ageClass)) {
			const world::PointRing outline = nav::placedObstacleRing(at, placed, collider);
			if (outline.empty()) {
				continue;
			}
			if (footprint.empty()) {
				footprint = metersOf(millimeters.outer);
				std::ranges::transform(millimeters.holes, std::back_inserter(footprintHoles), metersOf);
			}
			std::vector<glm::vec2> body;
			body.reserve(outline.size());
			for (const world::WorldPoint& corner : outline) {
				const auto meters = geometry::dequantize(frame.millimeters(corner));
				body.emplace_back(meters.x, meters.y);
			}
			if (construction::ringMeetsRegion(body, footprint, footprintHoles)) {
				return true;
			}
		}
		return false;
	}

	GoalTaskRegistry& GoalTaskRegistry::Get() {
		static GoalTaskRegistry instance;
		return instance;
	}

	void GoalTaskRegistry::clear() {
		goals.clear();
		destinationToGoal.clear();
		typeToGoals.clear();
		ownerToGoals.clear();
		parentToChildren.clear();
		markedPlaces.clear();
		markedCreatures.clear();
		goalsBesidesMarksByPlace.clear();
		nextGoalId = 1;
		nextClaimSeq = 1;
		++removalCount;
		openingCount = 0;
		++clearCount;
	}

	uint64_t GoalTaskRegistry::createGoal(GoalTask goal) {
		// Assign ID
		goal.id = nextGoalId++;
		noteRoot(goal);

		// Check for duplicate destination - only for top-level goals (no parent) with a destination entity
		// Child goals (Harvest/Haul) can share a destination with their parent Craft goal, and goals on a place, not an
		// entity (a mark's), are told apart by their own data
		if (indexedByDestination(goal)) {
			auto existing = destinationToGoal.find(goal.destinationEntity);
			if (existing != destinationToGoal.end()) {
				// Goal already exists for this destination - update in place but keep
				// the original ID stable (call sites and indices rely on it).
				uint64_t existingId = existing->second;
				auto	 goalIt = goals.find(existingId);
				if (goalIt != goals.end()) {
					// type/owner/parent may differ, so re-index to avoid stale entries
					removeFromIndices(goalIt->second);
					noteOpening(goalIt->second.status, goal.status);
					goal.id = existingId;
					goalIt->second = std::move(goal);
					addToIndices(goalIt->second);
				}
				return existingId;
			}
		}

		// Store goal
		uint64_t goalId = goal.id;
		noteOpening(std::nullopt, goal.status);
		goals[goalId] = std::move(goal);
		addToIndices(goals[goalId]);

		return goalId;
	}

	void GoalTaskRegistry::updateGoal(uint64_t goalId, const std::function<void(GoalTask&)>& updater) {
		auto it = goals.find(goalId);
		if (it == goals.end()) {
			return;
		}

		// Remove from type index (type might change)
		auto typeIt = typeToGoals.find(it->second.type);
		if (typeIt != typeToGoals.end()) {
			typeIt->second.erase(goalId);
			if (typeIt->second.empty()) {
				typeToGoals.erase(typeIt);
			}
		}

		const world::WorldPoint wasAt = it->second.destinationPosition;
		const GoalStatus		was = it->second.status;
		updater(it->second);
		noteOpening(was, it->second.status);

		typeToGoals[it->second.type].insert(goalId);
		if (it->second.type != GoalType::Marked && it->second.destinationPosition != wasAt) {
			goalsBesidesMarksByPlace.erase(goalId, wasAt);
			goalsBesidesMarksByPlace.insert(goalId, it->second.destinationPosition);
		}
	}

	void GoalTaskRegistry::noteOpening(std::optional<GoalStatus> was, GoalStatus now) {
		openingCount += now == GoalStatus::Available && was != GoalStatus::Available ? 1 : 0;
	}

	void GoalTaskRegistry::reparentGoal(uint64_t goalId, std::optional<uint64_t> parent, std::optional<EntityID> region) {
		auto it = goals.find(goalId);
		if (it == goals.end()) {
			return;
		}
#ifndef NDEBUG
		for (std::optional<uint64_t> above = parent; above.has_value();) {
			assert(*above != goalId && "a goal is never moved under itself or its own child");
			const auto next = goals.find(*above);
			above = next != goals.end() ? next->second.parentGoalId : std::nullopt;
		}
#endif
		removeFromIndices(it->second);
		it->second.parentGoalId = parent;
		if (it->second.marked.has_value()) {
			it->second.marked->region = region;
		}
		noteRoot(it->second);
		addToIndices(it->second);
	}

	void GoalTaskRegistry::noteRoot(GoalTask& goal) const {
		if (!goal.marked.has_value()) {
			return;
		}
		if (!goal.marked->region.has_value()) {
			goal.marked->purpose = MarkedFor::Player;
			return;
		}
		if (!goal.parentGoalId.has_value()) {
			goal.marked->purpose = MarkedFor::Doorway;
			return;
		}
		const GoalTask* parent = getGoal(*goal.parentGoalId);
		const GoalType	root = parent != nullptr ? parent->type : GoalType::Build;
		goal.marked->purpose = root == GoalType::Deconstruct	? MarkedFor::FloorRemoval
							   : root == GoalType::Field		? MarkedFor::Field
							   : root == GoalType::PlacePackaged ? MarkedFor::Placement
																 : MarkedFor::BuildSite;
	}

	void GoalTaskRegistry::removeGoal(uint64_t goalId) {
		const auto it = goals.find(goalId);
		if (it == goals.end()) {
			return;
		}
		assert(it->second.owner != GoalOwner::MarkRegistry && "a mark's goal goes with its mark (removeMarkGoal)");
		eraseGoal(it);
	}

	void GoalTaskRegistry::removeMarkGoal(uint64_t goalId) {
		const auto it = goals.find(goalId);
		if (it == goals.end()) {
			return;
		}
		assert(it->second.owner == GoalOwner::MarkRegistry && "removeMarkGoal on a goal no mark owns");
		eraseGoal(it);
	}

	void GoalTaskRegistry::eraseGoal(std::unordered_map<uint64_t, GoalTask>::iterator found) {
		removeFromIndices(found->second);
		goals.erase(found);
		++removalCount;
	}

	void GoalTaskRegistry::removeGoalByDestination(EntityID destinationEntity) {
		auto it = destinationToGoal.find(destinationEntity);
		if (it != destinationToGoal.end()) {
			removeGoal(it->second);
		}
	}

	bool GoalTaskRegistry::nowhereToStand(uint64_t goalId) const {
		const GoalTask* goal = getGoal(goalId);
		if (goal == nullptr) {
			return false;
		}
		const GoalTask* root = getGoal(rootOf(goalId));
		return goal->status == GoalStatus::NowhereToStand || (root != nullptr && root->status == GoalStatus::NowhereToStand);
	}

	uint64_t GoalTaskRegistry::rootOf(uint64_t goalId) const {
		auto it = goals.find(goalId);
		if (it == goals.end()) {
			return 0;
		}
		while (it->second.parentGoalId.has_value()) {
			const auto parent = goals.find(it->second.parentGoalId.value());
			if (parent == goals.end()) {
				break;
			}
			it = parent;
		}
		return it->first;
	}

	RootNeed GoalTaskRegistry::rootNeed(World& world, uint64_t rootGoalId, uint32_t itemDefNameId, std::optional<CategoryTotals>* totals) const {
		const auto it = goals.find(rootGoalId);
		if (it == goals.end() || it->second.parentGoalId.has_value() || itemDefNameId == 0) {
			return {};
		}
		const GoalTask& root = it->second;
		switch (root.owner) {
			case GoalOwner::CraftingGoalSystem:
				return {.units = root.type == GoalType::Craft ? craftStationNeed(world, root.destinationEntity, itemDefNameId) : 0U};
			case GoalOwner::ConstructionGoalSystem: {
				if (root.type == GoalType::Field) {
					const auto* strips = world.tryGetSystem<StripSystem>();
					return {.units = strips != nullptr ? strips->seedWanted(root.destinationEntity, itemDefNameId) : 0U};
				}
				const auto& accepted = root.acceptedDefNameIds;
				const auto* blueprint = world.getComponent<StructureBlueprint>(root.destinationEntity);
				if (root.type != GoalType::Build || blueprint == nullptr ||
					std::find(accepted.begin(), accepted.end(), itemDefNameId) == accepted.end()) {
					return {};
				}
				return {.units = blueprint->remaining(assets::AssetRegistry::Get().getDefName(itemDefNameId))};
			}
			case GoalOwner::StorageGoalSystem:
				return {.storage = stockedLevel(world, root.destinationEntity, itemDefNameId, totals)};
			case GoalOwner::BuildGoalSystem:
			case GoalOwner::StripSystem:
				return {};
		}
		return {};
	}

	uint32_t GoalTaskRegistry::needLeft(
		World& world, const ClaimIndex& claims, uint64_t rootGoalId, uint32_t itemDefNameId, NeedBasis basis, ClaimExclusion exclude
	) const {
		return leftOf(rootNeed(world, rootGoalId, itemDefNameId), claims, rootGoalId, itemDefNameId, basis, exclude, nullptr);
	}

	void GoodsAbout::clear() {
		cutsLeft.clear();
		items = {};
		supplies.clear();
	}

	void RemainingNeedCache::invalidate() {
		if (++m_pass == 0) {
			for (Slot& slot : m_slots) {
				slot.pass = 0;
			}
			m_pass = 1;
		}
		m_used = 0;
		m_totals.clear();
	}

	RootNeed RemainingNeedCache::of(World& world, uint64_t rootGoalId, uint32_t itemDefNameId) {
		if ((m_used + 1) * 2 > m_slots.size()) {
			grow();
		}
		const size_t mask = m_slots.size() - 1;
		size_t		 index = needHash(rootGoalId, itemDefNameId) & mask;
		for (; m_slots[index].pass == m_pass; index = (index + 1) & mask) {
			const Slot& slot = m_slots[index];
			if (slot.root == rootGoalId && slot.item == itemDefNameId) {
				return slot.need;
			}
		}
#ifdef DEVELOPMENT_BUILD
		++computed;
#endif
		m_slots[index] = {.root = rootGoalId, .item = itemDefNameId, .pass = m_pass, .need = read(world, rootGoalId, itemDefNameId)};
		++m_used;
		return m_slots[index].need;
	}

	uint32_t RemainingNeedCache::left(
		World& world, const ClaimIndex& claims, uint64_t rootGoalId, uint32_t itemDefNameId, NeedBasis basis, ClaimExclusion self, const Task* his
	) {
		return leftOf(of(world, rootGoalId, itemDefNameId), claims, rootGoalId, itemDefNameId, basis, self, his);
	}

	RootNeed RemainingNeedCache::read(World& world, uint64_t rootGoalId, uint32_t itemDefNameId) {
		const auto kept = std::ranges::find(m_totals, rootGoalId, &RootTotals::root);
		if (kept != m_totals.end()) {
			return GoalTaskRegistry::Get().rootNeed(world, rootGoalId, itemDefNameId, &kept->totals);
		}
		RootTotals	   counted{.root = rootGoalId};
		const RootNeed need = GoalTaskRegistry::Get().rootNeed(world, rootGoalId, itemDefNameId, &counted.totals);
		if (counted.totals.has_value() && counted.totals->counted()) {
			m_totals.push_back(std::move(counted));
		}
		return need;
	}

	void RemainingNeedCache::refresh(World& world, uint64_t rootGoalId) {
		std::erase_if(m_totals, [&](const RootTotals& kept) { return kept.root == rootGoalId; });
		for (Slot& slot : m_slots) {
			if (slot.pass == m_pass && slot.root == rootGoalId) {
				slot.need = read(world, slot.root, slot.item);
			}
		}
	}

	void RemainingNeedCache::grow() {
		std::vector<Slot> old;
		old.swap(m_slots);
		m_slots.assign(std::max<size_t>(64, old.size() * 2), Slot{});
		const size_t mask = m_slots.size() - 1;
		for (const Slot& slot : old) {
			if (slot.pass != m_pass) {
				continue;
			}
			size_t index = needHash(slot.root, slot.item) & mask;
			while (m_slots[index].pass == m_pass) {
				index = (index + 1) & mask;
			}
			m_slots[index] = slot;
		}
	}

	const GoalTask* GoalTaskRegistry::getGoal(uint64_t goalId) const {
#ifdef DEVELOPMENT_BUILD
		++goalLookUps;
#endif
		auto it = goals.find(goalId);
		if (it != goals.end()) {
			return &it->second;
		}
		return nullptr;
	}

	GoalTask* GoalTaskRegistry::getGoalMutable(uint64_t goalId) {
		auto it = goals.find(goalId);
		if (it != goals.end()) {
			return &it->second;
		}
		return nullptr;
	}

	const GoalTask* GoalTaskRegistry::getGoalByDestination(EntityID destinationEntity) const {
		auto it = destinationToGoal.find(destinationEntity);
		if (it != destinationToGoal.end()) {
			return getGoal(it->second);
		}
		return nullptr;
	}

	std::vector<const GoalTask*> GoalTaskRegistry::getGoalsOfType(GoalType type) const {
		std::vector<const GoalTask*> result;

		auto it = typeToGoals.find(type);
		if (it != typeToGoals.end()) {
			result.reserve(it->second.size());
			for (uint64_t goalId : it->second) {
				auto goalIt = goals.find(goalId);
				if (goalIt != goals.end()) {
					result.push_back(&goalIt->second);
				}
			}
		}

		return result;
	}


	size_t GoalTaskRegistry::goalCount(GoalType type) const {
		auto it = typeToGoals.find(type);
		if (it != typeToGoals.end()) {
			return it->second.size();
		}
		return 0;
	}

	std::vector<const GoalTask*> GoalTaskRegistry::getGoalsByOwner(GoalOwner owner) const {
		std::vector<const GoalTask*> result;

		auto it = ownerToGoals.find(owner);
		if (it != ownerToGoals.end()) {
			result.reserve(it->second.size());
			for (uint64_t goalId : it->second) {
				auto goalIt = goals.find(goalId);
				if (goalIt != goals.end()) {
					result.push_back(&goalIt->second);
				}
			}
		}

		return result;
	}

	size_t GoalTaskRegistry::goalCount(GoalOwner owner) const {
		auto it = ownerToGoals.find(owner);
		if (it != ownerToGoals.end()) {
			return it->second.size();
		}
		return 0;
	}

	void GoalTaskRegistry::addToIndices(const GoalTask& goal) {
		// Destination index - only for top-level goals on an entity
		// Child goals share their parent's destination
		if (indexedByDestination(goal)) {
			destinationToGoal[goal.destinationEntity] = goal.id;
		}

		// Type index
		typeToGoals[goal.type].insert(goal.id);

		if (goal.type != GoalType::Marked) {
			goalsBesidesMarksByPlace.insert(goal.id, goal.destinationPosition);
		}

		// Owner index
		ownerToGoals[goal.owner].insert(goal.id);

		// Parent-child index
		if (goal.parentGoalId.has_value()) {
			parentToChildren[goal.parentGoalId.value()].insert(goal.id);
		}

		if (goal.marked.has_value()) {
			if (const auto* place = std::get_if<PlaceKey>(&goal.marked->key)) {
				std::vector<MarkedPlaces>& places = markedPlaces[goal.marked->kind.index];
				const MarkedPlaceGroup	   group = *MarkedPlaceGroup::of(goal);
				auto					   held = std::ranges::find(places, group, &MarkedPlaces::group);
				if (held == places.end()) {
					held = places.insert(held, {.group = group});
				}
				held->points.insert(goal.id, placeKeyCentre(*place));
			} else {
				markedCreatures.insert(goal.id);
			}
		}
	}

	void GoalTaskRegistry::removeFromIndices(const GoalTask& goal) {
		// Destination index - only for top-level goals on an entity
		if (indexedByDestination(goal)) {
			destinationToGoal.erase(goal.destinationEntity);
		}

		// Type index
		auto typeIt = typeToGoals.find(goal.type);
		if (typeIt != typeToGoals.end()) {
			typeIt->second.erase(goal.id);
			if (typeIt->second.empty()) {
				typeToGoals.erase(typeIt);
			}
		}

		if (goal.type != GoalType::Marked) {
			goalsBesidesMarksByPlace.erase(goal.id, goal.destinationPosition);
		}

		// Owner index
		auto ownerIt = ownerToGoals.find(goal.owner);
		if (ownerIt != ownerToGoals.end()) {
			ownerIt->second.erase(goal.id);
			if (ownerIt->second.empty()) {
				ownerToGoals.erase(ownerIt);
			}
		}

		// Parent-child index
		if (goal.parentGoalId.has_value()) {
			auto parentIt = parentToChildren.find(goal.parentGoalId.value());
			if (parentIt != parentToChildren.end()) {
				parentIt->second.erase(goal.id);
				if (parentIt->second.empty()) {
					parentToChildren.erase(parentIt);
				}
			}
		}

		if (goal.marked.has_value()) {
			if (const auto* place = std::get_if<PlaceKey>(&goal.marked->key)) {
				if (const auto places = markedPlaces.find(goal.marked->kind.index); places != markedPlaces.end()) {
					const auto held = std::ranges::find(places->second, *MarkedPlaceGroup::of(goal), &MarkedPlaces::group);
					if (held != places->second.end()) {
						held->points.erase(goal.id, placeKeyCentre(*place));
						if (held->points.empty()) {
							places->second.erase(held);
						}
					}
				}
			} else {
				markedCreatures.erase(goal.id);
			}
		}
	}

	std::vector<const GoalTask*> GoalTaskRegistry::getChildGoals(uint64_t parentId) const {
		std::vector<const GoalTask*> result;

		auto it = parentToChildren.find(parentId);
		if (it != parentToChildren.end()) {
			result.reserve(it->second.size());
			for (uint64_t childId : it->second) {
				auto goalIt = goals.find(childId);
				if (goalIt != goals.end()) {
					result.push_back(&goalIt->second);
				}
			}
		}

		return result;
	}

	void GoalTaskRegistry::removeGoalWithChildren(uint64_t goalId) {
		// Collect this goal and all its descendants (recursively)
		std::vector<uint64_t> toRemove;
		std::vector<uint64_t> queue = {goalId};

		while (!queue.empty()) {
			uint64_t current = queue.back();
			queue.pop_back();
			toRemove.push_back(current);

			auto childIt = parentToChildren.find(current);
			if (childIt != parentToChildren.end()) {
				for (uint64_t childId : childIt->second) {
					queue.push_back(childId);
				}
			}
		}

		assert(
			(goals.find(goalId) == goals.end() || goals.at(goalId).owner != GoalOwner::MarkRegistry) &&
			"a mark's goal goes with its mark (removeMarkGoal)"
		);
		for (const uint64_t id : toRemove) {
			if (const auto found = goals.find(id); found != goals.end()) {
				eraseGoal(found);
			}
		}
	}

} // namespace ecs
