#include "PlacementSystem.h"

#include "PendingInstall.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/PartsAsset.h>
#include <assets/TurnQuanta.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/globe/PlantTraits.h>
#include <construction/BuildableGround.h>
#include <construction/ConstructionWorld.h>
#include <construction/DrawnAreas.h>
#include <construction/ItemSnap.h>
#include <construction/RoomDetection.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldGrid.h>
#include <core/Vec2i64.h>
#include <ecs/components/Action.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Body.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Location.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/Task.h>
#include <ecs/ChunkHolding.h>
#include <ecs/ClothesChange.h>
#include <ecs/ColonyMembership.h>
#include <ecs/CreaturePose.h>
#include <ecs/EntityPosition.h>
#include <ecs/KeptPlaces.h>
#include <ecs/PointText.h>
#include <ecs/WorldSource.h>
#include <ecs/components/Transform.h>
#include <ecs/components/WorkQueue.h>
#include <ecs/systems/ActionSystem.h>
#include <ecs/systems/ConstructionSystem.h>
#include <ecs/systems/MarkSystem.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/UseRoom.h>
#include <nav/PlacedObstacle.h>
#include <nav/globe/NavOutlines.h>
#include <cedar/primitives/Primitives.h>
#include <cedar/utils/Log.h>
#include <world/rendering/PackagedLayout.h>
#include <world/rendering/PileLayout.h>
#include <world/rendering/TemplateBounds.h>
#include <ecs/systems/DoorSystem.h>
#include <world/rendering/ViewFrame.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <string>
#include <unordered_map>
#include <utility>

namespace world_sim {

	namespace {
		// The farthest point of `outlines` from their origin.
		float reachOf(const std::vector<std::vector<glm::vec2>>& outlines) {
			float reach = 0.0F;
			for (const std::vector<glm::vec2>& ring : outlines) {
				for (const glm::vec2 point : ring) {
					reach = std::max(reach, glm::length(point));
				}
			}
			return reach;
		}

		// A straight line tested against the walls as a strip this far either side of it, past the flush tolerance.
		constexpr float kWallLineHalfWidth = 0.01F;

		// The direction a wall face or foundation edge near `point` sets, found in a frame there.
		std::optional<uint32_t>
		alignmentAt(const construction::ConstructionWorld* world, world::WorldPoint point, const assets::SnappingConfig& snapping) {
			if (world == nullptr) {
				return std::nullopt;
			}
			const world::Frame frame = world::Frame::at(point);
			return construction::itemAlignmentQuanta(*world, frame, frame.meters(point), snapping);
		}

		// `ring`, metres in `from`, in `to`'s metres.
		std::vector<glm::vec2> ringIn(const world::Frame& to, const world::Frame& from, const std::vector<glm::vec2>& ring) {
			if (to == from) {
				return ring;
			}
			std::vector<glm::vec2> moved;
			moved.reserve(ring.size());
			for (const glm::vec2 vertex : ring) {
				moved.push_back(to.meters(from.point(vertex)));
			}
			return moved;
		}

		std::vector<world::WorldPoint> pointsOf(const world::Frame& frame, const std::vector<glm::vec2>& ring) {
			std::vector<world::WorldPoint> points;
			points.reserve(ring.size());
			for (const glm::vec2 vertex : ring) {
				points.push_back(frame.point(vertex));
			}
			return points;
		}

		// Half the width of the ground a sleeper covers: a little over his shoulders and arms.
		constexpr float kSleeperHalfWidth = 0.35F;
		// How far he reaches from his hips to the top of his head, and to his feet: the tallest colonist, for one with no body.
		constexpr float kSleeperHead = 0.95F;
		constexpr float kSleeperFeet = 0.95F;
		// From his head, the point an item pins, to his hips.
		constexpr float kSleeperHeadToHips = 0.8F;

		// Somebody taking a thing off a field or a site may stop this far short of the spot beside it he makes for.
		constexpr float kStopsShortMeters = ecs::ActionSystem::kSameSpotMeters;
		// How far from his hands a crate goes to lie off the floor that stays.
		constexpr float kOffFloorReachMeters = 3.0F;

		// The ground of a crate and what is on it, about its middle.
		constexpr ecs::GroundBox kCrateGround{.half = {worldview::kPackagedGroundWidth * 0.5F, worldview::kPackagedGroundDepth * 0.5F}};

		ecs::GroundBox pileGround(const cedar::Rect& itemBounds, float scale, const worldview::PileItem& item, uint32_t quantity) {
			const cedar::Rect covered = worldview::pileBounds(itemBounds, scale, item, quantity);
			const glm::vec2	  half{covered.width * 0.5F, covered.height * 0.5F};
			return {.center = glm::vec2{covered.x, covered.y} + half, .half = half};
		}

		// Whether a drop could meet `ring`: it is within `reach` of the line from `from` to `to`, which the drop's walks and
		// its spots are.
		bool ringNear(const std::vector<glm::vec2>& ring, glm::vec2 from, glm::vec2 to, float reach) {
			if (ring.empty()) {
				return false;
			}
			const glm::vec2 along = to - from;
			const float		lengthSquared = glm::dot(along, along);
			glm::vec2		lowest = ring.front();
			glm::vec2		highest = ring.front();
			for (const glm::vec2 vertex : ring) {
				lowest = glm::min(lowest, vertex);
				highest = glm::max(highest, vertex);
			}
			const glm::vec2 middle = (lowest + highest) * 0.5F;
			const float		part = lengthSquared > 0.0F ? std::clamp(glm::dot(middle - from, along) / lengthSquared, 0.0F, 1.0F) : 0.0F;
			return glm::distance(middle, from + along * part) <= reach + glm::distance(lowest, highest) * 0.5F;
		}

		std::vector<std::vector<glm::vec2>>
		ringsNear(const std::vector<std::vector<glm::vec2>>& rings, glm::vec2 from, glm::vec2 to, float reach) {
			std::vector<std::vector<glm::vec2>> near;
			std::ranges::copy_if(rings, std::back_inserter(near), [&](const std::vector<glm::vec2>& ring) {
				return ringNear(ring, from, to, reach);
			});
			return near;
		}

		std::vector<glm::vec2> boxAround(glm::vec2 center, glm::vec2 half) {
			return {center - half, {center.x + half.x, center.y - half.y}, center + half, {center.x - half.x, center.y + half.y}};
		}

		// The key of a spawned harvestable's resource pool: its def, the world seed, and its place exactly.
		std::uint64_t resourcePoolSeed(const std::string& defName, world::WorldPoint point, std::uint64_t worldSeed) {
			const std::uint64_t hash = assets::draws::combine(assets::draws::nameKey(defName), worldSeed);
			return assets::draws::combine(hash, static_cast<std::uint64_t>(std::hash<world::WorldPoint>{}(point)));
		}
	} // namespace

	const ecs::PlacedItemIndex* PlacementSystem::placedItems() const {
		const ecs::PlacedItemSystem* system = ecsWorld != nullptr ? ecsWorld->tryGetSystem<ecs::PlacedItemSystem>() : nullptr;
		return system != nullptr ? &system->items() : nullptr;
	}

	const std::vector<std::vector<glm::vec2>>& PlacementSystem::wallRings(const world::Frame& frame) const {
		const std::uint64_t version = constructionWorld != nullptr ? constructionWorld->version() + 1 : 0;
		if (version != wallRingsVersion) {
			standingWalls.clear();
			if (constructionWorld != nullptr) {
				for (const construction::StructureGroup& structure : constructionWorld->structures()) {
					StructureWalls& walls = standingWalls.emplace_back(structure.frame);
					construction::appendWallOutlines(*constructionWorld, structure, structure.frame, construction::WallsOf::Every, walls.rings);
				}
			}
			wallRingsFrame.reset();
			wallRingsVersion = version;
		}
		if (wallRingsFrame != frame) {
			wallRingsCache.clear();
			for (const StructureWalls& walls : standingWalls) {
				for (const std::vector<glm::vec2>& ring : walls.rings) {
					if (std::ranges::all_of(ring, [&](glm::vec2 vertex) { return frame.reaches(walls.frame.point(vertex)); })) {
						wallRingsCache.push_back(ringIn(frame, walls.frame, ring));
					}
				}
			}
			wallRingsFrame = frame;
		}
		return wallRingsCache;
	}

	const std::vector<construction::RoomFace>& PlacementSystem::rooms() const {
		const std::uint64_t version = constructionWorld != nullptr ? constructionWorld->version() + 1 : 0;
		if (version != roomsVersion) {
			roomsCache =
				constructionWorld != nullptr ? construction::detectRooms(*constructionWorld) : std::vector<construction::RoomFace>{};
			roomsVersion = version;
		}
		return roomsCache;
	}

	std::optional<construction::PlacementRefusal>
	PlacementSystem::indoorRefusal(const std::string& defName, const world::Frame& frame, const ecs::ItemOutlines& held) const {
		const assets::AssetDefinition* def = assets::AssetRegistry::Get().getDefinition(defName);
		if (def == nullptr || def->parts == nullptr) {
			return std::nullopt;
		}
		const std::int64_t wallHeightMm = assets::ConstructionRegistry::Get().constraints().wallHeightMm;
		const float		   heightMeters = assets::partsHeightMeters(*def->parts);
		// Only an item over the wall height reads the rooms, so nothing shorter pays for finding them.
		if (!construction::isOverWallHeight(heightMeters, wallHeightMm) || constructionWorld == nullptr) {
			return std::nullopt;
		}
		return construction::indoorHeightRefusal(held, frame, heightMeters, rooms(), wallHeightMm);
	}

	std::vector<std::vector<glm::vec2>>
	PlacementSystem::footprintAt(const std::string& defName, const world::Frame& frame, world::WorldPoint point, uint32_t turnQuanta) const {
		ecs::ItemOutlines					outlines = outlinesAt(defName, frame, point, turnQuanta);
		std::vector<std::vector<glm::vec2>> rings = std::move(outlines.collider);
		rings.insert(rings.end(), std::make_move_iterator(outlines.flat.begin()), std::make_move_iterator(outlines.flat.end()));
		return rings;
	}

	PlacementSystem::PlacementSystem(const Args& args)
		: ecsWorld(args.world),
		  camera(args.camera),
		  placementExecutor(args.placementExecutor),
		  navigation(args.navigation),
		  worldSeed(args.worldSeed),
		  callbacks(args.callbacks),
		  constructionSites(args.constructionSites),
		  doorways(args.doorways),
		  sitesBeingCleared(args.sitesBeingCleared),
		  partsBeingCleared(args.partsBeingCleared),
		  fields(args.fields) {
		placementMode = PlacementMode{PlacementMode::Args{.onPlace = [this](const std::string& defName, world::WorldPoint point, uint32_t turnQuanta) {
			lastTurns[defName] = turnQuanta;
			const float turnRadians = assets::turnRadiansFromQuanta(turnQuanta);
			if (relocatingEntityId != ecs::EntityID{0}) {
				// A colonist will carry it there. It is still a crate: the release that placed it checked (cancelIfCrateGone).
				auto* packaged = ecsWorld->getComponent<ecs::Packaged>(relocatingEntityId);
				packaged->targetPosition = point;
				packaged->targetRotation = turnRadians;
				// The index sees a crate's spot only at its next refresh, which a pause puts off; nothing else may be put there
				// before then.
				if (auto* items = ecsWorld->tryGetSystem<ecs::PlacedItemSystem>(); items != nullptr) {
					items->items().setTarget(relocatingEntityId, defName, point, turnRadians, assets::AssetRegistry::Get());
				}
				LOG_INFO(
					Game,
					"Set placement target %s turned %u quanta for entity %u - awaiting colonist delivery",
					ecs::pointText(point).c_str(),
					turnQuanta,
					static_cast<uint32_t>(relocatingEntityId)
				);
				if (callbacks.onSelectionCleared) {
					callbacks.onSelectionCleared();
				}
				relocatingEntityId = ecs::EntityID{0};
			} else {
				place(defName, point, turnQuanta);
			}
		}}};
	}

	void PlacementSystem::selectBuildItem(const std::string& defName) {
		// A refused pick ends what was being placed too, or the next click would put down the item the player left.
		cancel();
		if (!isPartsDef(defName)) {
			LOG_WARNING(Game, "'%s' is not a parts def, so it can't be placed", defName.c_str());
			return;
		}
		const auto last = lastTurns.find(defName);
		placementMode.selectItem(defName, last != lastTurns.end() ? last->second : 0, AfterPlacing::PlaceAnother);
		dropPress();
		LOG_INFO(Game, "Selected '%s' for placement", defName.c_str());
	}

	void PlacementSystem::beginRelocation(ecs::EntityID entityId, const std::string& defName) {
		// The relocation takes over from whatever was being placed, so the item is never left waiting for a spot
		// with no ghost to pick one.
		cancel();
		if (!isPartsDef(defName)) {
			LOG_WARNING(Game, "'%s' is not a parts def, so it can't be placed", defName.c_str());
			return;
		}
		relocatingEntityId = entityId;

		uint32_t turnQuanta = 0;
		const auto* packaged = ecsWorld->getComponent<ecs::Packaged>(entityId);
		if (packaged != nullptr && packaged->targetRotation.has_value()) {
			turnQuanta = assets::turnQuantaFromRadians(*packaged->targetRotation);
		} else if (const auto* rotation = ecsWorld->getComponent<ecs::Rotation>(entityId); rotation != nullptr) {
			turnQuanta = assets::turnQuantaFromRadians(rotation->radians);
		}
		placementMode.selectItem(defName, turnQuanta, AfterPlacing::Leave);
		dropPress();
		LOG_INFO(Game, "Placing entity '%s' (entity %u)", defName.c_str(), static_cast<uint32_t>(entityId));
	}

	void PlacementSystem::cancelInstall(ecs::EntityID entity) {
		auto* packaged = ecsWorld->getComponent<ecs::Packaged>(entity);
		if (packaged == nullptr) {
			return;
		}
		if (relocatingEntityId == entity) {
			cancel();
		}
		packaged->targetPosition.reset();
		packaged->targetRotation.reset();
		if (auto* items = ecsWorld->tryGetSystem<ecs::PlacedItemSystem>(); items != nullptr) {
			items->items().takeOut(entity);
		}
		LOG_INFO(Game, "Cancelled the placement of entity %u", static_cast<uint32_t>(entity));
	}

	PlacementSystem::PointerState PlacementSystem::pointerState(world::WorldPoint pointer, bool freeform) const {
		PointerState state{
			.pointer = pointer, .freeform = freeform, .pressed = press.has_value(), .zoom = camera != nullptr ? camera->zoom() : 0.0F
		};
		if (constructionWorld != nullptr) {
			state.constructionVersion = constructionWorld->version();
		}
		if (drawnAreas != nullptr) {
			state.areasVersion = drawnAreas->version();
		}
		if (navigation != nullptr) {
			state.navigationGeneration = navigation->generation();
		}
		if (const ecs::PlacedItemIndex* items = placedItems(); items != nullptr) {
			state.placedItemsRevision = items->revision();
		}
		if (const ecs::PlayerVisibilitySystem* visibility = ecsWorld != nullptr ? ecs::PlayerVisibilitySystem::gate(*ecsWorld) : nullptr) {
			state.seenEpoch = visibility->epoch();
			state.revealed = visibility->revealed();
		}
		return state;
	}

	void PlacementSystem::cancelIfCrateGone() {
		if (relocatingEntityId != ecs::EntityID{0} && !ecsWorld->hasComponent<ecs::Packaged>(relocatingEntityId)) {
			cancel();
		}
	}

	void PlacementSystem::handleMouseMove(float screenX, float screenY, int viewportW, int viewportH, bool freeform) {
		cancelIfCrateGone();
		if (placementMode.state() != PlacementState::Placing || camera == nullptr) {
			return;
		}

		const world::WorldPoint pointer = camera->screenToWorld(screenX, screenY, viewportW, viewportH, kPixelsPerMeter);
		// The preview follows the pointer every frame; with the pointer, Alt, the press and the world as they were,
		// nothing moved.
		const PointerState now = pointerState(pointer, freeform);
		if (lastMove == now) {
			return;
		}
		lastMove = now;
		uint32_t turnQuanta = placementMode.ghostTurnQuanta();
		if (!press.has_value()) {
			rawPoint = pointer;
		} else {
			const float clickDistance = assets::ConstructionRegistry::Get().snapping().doubleClickDistancePx;
			press->turning = press->turning || glm::distance(glm::vec2{screenX, screenY}, press->screen) > clickDistance;
			if (press->turning) {
				const std::optional<uint32_t> alignment = alignmentAt(constructionWorld, press->pivot, snappingAtZoom());
				// Read in a frame at the pivot, the turn's subject.
				const world::Frame frame = world::Frame::at(press->pivot);
				turnQuanta = construction::snapItemTurn(
					construction::turnDegreesToward(frame.meters(press->pivot), frame.meters(pointer)), alignment, snappingAtZoom(), freeform
				);
			}
		}
		settleGhost(turnQuanta);
	}

	bool PlacementSystem::handlePress(float screenX, float screenY, int viewportW, int viewportH) {
		if (placementMode.state() != PlacementState::Placing || camera == nullptr) {
			return false;
		}
		const world::WorldPoint pointer = camera->screenToWorld(screenX, screenY, viewportW, viewportH, kPixelsPerMeter);
		press = Press{.pivot = pointer, .screen = {screenX, screenY}};
		rawPoint = pointer;
		settleGhost(placementMode.ghostTurnQuanta());
		return true;
	}

	assets::SnappingConfig PlacementSystem::snappingAtZoom() const {
		const float zoom = camera != nullptr && camera->zoom() > 0.0F ? camera->zoom() : 1.0F;
		return assets::snappingAtScale(assets::ConstructionRegistry::Get().snapping(), kPixelsPerMeter * zoom);
	}

	bool PlacementSystem::handleTurnKey(int direction, bool freeform) {
		if (placementMode.state() != PlacementState::Placing) {
			return false;
		}
		const bool					  hasPosition = placementMode.ghostPosition().isSomewhere();
		const std::optional<uint32_t> alignment = hasPosition ? alignmentAt(constructionWorld, rawPoint, snappingAtZoom()) : std::nullopt;
		const uint32_t turnQuanta = construction::stepItemTurn(placementMode.ghostTurnQuanta(), direction, alignment, snappingAtZoom(), freeform);
		if (hasPosition) {
			settleGhost(turnQuanta);
		} else {
			placementMode.updateGhost({}, turnQuanta, false);
		}
		return true;
	}

	void PlacementSystem::settleGhost(uint32_t turnQuanta) {
		const std::string&			defName = placementMode.selectedDefName();
		const ecs::PlacedItemIndex* items = placedItems();
		// The slide is found in a frame at the pointer.
		const world::Frame frame = world::Frame::at(rawPoint);
		const glm::vec2	   raw = frame.meters(rawPoint);
		world::WorldPoint  position = rawPoint;
		if (items != nullptr) {
			const std::vector<std::vector<glm::vec2>>& outlines = items->outlinesOf(defName, assets::AssetRegistry::Get()).reserved;
			if (!outlines.empty()) {
				const assets::SnappingConfig		 snapping = snappingAtZoom();
				const float					  reach = reachOf(outlines) + snapping.edgeSnapRadiusMeters;
				std::vector<construction::FlushFace> faces;
				if (constructionWorld != nullptr) {
					faces = construction::wallFaces(*constructionWorld, frame, raw, reach);
				}
				std::vector<const ecs::PlacedItemIndex::Entry*> near;
				items->query(frame, raw - glm::vec2{reach, reach}, raw + glm::vec2{reach, reach}, near);
				for (const ecs::PlacedItemIndex::Entry* other : near) {
					if (relocatingEntityId != ecs::EntityID{0} && other->entity == relocatingEntityId) {
						continue;
					}
					for (const std::vector<glm::vec2>& ring : other->world.reserved) {
						construction::appendRingFaces(ringIn(frame, other->frame, ring), faces);
					}
				}
				const ecs::ItemOutlines held = ecs::placedOutlines({.reserved = outlines}, raw, assets::turnRadiansFromQuanta(turnQuanta));
				const glm::vec2			slide = construction::flushSlide(held.reserved, faces, snapping);
				if (slide != glm::vec2{0.0F, 0.0F}) {
					position = frame.point(raw + slide);
				}
			}
		}
		std::optional<Refusal> refused = refusedAt(defName, position, turnQuanta, relocatingEntityId, PlacementRules::Player);
		// The slide is a help: one that would take the ghost from a spot it can stand on to one it can't is not taken.
		if (refused.has_value() && position != rawPoint &&
			!refusedAt(defName, rawPoint, turnQuanta, relocatingEntityId, PlacementRules::Player).has_value()) {
			position = rawPoint;
			refused.reset();
		}
		refusal = std::move(refused);
		placementMode.updateGhost(position, turnQuanta, !refusal.has_value());
	}

	std::vector<ecs::FootprintBounds> PlacementSystem::groundKeptClear(world::WorldPoint at, bool isTakenOff) const {
		std::vector<ecs::FootprintBounds> grounds = constructionSites ? constructionSites() : std::vector<ecs::FootprintBounds>{};
		if (doorways) {
			std::ranges::move(doorways(), std::back_inserter(grounds));
		}
		if (fields) {
			const auto		isLetGoOfOn = [&](const ecs::FootprintBounds& field) {
				 return field.contains(at) && (!isTakenOff || field.metersToEdge(at) > kStopsShortMeters);
			};
			std::ranges::remove_copy_if(fields(), std::back_inserter(grounds), isLetGoOfOn);
		}
		return grounds;
	}

	std::vector<ecs::FootprintBounds> PlacementSystem::floorsLeftBeside(world::WorldPoint at) const {
		std::vector<ecs::FootprintBounds> floors;
		if (constructionWorld == nullptr) {
			return floors;
		}
		for (const construction::FloorRemoval& removal : constructionWorld->removals()) {
			const ecs::FootprintBounds part(removal.piece, removal.pieceHoles);
			ecs::FootprintBounds	   left(removal.outline, removal.outlineHoles);
			const bool				   besidePart = part.contains(at) || part.metersToEdge(at) <= ecs::kSetDownMarginMeters + kStopsShortMeters;
			if (besidePart && !left.contains(at)) {
				floors.push_back(std::move(left));
			}
		}
		return floors;
	}

	bool PlacementSystem::insideConstructionSite(world::WorldPoint point) const {
		return constructionSites && ecs::anyFootprintContains(constructionSites(), point);
	}

	bool PlacementSystem::footprintBuildableNow(const std::string& defName, world::WorldPoint point, uint32_t turnQuanta) const {
		if (navigation == nullptr || insideConstructionSite(point)) {
			return false;
		}
		// Taken in by the flush tolerance: an item may stand flush against another, or against a wall.
		const world::Frame frame = world::Frame::at(point);
		return std::ranges::all_of(footprintAt(defName, frame, point, turnQuanta), [this, &frame](const std::vector<glm::vec2>& ring) {
			return navigation->isAreaBuildableNow(pointsOf(frame, construction::takenIn(ring)));
		});
	}

	std::function<bool(world::WorldPoint)> PlacementSystem::acrossBuiltWalls(world::WorldPoint atPoint, const DropReach& within) const {
		const world::Frame frame = world::Frame::at(atPoint);
		const glm::vec2	   at = frame.meters(atPoint);

		const glm::vec2				 standHalf{kWallLineHalfWidth, kWallLineHalfWidth};
		const std::vector<glm::vec2> standing{
			at - standHalf, {at.x + standHalf.x, at.y - standHalf.y}, at + standHalf, {at.x - standHalf.x, at.y + standHalf.y}
		};
		std::vector<std::vector<glm::vec2>> blocking;
		if (constructionWorld != nullptr) {
			blocking = ringsNear(
				construction::wallOutlines(*constructionWorld, frame, construction::WallsOf::Built), frame.meters(within.at),
				frame.meters(within.fallback), within.reach
			);
			std::erase_if(blocking, [&standing](const std::vector<glm::vec2>& wall) { return construction::ringsMeet(standing, wall); });
		}
		return [frame, at, blocking = std::move(blocking)](world::WorldPoint point) {
			const glm::vec2 end = frame.meters(point);
			const glm::vec2 along = end - at;
			const float		length = glm::length(along);
			if (length < 1.0e-4F) {
				return false;
			}
			const glm::vec2				 side = glm::vec2{-along.y, along.x} * (kWallLineHalfWidth / length);
			const std::vector<glm::vec2> line{at + side, end + side, end - side, at - side};
			return std::ranges::any_of(blocking, [&](const std::vector<glm::vec2>& wall) {
				// Most walls lie whole on one side of the line, which is much quicker to see than whether two rings meet.
				float least = std::numeric_limits<float>::max();
				float most = std::numeric_limits<float>::lowest();
				for (const glm::vec2 vertex : wall) {
					const float across = glm::dot(vertex - at, side);
					least = std::min(least, across);
					most = std::max(most, across);
				}
				const float halfWidth = glm::dot(side, side);
				return least < halfWidth && most > -halfWidth && construction::ringsMeet(line, wall);
			});
		};
	}

	ecs::GroundBox PlacementSystem::groundCoveredBy(ecs::EntityID thing) const {
		const auto* stack = ecsWorld->getComponent<ecs::ResourceStack>(thing);
		const auto* appearance = ecsWorld->getComponent<ecs::Appearance>(thing);
		if (stack == nullptr || appearance == nullptr) {
			return {.center = worldview::packagedFootprintCenter({0.0F, 0.0F}), .half = kCrateGround.half};
		}
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		return pileGround(
			worldview::templateBounds(registry.getTemplate(appearance->defName, {})), appearance->scale,
			worldview::pileItem(registry.getDefinition(appearance->defName)), stack->quantity
		);
	}

	PlacementSystem::GroundSurvey
	PlacementSystem::groundSurvey(const std::string& dropDef, const std::vector<ecs::FootprintBounds>& sites) const {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();

		std::unordered_map<std::string, std::pair<cedar::Rect, worldview::PileItem>> layoutInputsByDef;
		const auto layoutInputs = [&](const std::string& pileDef) -> const std::pair<cedar::Rect, worldview::PileItem>& {
			auto it = layoutInputsByDef.find(pileDef);
			if (it == layoutInputsByDef.end()) {
				const cedar::Rect bounds = worldview::templateBounds(assets::AssetRegistry::Get().getTemplate(pileDef, {}));
				it = layoutInputsByDef.emplace(pileDef, std::make_pair(bounds, worldview::pileItem(registry.getDefinition(pileDef)))).first;
			}
			return it->second;
		};

		const auto*	 doors = ecsWorld->tryGetSystem<ecs::DoorSystem>();
		GroundSurvey survey;
		// Every pile and crate, not a radius around the drop: the spiral has no fixed reach, so any cutoff could leave out
		// something a crowded drop ends up next to.
		for (auto [entity, location, appearance, stack] : ecsWorld->view<ecs::Location, ecs::Appearance, ecs::ResourceStack>()) {
			const bool topUpTarget = !dropDef.empty() && appearance.defName == dropDef && !ecs::anyFootprintContains(sites, location.point) &&
									 (doors == nullptr || !doors->doorwayReachedBy(entity).has_value());
			const auto& [bounds, item] = layoutInputs(appearance.defName);
			survey.occupants.push_back(
				{location.point, pileGround(bounds, appearance.scale, item, stack.quantity),
				 pileGround(bounds, appearance.scale, item, worldview::fullestPile(item)), stack.quantity, topUpTarget}
			);
			survey.stacks.push_back(&stack);
		}
		for (auto [entity, location, packaged] : ecsWorld->view<ecs::Location, ecs::Packaged>()) {
			if (packaged.beingCarried) {
				continue;
			}
			const world::Frame frame = world::Frame::at(location.point);
			survey.occupants.push_back(
				{frame.point(worldview::packagedFootprintCenter(frame.meters(location.point))), kCrateGround, kCrateGround}
			);
		}
		for (auto [entity, location, action] : ecsWorld->view<ecs::Location, ecs::Action>()) {
			// Somebody laying their gear by lies down there next.
			const auto* task = ecsWorld->getComponent<ecs::Task>(entity);
			if (!action.asleep() && (task == nullptr || !task->boundForSleep || task->state != ecs::TaskState::Arrived)) {
				continue;
			}
			// He lies with his hips where he stood, or with his head where the item he sleeps on puts it, his feet the way he
			// faces.
			const auto*				heading = ecsWorld->getComponent<ecs::Rotation>(entity);
			const float				headingRadians = heading != nullptr ? heading->radians : 0.0F;
			glm::vec2				toFeet{std::cos(headingRadians), std::sin(headingRadians)};
			world::WorldPoint		hips = location.point;
			const ecs::CreaturePose pose = action.asleep() ? ecs::creaturePose(*ecsWorld, entity) : ecs::poseToSleepIn(*ecsWorld, entity);
			if (pose.turnRadians.has_value()) {
				toFeet = {-std::sin(*pose.turnRadians), std::cos(*pose.turnRadians)};
			}
			if (pose.point.has_value()) {
				hips = *pose.point + toFeet * kSleeperHeadToHips;
			}
			const auto*			 body = ecsWorld->getComponent<ecs::Body>(entity);
			const float			 feet = body != nullptr ? body->height * body->legs : kSleeperFeet;
			const float			 head = body != nullptr ? body->height - feet : kSleeperHead;
			const ecs::GroundBox lying{
				.center = toFeet * ((feet - head) * 0.5F), .half = {(feet + head) * 0.5F, kSleeperHalfWidth}, .along = toFeet
			};
			survey.occupants.push_back({hips, lying, lying, 0, false, true});
		}
		if (!dropDef.empty()) {
			const auto& [bounds, item] = layoutInputs(dropDef);
			survey.dropped = {
				.drawn = [bounds, item](uint32_t quantity) { return pileGround(bounds, 1.0F, item, quantity); },
				.fullest = pileGround(bounds, 1.0F, item, worldview::fullestPile(item)),
			};
		}
		return survey;
	}

	ecs::DropGround::AtBox PlacementSystem::offWallsAndDoorways(const world::Frame& frame, const DropReach& within) const {
		std::vector<std::vector<glm::vec2>> solid = wallRings(frame);
		for (const ecs::FootprintBounds& doorway : doorways ? doorways() : std::vector<ecs::FootprintBounds>{}) {
			if (std::ranges::all_of(doorway.ring, [&frame](const world::WorldPoint& point) { return frame.reaches(point); })) {
				std::ranges::transform(doorway.ring, std::back_inserter(solid.emplace_back()), [&frame](const world::WorldPoint& point) {
					return frame.meters(point);
				});
			}
		}
		return [frame, rings = ringsNear(solid, frame.meters(within.at), frame.meters(within.fallback), within.reach)](
				   world::WorldPoint point, const ecs::GroundBox& covered
			   ) {
			const std::vector<glm::vec2> box = boxAround(frame.meters(point) + covered.center, covered.half);
			return std::ranges::none_of(rings, [&box](const std::vector<glm::vec2>& ring) { return construction::ringsMeet(box, ring); });
		};
	}

	ecs::DropGround::AtBox
	PlacementSystem::offThings(const world::Frame& frame, const std::vector<ecs::FootprintBounds>& sites, const DropReach& within) const {
		struct Ground {
			std::vector<glm::vec2>				outer;
			std::vector<std::vector<glm::vec2>> holes;
		};
		std::vector<Ground> grounds;
		const auto			metersOf = [&frame](const world::PointRing& points) {
			 std::vector<glm::vec2> ring;
			 ring.reserve(points.size());
			 for (const world::WorldPoint& point : points) {
				 ring.push_back(frame.meters(point));
			 }
			 return ring;
		};
		for (const ecs::FootprintBounds& site : sites) {
			if (!std::ranges::all_of(site.ring, [&frame](const world::WorldPoint& point) { return frame.reaches(point); })) {
				continue;
			}
			std::vector<glm::vec2> outer = metersOf(site.ring);
			if (!ringNear(outer, frame.meters(within.at), frame.meters(within.fallback), within.reach)) {
				continue;
			}
			Ground& ground = grounds.emplace_back(Ground{.outer = std::move(outer), .holes = {}});
			std::ranges::transform(site.holes, std::back_inserter(ground.holes), metersOf);
		}
		return [frame, grounds = std::move(grounds), items = placedItems()](world::WorldPoint point, const ecs::GroundBox& covered) {
			const glm::vec2				 center = frame.meters(point) + covered.center;
			const std::vector<glm::vec2> box = boxAround(center, covered.half);
			const auto					 meetsBox = [&box](const std::vector<glm::vec2>& ring) { return construction::ringsMeet(box, ring); };
			if (std::ranges::any_of(grounds, [&box](const Ground& ground) {
					return construction::ringMeetsRegion(box, ground.outer, ground.holes);
				})) {
				return false;
			}
			if (items == nullptr) {
				return true;
			}
			std::vector<const ecs::PlacedItemIndex::Entry*> near;
			items->query(frame, center - covered.half, center + covered.half, near);
			return std::ranges::none_of(near, [&](const ecs::PlacedItemIndex::Entry* entry) {
				const auto meetsBoxIn = [&](const std::vector<glm::vec2>& ring) { return meetsBox(ringIn(frame, entry->frame, ring)); };
				return std::ranges::any_of(entry->world.reserved, meetsBoxIn) || std::ranges::any_of(entry->world.flat, meetsBoxIn) ||
					   std::ranges::any_of(entry->world.useAreas, [&](const std::vector<assets::AreaPolygon>& area) {
						   return std::ranges::any_of(area, [&](const assets::AreaPolygon& polygon) { return meetsBoxIn(polygon.outer); });
					   });
			});
		};
	}

	bool PlacementSystem::nothingPlacedBlocks(world::WorldPoint point) const {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const float					 reach = nav::placedObstacleReachMeters(registry);
		return placementExecutor != nullptr &&
			   std::ranges::none_of(placementExecutor->placedNear(point, reach), [&](const assets::PlacementExecutor::PlacedHit& hit) {
				   const auto* def = registry.getDefinition(hit.entity->defName);
				   if (def == nullptr) {
					   return false;
				   }
				   const assets::CollisionShape& collision = def->collisionFor(hit.entity->traits.ageClass);
				   return collision.blocks() &&
						  glm::length(world::Frame::at(point).meters(hit.point)) <= collision.reachMeters() * std::abs(hit.entity->scale);
			   });
	}

	void PlacementSystem::dropPiles(
		ecs::Goods goods, world::WorldPoint at, world::WorldPoint fallback, ecs::DropOrder order, bool keepsOffParts
	) {
		const std::string			   defName = goods.defName();
		const uint32_t				   quantity = goods.quantity();
		const assets::AssetRegistry&   registry = assets::AssetRegistry::Get();
		const assets::AssetDefinition* def = registry.getDefinition(defName);
		const uint32_t				   cap = def != nullptr && def->itemProperties.has_value() ? def->itemProperties->stackSize : UINT32_MAX;

		std::vector<ecs::FootprintBounds> sites = groundKeptClear(
			at, order == ecs::DropOrder::CloseFirst &&
					std::ranges::none_of(goods.uniqueItems(), [this](ecs::EntityID item) { return ecs::isLaidBy(*ecsWorld, item); })
		);
		// Gear laid by for the night keeps off a site, where it would be carried off from beside its sleeper.
		if (fallback != at || order == ecs::DropOrder::WideFirst) {
			if (sitesBeingCleared) {
				sites = ecs::sitesToKeepOff(at, std::move(sites), sitesBeingCleared());
			}
			if (partsBeingCleared && !keepsOffParts) {
				sites = ecs::sitesToKeepOff(at, std::move(sites), partsBeingCleared());
			}
		}
		const GroundSurvey						survey = groundSurvey(defName, sites);
		const world::Frame						frame = world::Frame::at(at);

		const DropReach							within{.at = at, .fallback = fallback, .reach = ecs::dropSearchReach(survey.dropped.fullest)};

		// In the room the goods are dropped in, or came from.
		const auto								acrossFromSpot = acrossBuiltWalls(at, within);
		std::function<bool(world::WorldPoint)> acrossFromSource;
		if (fallback != at) {
			acrossFromSource = acrossBuiltWalls(fallback, within);
		}
		// The nav mesh still holds the trunk of a tree felled this frame, so its stump reads as an obstacle.
		const bool atStump = fallback != at && navigation != nullptr && !navigation->isValidPosition(at) && navigation->isOnMesh(at) &&
							 nothingPlacedBlocks(at);
		const auto isGround = [&](world::WorldPoint point) {
			return navigation != nullptr && (!acrossFromSpot(point) || (acrossFromSource && !acrossFromSource(point))) &&
				   (navigation->isValidPosition(point) || (atStump && point == at));
		};
		const ecs::DropGround::AtBox offTheWalls = offWallsAndDoorways(frame, within);
		const ecs::DropGround::AtBox offTheThings = offThings(frame, sites, within);
		const auto planned = [&](const std::vector<ecs::GroundOccupant>& occupants, ecs::DropGround::AtPoint ground,
								 ecs::DropGround::AtBox offWhat, ecs::DropSearch until) {
			return ecs::resourcePileDrops(
				cap, quantity, at, survey.dropped, occupants,
				{.isGround = std::move(ground),
				 .kept = [&sites](world::WorldPoint point) { return ecs::anyFootprintContains(sites, point); },
				 .offWalls = offTheWalls,
				 .offThings = std::move(offWhat)},
				fallback, until, order
			);
		};
		ecs::PileDropPlan plan = planned(survey.occupants, isGround, offTheThings, ecs::DropSearch::Anywhere);

		// Whether water that can be waded lies under any of the ground covered, read at points no farther apart than
		// the narrowest stream is likely to be.
		const auto inFord = [&](world::WorldPoint point, const ecs::GroundBox& covered) {
			constexpr float kSpacingMeters = 0.2F;
			const glm::vec2 low = frame.meters(point) + covered.center - covered.half;
			const glm::vec2 size = covered.half * 2.0F;
			const int		columns = 1 + static_cast<int>(std::ceil(size.x / kSpacingMeters));
			const int		rows = 1 + static_cast<int>(std::ceil(size.y / kSpacingMeters));
			for (int column = 0; column <= columns; ++column) {
				for (int row = 0; row <= rows; ++row) {
					const glm::vec2	   along{static_cast<float>(column) / columns, static_cast<float>(row) / rows};
					const std::int32_t triangle = navigation->navMesh().locate(frame.point(low + size * along).place());
					if (triangle >= 0 && nav::globe::isInFord(navigation->navMesh(), triangle)) {
						return true;
					}
				}
			}
			return false;
		};
		const auto pileInFord = [&](std::size_t index, uint32_t units) {
			return inFord(survey.occupants[index].position, survey.dropped.drawn(units));
		};
		const auto reachesFord = [&](const ecs::PileDropPlan& laid) {
			return std::ranges::any_of(laid.spawns, [&](const auto& spawn) { return inFord(spawn.first, survey.dropped.drawn(spawn.second)); }) ||
				   std::ranges::any_of(laid.topUps, [&](const auto& topUp) {
					   return pileInFord(topUp.first, survey.occupants[topUp.first].quantity + topUp.second);
				   });
		};

		// A plan that reaches into a stream gives way to one on the bank, where the dry ground is joined to where the
		// goods are, holds them all with nothing lain on, and is at most two ring steps farther from `at`.
		if (navigation != nullptr && reachesFord(plan)) {
			std::vector<ecs::GroundOccupant> occupants = survey.occupants;
			for (std::size_t index = 0; index < occupants.size(); ++index) {
				if (occupants[index].sameDef && pileInFord(index, occupants[index].quantity)) {
					occupants[index].sameDef = false; // still in the way, but not added to
				}
			}
			const world::WorldPoint source = navigation->nearestPathablePoint(fallback).value_or(fallback);
			// A stump, still a trunk in the mesh, is joined to nothing yet.
			const auto joined = [&](world::WorldPoint point) {
				return isGround(point) && ((atStump && point == at) || navigation->connected(source, point));
			};
			const auto				dry = [&](world::WorldPoint point, const ecs::GroundBox& covered) {
				 return !inFord(point, covered) && offTheThings(point, covered);
			};
			const auto unitsIn = [](const ecs::PileDropPlan& laid) {
				uint32_t units = 0;
				for (const auto& [index, added] : laid.topUps) {
					units += added;
				}
				for (const auto& [point, pileQuantity] : laid.spawns) {
					units += pileQuantity;
				}
				return units;
			};
			// How far from `at` the plan's farthest pile lies.
			const auto reachOf = [&](const ecs::PileDropPlan& laid) {
				const glm::vec2 from = frame.meters(at);
				float			farthest = 0.0F;
				for (const auto& [index, added] : laid.topUps) {
					farthest = std::max(farthest, glm::distance(from, frame.meters(survey.occupants[index].position)));
				}
				for (const auto& [point, pileQuantity] : laid.spawns) {
					farthest = std::max(farthest, glm::distance(from, frame.meters(point)));
				}
				return farthest;
			};
			ecs::PileDropPlan onTheBank = planned(occupants, joined, dry, ecs::DropSearch::Clear);
			if (unitsIn(onTheBank) == quantity &&
				reachOf(onTheBank) <= reachOf(plan) + 2.0F * ecs::dropRingStep(survey.dropped.fullest)) {
				plan = std::move(onTheBank);
			}
		}
		const uint32_t defNameId = registry.getDefNameId(defName);
		for (const auto& [index, added] : plan.topUps) {
			ecs::layOnPile(*survey.stacks[index], goods.split(added));
			ecs::rememberLandedPile(*ecsWorld, defNameId, survey.occupants[index].position, fallback);
		}
		for (const auto& [point, pileQuantity] : plan.spawns) {
			ecs::makeLoosePile(*ecsWorld, spawnEntity(defName, point, 0), point, goods.split(pileQuantity));
			ecs::rememberLandedPile(*ecsWorld, defNameId, point, fallback);
		}
		LOG_INFO(
			Game,
			"Dropped %u x '%s' at %s: topped up %zu piles, spawned %zu",
			quantity,
			defName.c_str(),
			ecs::pointText(at).c_str(),
			plan.topUps.size(),
			plan.spawns.size()
		);
	}

	world::WorldPoint PlacementSystem::crateSetDownSpot(world::WorldPoint atPoint) const {
		// Worked in a frame at the colonist's feet.
		const world::Frame						frame = world::Frame::at(atPoint);
		const glm::vec2							at = frame.meters(atPoint);
		std::vector<ecs::FootprintBounds>		sites = groundKeptClear(atPoint, true);
		for (const auto* cleared : {&sitesBeingCleared, &partsBeingCleared}) {
			if (*cleared) {
				std::vector<ecs::FootprintBounds> letGoOfOn = (*cleared)();
				std::erase_if(letGoOfOn, [&](const ecs::FootprintBounds& site) { return site.metersToEdge(atPoint) <= kStopsShortMeters; });
				sites = ecs::sitesToKeepOff(atPoint, std::move(sites), letGoOfOn);
			}
		}
		const std::vector<ecs::FootprintBounds> floorsLeft = floorsLeftBeside(atPoint);
		const std::vector<ecs::GroundOccupant>	occupants = groundSurvey({}, sites).occupants;
		const glm::vec2							center = worldview::packagedFootprintCenter(at);
		const DropReach							within{
										.at = atPoint, .fallback = frame.point(center), .reach = ecs::dropSearchReach(kCrateGround)
		};
		const ecs::DropGround::AtBox offTheWalls = offWallsAndDoorways(frame, within);
		const ecs::DropGround::AtBox offThePlanned = offThings(frame, sites, within);
		const ecs::DropGround::AtBox offTheFloorsLeft = offThings(frame, floorsLeft, within);

		// Ground on the colonist's own side: connected to `at` over the mesh (never beyond water), and in a straight line
		// from him that crosses no built wall. The mesh's components read every wall open, so the line is what keeps a crate
		// in the room he stands in. The crate keeps off planned walls as well as built ones, but only a built one stops
		// him reaching across.
		const auto acrossAWall = acrossBuiltWalls(atPoint, within);
		const auto clearGround = [&](glm::vec2 center) {
			return navigation != nullptr && !acrossAWall(frame.point(center)) && navigation->isValidPosition(frame.point(center));
		};
		const auto reachable = [&](glm::vec2 center) { return clearGround(center) && navigation->connected(atPoint, frame.point(center)); };
		const auto buildable = [&](glm::vec2 center) {
			return navigation != nullptr && navigation->isAreaBuildableNow(pointsOf(frame, construction::takenIn(boxAround(center, kCrateGround.half))));
		};

		const auto spotOn = [&](const std::function<bool(glm::vec2)>& ground, bool onBuildable, ecs::DropSearch until,
								bool onFloorsLeft = true) -> std::optional<glm::vec2> {
			const ecs::PileDropPlan plan = ecs::resourcePileDrops(
				1, 1, frame.point(center), {.drawn = [](uint32_t) { return kCrateGround; }, .fullest = kCrateGround}, occupants,
				{.isGround = [&](world::WorldPoint point) { return ground(frame.meters(point)); },
				 .kept = [&](world::WorldPoint point) { return ecs::anyFootprintContains(sites, point); },
				 .offWalls = offTheWalls,
				 .offThings =
					 [&](world::WorldPoint point, const ecs::GroundBox& covered) {
						 return (!onBuildable || buildable(frame.meters(point))) && offThePlanned(point, covered) &&
								(onFloorsLeft || offTheFloorsLeft(point, covered));
					 }},
				std::nullopt, until
			);
			return plan.spawns.empty() ? std::nullopt : std::optional<glm::vec2>(frame.meters(plan.spawns.front().first));
		};
		// Buildable ground is given up before anything is lain on, and the ground he can reach only when there is none.
		std::optional<glm::vec2> spot;
		if (!floorsLeft.empty()) {
			spot = spotOn(reachable, true, ecs::DropSearch::Clear, /*onFloorsLeft=*/false);
			if (spot.has_value() && glm::distance(*spot, center) > kOffFloorReachMeters) {
				spot.reset();
			}
		}
		if (!spot.has_value()) {
			spot = spotOn(reachable, true, ecs::DropSearch::Clear);
		}
		if (!spot.has_value()) {
			spot = spotOn(reachable, false, ecs::DropSearch::OnGround);
		}
		if (!spot.has_value()) {
			spot = spotOn(clearGround, false, ecs::DropSearch::Anywhere);
		}
		return frame.point(at + (spot.value_or(center) - center));
	}

	ecs::EntityID PlacementSystem::spawnCrate(const std::string& defName, world::WorldPoint station) {
		const world::WorldPoint spot = crateSetDownSpot(station);
		const ecs::EntityID		entity = spawnEntity(defName, spot, 0);
		ecs::package(*ecsWorld, entity, ecs::Packaged{});
		LOG_INFO(Game, "Crated '%s' at %s, awaiting placement", defName.c_str(), ecs::pointText(spot).c_str());
		return entity;
	}

	ecs::ItemOutlines
	PlacementSystem::outlinesAt(const std::string& defName, const world::Frame& frame, world::WorldPoint point, uint32_t turnQuanta) const {
		const assets::AssetRegistry&   registry = assets::AssetRegistry::Get();
		const assets::AssetDefinition* def = registry.getDefinition(defName);
		if (def == nullptr || def->parts == nullptr) {
			return {};
		}
		const ecs::PlacedItemIndex* items = placedItems();
		return ecs::placedOutlines(
			items != nullptr ? items->outlinesOf(defName, registry) : ecs::itemOutlines(*def), frame.meters(point), assets::turnRadiansFromQuanta(turnQuanta)
		);
	}

	std::optional<construction::PlacementRefusal>
	PlacementSystem::refusalAt(const std::string& defName, world::WorldPoint point, uint32_t turnQuanta, ecs::EntityID ignore, PlacementRules rules) const {
		const std::optional<Refusal> refused = refusedAt(defName, point, turnQuanta, ignore, rules);
		return refused.has_value() ? std::optional<construction::PlacementRefusal>(refused->reason) : std::nullopt;
	}

	std::string PlacementSystem::Refusal::label() const {
		return reason == construction::PlacementRefusal::OnField ? "Overlaps " + field
																 : std::string(construction::placementRefusalLabel(reason));
	}

	std::optional<PlacementSystem::Refusal>
	PlacementSystem::refusedAt(const std::string& defName, world::WorldPoint point, uint32_t turnQuanta, ecs::EntityID ignore, PlacementRules rules) const {
		if (!isPartsDef(defName)) {
			return Refusal{.reason = construction::PlacementRefusal::NotPlaceable};
		}
		if (construction::tooCloseToPole(point)) {
			return Refusal{.reason = construction::PlacementRefusal::TooCloseToPole};
		}
		// Every rule is read in the item's frame.
		const world::Frame			frame = world::Frame::at(point);
		const ecs::PlacedItemIndex* items = placedItems();
		const ecs::ItemOutlines		held = outlinesAt(defName, frame, point, turnQuanta);
		if (items != nullptr) {
			if (std::optional<construction::PlacementRefusal> body = construction::bodyRefusal(*items, frame, wallRings(frame), held, ignore)) {
				return Refusal{.reason = *body};
			}
		}
		if (std::optional<construction::PlacementRefusal> indoor = indoorRefusal(defName, frame, held)) {
			return Refusal{.reason = *indoor};
		}
		if (constructionWorld != nullptr && construction::bodyMeetsRemoval(*constructionWorld, frame, held)) {
			return Refusal{.reason = construction::PlacementRefusal::BeingRemoved};
		}
		if (const construction::DrawnArea* field = drawnAreas != nullptr ? construction::fieldUnder(*drawnAreas, frame, held) : nullptr) {
			return Refusal{.reason = construction::PlacementRefusal::OnField, .field = field->name};
		}
		if (!footprintBuildableNow(defName, point, turnQuanta)) {
			return Refusal{.reason = construction::PlacementRefusal::NotBuildableGround};
		}
		const ecs::PlayerVisibilitySystem* visibility =
			rules == PlacementRules::Player && ecsWorld != nullptr ? ecs::PlayerVisibilitySystem::gate(*ecsWorld) : nullptr;
		if (visibility != nullptr &&
			!std::ranges::all_of(footprintAt(defName, frame, point, turnQuanta), [visibility, &frame](const std::vector<glm::vec2>& ring) {
				return visibility->covers(pointsOf(frame, ring));
			})) {
			return Refusal{.reason = construction::PlacementRefusal::Unexplored};
		}
		if (items == nullptr) {
			return std::nullopt;
		}
		if (std::optional<construction::PlacementRefusal> clearance = construction::clearanceRefusal(*items, frame, wallRings(frame), held, ignore)) {
			return Refusal{.reason = *clearance};
		}
		return useRefusal(*items, frame, held, point, assets::turnRadiansFromQuanta(turnQuanta), ignore, visibility);
	}

	std::optional<PlacementSystem::Refusal> PlacementSystem::useRefusal(
		const ecs::PlacedItemIndex& items, const world::Frame& frame, const ecs::ItemOutlines& held, world::WorldPoint position,
		float turnRadians, ecs::EntityID ignore, const ecs::PlayerVisibilitySystem* visibility
	) const {
		if (navigation == nullptr) {
			return std::nullopt;
		}
		// Rule 8: some use area of its own has room, with its collider and the walls, blueprints among them, counted.
		const ecs::UseInputs own{
			.navigation = *navigation, .items = items, .visibility = visibility, .extraObstacles = wallRings(frame), .self = ignore, .ignore = ignore
		};
		switch (ecs::judgeUse(own, held, frame, position, turnRadians).use) {
			case ecs::UseState::Blocked:
				return Refusal{.reason = construction::PlacementRefusal::NoRoomToUse};
			case ecs::UseState::Unexplored:
				return Refusal{.reason = construction::PlacementRefusal::UseAreaUnexplored};
			case ecs::UseState::Usable:
				break;
		}
		// Rule 9: no other item that has room now is left with none once this collider stands here.
		if (held.collider.empty()) {
			return std::nullopt;
		}
		glm::vec2 lower = held.collider.front().front();
		glm::vec2 upper = lower;
		for (const std::vector<glm::vec2>& ring : held.collider) {
			for (const glm::vec2 point : ring) {
				lower = glm::min(lower, point);
				upper = glm::max(upper, point);
			}
		}
		const glm::vec2								 reach{assets::kLargestColonistRadiusMeters, assets::kLargestColonistRadiusMeters};
		std::vector<const ecs::PlacedItemIndex::Entry*> near;
		items.query(frame, lower - reach, upper + reach, near);
		for (const ecs::PlacedItemIndex::Entry* other : near) {
			if (other->entity == ignore || other->use != ecs::UseState::Usable || other->world.useAreas.empty()) {
				continue;
			}
			// Its use areas' box, in this frame.
			const glm::vec2 useLower = frame.meters(other->frame.point(other->useLower));
			const glm::vec2 useUpper = frame.meters(other->frame.point(other->useUpper));
			if (useLower.x > upper.x + reach.x || useUpper.x < lower.x - reach.x || useLower.y > upper.y + reach.y || useUpper.y < lower.y - reach.y) {
				continue;
			}
			// Judged in its own frame, the ghost's collider read into it.
			std::vector<std::vector<glm::vec2>> collider;
			collider.reserve(held.collider.size());
			for (const std::vector<glm::vec2>& ring : held.collider) {
				collider.push_back(ringIn(other->frame, frame, ring));
			}
			const ecs::UseInputs beside{
				.navigation = *navigation, .items = items, .visibility = visibility, .extraObstacles = std::move(collider), .self = other->entity,
				.ignore = ignore
			};
			if (ecs::judgeUse(beside, other->world, other->frame, other->position, other->turnRadians).use != ecs::UseState::Usable) {
				return Refusal{.reason = construction::PlacementRefusal::BlocksAnotherItem, .blocks = other->entity};
			}
		}
		return std::nullopt;
	}

	bool PlacementSystem::isPartsDef(const std::string& defName) {
		const auto* def = assets::AssetRegistry::Get().getDefinition(defName);
		return def != nullptr && def->parts != nullptr;
	}

	bool PlacementSystem::handleRelease(float screenX, float screenY, int viewportW, int viewportH, bool freeform) {
		if (placementMode.state() != PlacementState::Placing) {
			return false;
		}

		// The release position goes through the same move evaluation, so a press, drag and release inside one frame still
		// count as a turn; then the record can have moved since, so refuse on what is seen now.
		handleMouseMove(screenX, screenY, viewportW, viewportH, freeform);
		if (!placementMode.isActive()) {
			return false;
		}
		settleGhost(placementMode.ghostTurnQuanta());
		const bool turnedByDrag = press.has_value() && press->turning;
		press.reset();
		lastMove.reset();
		if (turnedByDrag) {
			// The drag only turned the item; the turn stays and the ghost goes back to following the pointer.
			return false;
		}
		return placementMode.tryPlace();
	}

	void PlacementSystem::dropPress() {
		press.reset();
		lastMove.reset();
	}

	bool PlacementSystem::takeReleaseOfCancelledPress() {
		return std::exchange(cancelledPress, false);
	}

	void PlacementSystem::leftButtonUp() {
		cancelIfCrateGone();
		if (press.has_value()) {
			dropPress();
		}
		cancelledPress = false;
	}

	void PlacementSystem::cancel() {
		if (!placementMode.isActive()) {
			return;
		}

		placementMode.cancel();
		relocatingEntityId = ecs::EntityID{0};
		refusal.reset();
		cancelledPress = press.has_value();
		dropPress();
	}

	void PlacementSystem::render(worldview::InstancedEntityRenderer& itemViews, int viewportW, int viewportH, float uiScale) {
		if (camera == nullptr) {
			return;
		}

		ghostRenderer.beginFrame();
		// Render active placement ghost (during placement mode), once the pointer has given it a position
		if (placementMode.state() == PlacementState::Placing && placementMode.ghostPosition().isSomewhere()) {
			ghostRenderer.render(
				itemViews, placementMode.selectedDefName(), placementMode.ghostPosition(), placementMode.ghostTurnQuanta(), *camera,
				viewportW, viewportH, true,
				placementMode.isValidPlacement(),
				uiScale
			);
			// The item it would block: its use areas, refused (rotatable-placed-items 14.4).
			const ecs::PlacedItemIndex*		   items = placedItems();
			const ecs::EntityID				   blockedItem = refusal ? refusal->blocks : ecs::kInvalidEntity;
			const ecs::PlacedItemIndex::Entry* blocked = items != nullptr && blockedItem != ecs::kInvalidEntity ? items->find(blockedItem) : nullptr;
			if (blocked != nullptr) {
				ghostRenderer.renderBlockedUseAreas(
					blocked->defName, blocked->position, assets::turnQuantaFromRadians(blocked->turnRadians), *camera, viewportW,
					viewportH, uiScale
				);
			}
			if (refusal.has_value()) {
				// Right of the ghost's outlines and the blocked item's areas, so the label covers none of what it explains.
				const world::WorldPoint ghost = placementMode.ghostPosition();
				const world::Frame		frame = world::Frame::at(ghost);
				const ecs::ItemOutlines held = outlinesAt(placementMode.selectedDefName(), frame, ghost, placementMode.ghostTurnQuanta());
				const worldview::ViewFrame view(ghost, camera->ground());
				float					right = 0.0F;
				const auto				reach = [&](const std::vector<glm::vec2>& ring) {
					 for (const glm::vec2 point : ring) {
						 right = std::max(right, view.meters(frame.point(point)).x);
					 }
				};
				std::ranges::for_each(held.collider, reach);
				std::ranges::for_each(held.reserved, reach);
				for (const std::vector<assets::AreaPolygon>& area : held.useAreas) {
					for (const assets::AreaPolygon& polygon : area) {
						reach(polygon.outer);
					}
				}
				if (blocked != nullptr) {
					const glm::vec2 low = blocked->useLower;
					const glm::vec2 high = blocked->useUpper;
					for (const glm::vec2 corner : {low, glm::vec2{high.x, low.y}, high, glm::vec2{low.x, high.y}}) {
						right = std::max(right, view.meters(blocked->frame.point(corner)).x);
					}
				}
				ghostRenderer.renderRefusal(
					refusal->label(), view.point(glm::vec2{right, 0.0F}), *camera, viewportW, viewportH, uiScale
				);
			}
		}

		// Render ghosts for all packaged items waiting to be installed, carried or not, at their target's turn
		if (ecsWorld != nullptr) {
			for (auto [entity, packaged, appearance] : ecsWorld->view<ecs::Packaged, ecs::Appearance>()) {
				if (const std::optional<PendingInstall> install = pendingInstall(*ecsWorld, entity, packaged)) {
					ghostRenderer.render(
						itemViews,
						appearance.defName,
						install->point,
						install->turnQuanta,
						*camera,
						viewportW,
						viewportH,
						false, // a pending install
						true,  // Valid placement (already confirmed)
						uiScale
					);
				}
			}
		}
		ghostRenderer.endFrame();
	}

	ecs::EntityID PlacementSystem::place(const std::string& defName, world::WorldPoint point, uint32_t turnQuanta) {
		const assets::AssetDefinition* site = assets::AssetRegistry::Get().siteOf(defName);
		return setUp(site != nullptr ? site->defName : defName, point, turnQuanta);
	}

	ecs::EntityID PlacementSystem::setUp(const std::string& defName, world::WorldPoint point, uint32_t turnQuanta) {
		const ecs::EntityID thing = spawnEntity(defName, point, turnQuanta);
		if (thing == ecs::kInvalidEntity) {
			return thing;
		}
		const auto& registry = assets::AssetRegistry::Get();
		if (auto* items = ecsWorld->tryGetSystem<ecs::PlacedItemSystem>(); items != nullptr) {
			items->items().setInstalled(thing, defName, point, assets::turnRadiansFromQuanta(turnQuanta), registry);
		}
		if (const assets::AssetDefinition* definition = registry.getDefinition(defName); definition != nullptr && definition->isSite()) {
			orderWork(defName, point);
		}
		return thing;
	}

	void PlacementSystem::orderWork(const std::string& defName, world::WorldPoint point) {
		const auto&		 registry = assets::AssetRegistry::Get();
		const uint32_t	 defNameId = registry.getDefNameId(defName);
		ecs::MarkSystem* marks = ecsWorld->tryGetSystem<ecs::MarkSystem>();
		const auto		 kind = marks != nullptr ? marks->regionKindOf(defNameId) : assets::EntryHandle<assets::MarkEntry>{};
		if (!kind.valid()) {
			return;
		}
		marks->registry().mark(kind, defNameId, point, ecs::simulationSeconds(*ecsWorld));
		for (auto [colonist, memory, member] : ecsWorld->view<ecs::Memory, ecs::ColonyMember>()) {
			memory.rememberWorldEntity(point, defNameId, registry.getCapabilityMask(defNameId), ecs::KeptPlaces(*ecsWorld, colonist));
		}
	}

	ecs::EntityID PlacementSystem::spawnEntity(const std::string& defName, world::WorldPoint point, uint32_t turnQuanta) {
		if (ecsWorld == nullptr) {
			LOG_ERROR(Game, "PlacementSystem: no world set");
			return ecs::EntityID{0};
		}

		// Create ECS entity with components needed for rendering
		auto entity = ecsWorld->createEntity();

		ecs::setPosition(*ecsWorld, entity, point);
		ecsWorld->addComponent<ecs::Rotation>(entity, ecs::Rotation{assets::turnRadiansFromQuanta(turnQuanta)});
		auto&		assetRegistry = assets::AssetRegistry::Get();
		const auto* assetDef = assetRegistry.getDefinition(defName);
		ecs::Appearance appearance{defName, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}};
		if (assetDef != nullptr && placementExecutor != nullptr) {
			const double			   radiusMeters = static_cast<double>(world::WorldGrid::active().planet().radiusMillimeters()) * 1e-3;
			const world::globe::Groves groves(radiusMeters, worldSeed);
			appearance.traits = assets::globe::plantTraits({.def = *assetDef, .groves = groves, .place = point.place(), .worldSeed = worldSeed});
		}
		ecsWorld->addComponent<ecs::Appearance>(entity, std::move(appearance));

		// Check if this is a crafting station or storage container

		if (assetDef != nullptr && assetDef->capabilities.craftable.has_value()) {
			// Crafting station - add WorkQueue plus a material store Inventory. Colonists haul
			// recipe inputs INTO this store during provisioning (like a build site holds its
			// delivered materials), and the Craft action consumes them from here.
			ecsWorld->addComponent<ecs::WorkQueue>(entity, ecs::WorkQueue{});
			ecsWorld->addComponent<ecs::Inventory>(entity, ecs::Inventory::createForStorage());
			LOG_INFO(Game, "Spawned station '%s' at %s with WorkQueue and material store", defName.c_str(), ecs::pointText(point).c_str());
		} else if (assetDef != nullptr && assetDef->capabilities.storage.has_value()) {
			// Storage container - add Inventory configured from StorageCapability
			const auto&	   storageCap = assetDef->capabilities.storage.value();
			ecs::Inventory inventory{};
			inventory.maxCapacity = storageCap.maxCapacity; // slot count; per-stack cap is each item's own stackSize
			ecsWorld->addComponent<ecs::Inventory>(entity, inventory);

			const ecs::StorageConfiguration config = ecs::StorageConfiguration::createDefault(storageCap);
			ecsWorld->addComponent<ecs::StorageConfiguration>(entity, config);

			LOG_INFO(
				Game,
				"Spawned storage '%s' at %s with Inventory (capacity=%u) and %zu storage rules",
				defName.c_str(),
				ecs::pointText(point).c_str(),
				storageCap.maxCapacity,
				config.getRuleCount()
			);
		} else {
			LOG_INFO(Game, "Spawned '%s' at %s", defName.c_str(), ecs::pointText(point).c_str());
		}
		// Furniture of every kind holds the chunks under it, a station or a storage container or a plain piece.
		if (assetDef != nullptr && assetDef->parts != nullptr) {
			ecs::holdAsItem(*ecsWorld, entity);
		}

		// Harvestables with a resource pool need that pool seeded, as a placed chunk seeds its own from the chunk's
		// candidate's key (PlacementExecutor::storeChunkResult). Without this a dev- or tool-placed tree has no wood to give
		// and a chop withdraws nothing. A spawn is no candidate, so its pool rolls from its place.
		if (placementExecutor != nullptr && assetDef != nullptr && assetDef->capabilities.harvestable.has_value()) {
			const auto& harv = assetDef->capabilities.harvestable.value();
			if (harv.totalResourceMin > 0 && harv.totalResourceMax > 0) {
				const uint32_t initialCount =
					assets::draws::wholeBetween(resourcePoolSeed(defName, point, worldSeed), harv.totalResourceMin, harv.totalResourceMax);
				placementExecutor->initResourceCount(point, defName, initialCount);
			}
		}

		return entity;
	}

} // namespace world_sim
