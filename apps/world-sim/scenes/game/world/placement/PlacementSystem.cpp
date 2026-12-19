#include "PlacementSystem.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/PartsAsset.h>
#include <assets/RecipeRegistry.h>
#include <assets/TreeTraits.h>
#include <assets/TurnQuanta.h>
#include <assets/placement/PlacementExecutor.h>
#include <construction/ConstructionWorld.h>
#include <construction/ItemSnap.h>
#include <construction/RoomDetection.h>
#include <world/chunk/ChunkSampleResult.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldGrid.h>
#include <core/Vec2i64.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/EntityPosition.h>
#include <ecs/PointText.h>
#include <ecs/components/Transform.h>
#include <ecs/components/WorkQueue.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <ecs/systems/UseRoom.h>
#include <cedar/primitives/Primitives.h>
#include <cedar/utils/Log.h>
#include <utils/WorldHash.h>
#include <world/rendering/PackagedLayout.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <random>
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

		// Generation's numbering of a point until step 17 (docs/technical/world-coordinates.md section 13): float metres
		// east and north of the landing-laid sheet's zero, read only for a tree's traits on that sheet.
		glm::vec2 generationMeters(world::WorldPoint point) {
			const glm::dvec2 inChunk = point.metersInChunk();
			return glm::vec2(world::sheetMeters({.chunk = point.chunk(), .eastMeters = inChunk.x, .northMeters = inChunk.y}));
		}

		// The seed of a spawned harvestable's resource pool: the world seed, its def, and its whole millimetres inside its
		// chunk. Nothing absolute goes in, so a spawn shifted by whole chunks rolls the same pool (the translation gate,
		// docs/technical/world-coordinates.md section 10), and spawns a millimetre apart take different seeds anywhere.
		std::uint32_t resourcePoolSeed(const std::string& defName, world::WorldPoint point, std::uint64_t worldSeed) {
			const glm::dvec2 inChunk = point.metersInChunk();
			std::uint64_t	 hash = foundation::hashBytes(defName.data(), defName.size());
			hash = foundation::hashCombine(hash, worldSeed);
			hash = foundation::hashCombine(hash, static_cast<std::uint64_t>(std::llround(inChunk.x * 1000.0)));
			hash = foundation::hashCombine(hash, static_cast<std::uint64_t>(std::llround(inChunk.y * 1000.0)));
			return static_cast<std::uint32_t>(hash ^ (hash >> 32U));
		}
	} // namespace

	const ecs::PlacedItemIndex* PlacementSystem::placedItems() const {
		const ecs::PlacedItemSystem* system = ecsWorld != nullptr ? ecsWorld->tryGetSystem<ecs::PlacedItemSystem>() : nullptr;
		return system != nullptr ? &system->items() : nullptr;
	}

	const std::vector<std::vector<glm::vec2>>& PlacementSystem::wallRings(const world::Frame& frame) const {
		const std::uint64_t version = constructionWorld != nullptr ? constructionWorld->version() + 1 : 0;
		if (version != wallRingsVersion || wallRingsFrame != frame) {
			wallRingsCache =
				constructionWorld != nullptr ? construction::wallOutlines(*constructionWorld, frame) : std::vector<std::vector<glm::vec2>>{};
			wallRingsVersion = version;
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
		  constructionSites(args.constructionSites) {
		placementMode = PlacementMode{PlacementMode::Args{.onPlace = [this](const std::string& defName, world::WorldPoint point, uint32_t turnQuanta) {
			lastTurns[defName] = turnQuanta;
			if (relocatingEntityId != ecs::EntityID{0}) {
				// Set target position on packaged item - colonist will carry it there
				auto* packaged = ecsWorld->getComponent<ecs::Packaged>(relocatingEntityId);
				if (packaged != nullptr) {
					packaged->targetPosition = point;
					packaged->targetRotation = assets::turnRadiansFromQuanta(turnQuanta);
					LOG_INFO(
						Game,
						"Set placement target %s turned %u quanta for entity %u - awaiting colonist delivery",
						ecs::pointText(point).c_str(),
						turnQuanta,
						static_cast<uint32_t>(relocatingEntityId)
					);
					// Clear selection after successfully setting target
					if (callbacks.onSelectionCleared) {
						callbacks.onSelectionCleared();
					}
					relocatingEntityId = ecs::EntityID{0};
				} else {
					// Entity no longer has Packaged component - placement failed
					// Don't clear selection so user can see the issue and retry
					LOG_WARNING(
						Game,
						"Entity %u no longer has Packaged component - placement failed",
						static_cast<uint32_t>(relocatingEntityId)
					);
					relocatingEntityId = ecs::EntityID{0};
				}
			} else {
				// Spawning new entity
				spawnEntity(defName, point, turnQuanta);
			}
		}}};
	}

	void PlacementSystem::toggleBuildMenu() {
		switch (placementMode.state()) {
			case PlacementState::None: {
				// Open build menu
				placementMode.enterMenu();
				if (callbacks.onBuildMenuVisibility) {
					callbacks.onBuildMenuVisibility(true);
				}

				// Get innate recipes for the build menu
				auto& recipeRegistry = assets::RecipeRegistry::Get();
				auto  innateRecipes = recipeRegistry.getInnateRecipes();

				std::vector<BuildMenuItem> items;
				for (const auto* recipe : innateRecipes) {
					if (!recipe->outputs.empty()) {
						items.push_back({recipe->outputs[0].defName, recipe->label});
					}
				}

				if (callbacks.onShowBuildMenu) {
					callbacks.onShowBuildMenu(items);
				}
				break;
			}

			case PlacementState::MenuOpen:
			case PlacementState::Placing:
				// Cancel placement
				cancel();
				break;
		}
	}

	void PlacementSystem::selectBuildItem(const std::string& defName) {
		if (!isPartsDef(defName)) {
			LOG_WARNING(Game, "'%s' is not a parts def, so it can't be placed", defName.c_str());
			return;
		}
		const auto last = lastTurns.find(defName);
		placementMode.selectItem(defName, last != lastTurns.end() ? last->second : 0);
		dropPress();
		if (callbacks.onHideBuildMenu) {
			callbacks.onHideBuildMenu();
		}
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
		if (const auto* rotation = ecsWorld->getComponent<ecs::Rotation>(entityId); rotation != nullptr) {
			turnQuanta = assets::turnQuantaFromRadians(rotation->radians);
		}
		placementMode.selectItem(defName, turnQuanta);
		dropPress();
		LOG_INFO(Game, "Placing entity '%s' (entity %u)", defName.c_str(), static_cast<uint32_t>(entityId));
	}

	PlacementSystem::PointerState PlacementSystem::pointerState(world::WorldPoint pointer, bool freeform) const {
		PointerState state{
			.pointer = pointer, .freeform = freeform, .pressed = press.has_value(), .zoom = camera != nullptr ? camera->zoom() : 0.0F
		};
		if (constructionWorld != nullptr) {
			state.constructionVersion = constructionWorld->version();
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

	void PlacementSystem::handleMouseMove(float screenX, float screenY, int viewportW, int viewportH, bool freeform) {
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
		const std::optional<uint32_t> alignment = alignmentAt(constructionWorld, rawPoint, snappingAtZoom());
		settleGhost(construction::stepItemTurn(placementMode.ghostTurnQuanta(), direction, alignment, snappingAtZoom(), freeform));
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
				items->query(frame.point(raw - glm::vec2{reach, reach}), frame.point(raw + glm::vec2{reach, reach}), near);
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
		refusal = refused.has_value() ? std::optional<construction::PlacementRefusal>(refused->reason) : std::nullopt;
		blockedItem = refused.has_value() ? refused->blocks : ecs::kInvalidEntity;
		placementMode.updateGhost(position, turnQuanta, !refusal.has_value());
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

	world::WorldPoint PlacementSystem::crateSetDownSpot(world::WorldPoint atPoint, const std::vector<ecs::GroundOccupant>& occupants) const {
		// Worked in a frame at the colonist's feet.
		const world::Frame						   frame = world::Frame::at(atPoint);
		const glm::vec2							   at = frame.meters(atPoint);
		const ecs::PlacedItemIndex*				   items = placedItems();
		const std::vector<std::vector<glm::vec2>>& walls = wallRings(frame);
		std::vector<std::vector<glm::vec2>>		   sites;
		if (constructionSites) {
			for (const ecs::FootprintBounds& site : constructionSites()) {
				if (!std::ranges::all_of(site.ring, [&frame](const world::WorldPoint& point) { return frame.reaches(point); })) {
					continue;
				}
				std::vector<glm::vec2>& ring = sites.emplace_back();
				for (const world::WorldPoint& point : site.ring) {
					ring.push_back(frame.meters(point));
				}
			}
		}
		const glm::vec2 halfCrate{worldview::kCrateWidth * 0.5F, worldview::kCrateHeight * 0.5F};

		const auto crateBox = [&halfCrate](glm::vec2 center) {
			const glm::vec2 lower = center - halfCrate;
			const glm::vec2 upper = center + halfCrate;
			return std::vector<glm::vec2>{lower, {upper.x, lower.y}, upper, {lower.x, upper.y}};
		};
		// The crate's drawn box around a footprint center meets a construction site, a wall, or an item's reserved region (its
		// body among it), flat footprint, or use area.
		const auto kept = [&](glm::vec2 center) {
			const auto meetsCrate = [crate = crateBox(center)](const std::vector<glm::vec2>& ring) {
				return construction::ringsMeet(crate, ring);
			};
			if (std::ranges::any_of(sites, meetsCrate) || std::ranges::any_of(walls, meetsCrate)) {
				return true;
			}
			if (items == nullptr) {
				return false;
			}
			std::vector<const ecs::PlacedItemIndex::Entry*> near;
			items->query(frame.point(center - halfCrate), frame.point(center + halfCrate), near);
			return std::ranges::any_of(near, [&](const ecs::PlacedItemIndex::Entry* entry) {
				const auto meetsCrateIn = [&](const std::vector<glm::vec2>& ring) { return meetsCrate(ringIn(frame, entry->frame, ring)); };
				return std::ranges::any_of(entry->world.reserved, meetsCrateIn) || std::ranges::any_of(entry->world.flat, meetsCrateIn) ||
					   std::ranges::any_of(entry->world.useAreas, [&](const std::vector<assets::AreaPolygon>& area) {
						   return std::ranges::any_of(area, [&](const assets::AreaPolygon& polygon) { return meetsCrateIn(polygon.outer); });
					   });
			});
		};
		// Ground on the colonist's own side: connected to `at` over the mesh (never beyond water), and in a straight line
		// from him that crosses no built wall. The mesh's components read every wall open, so the line is what keeps a crate
		// in the room he stands in. A wall he stands in (a doorway, whose band runs whole across the opening) is no wall to
		// him. The crate keeps off planned walls as well as built ones (`kept`), but only a built one stops him reaching across.
		const std::vector<std::vector<glm::vec2>> builtWalls =
			constructionWorld != nullptr ? construction::wallOutlines(*constructionWorld, frame, construction::WallsOf::Built)
										 : std::vector<std::vector<glm::vec2>>{};

		const glm::vec2				 standHalf{kWallLineHalfWidth, kWallLineHalfWidth};
		const std::vector<glm::vec2> standing{
			at - standHalf, {at.x + standHalf.x, at.y - standHalf.y}, at + standHalf, {at.x - standHalf.x, at.y + standHalf.y}
		};
		std::vector<std::vector<glm::vec2>> blocking;
		for (const std::vector<glm::vec2>& wall : builtWalls) {
			if (!construction::ringsMeet(standing, wall)) {
				blocking.push_back(wall);
			}
		}
		const auto acrossAWall = [&](glm::vec2 center) {
			const glm::vec2 along = center - at;
			const float		length = glm::length(along);
			if (length < 1.0e-4F) {
				return false;
			}
			const glm::vec2				 side = glm::vec2{-along.y, along.x} * (kWallLineHalfWidth / length);
			const std::vector<glm::vec2> line{at + side, center + side, center - side, at - side};
			return std::ranges::any_of(blocking, [&line](const std::vector<glm::vec2>& wall) {
				return construction::ringsMeet(line, wall);
			});
		};
		const auto reachable = [&](glm::vec2 center) {
			return navigation != nullptr && navigation->connected(atPoint, frame.point(center)) && !acrossAWall(center);
		};
		const auto clearGround = [&](glm::vec2 center) {
			return navigation != nullptr && navigation->isValidPosition(frame.point(center));
		};
		const auto buildable = [&](glm::vec2 center) {
			return navigation != nullptr && navigation->isAreaBuildableNow(pointsOf(frame, construction::takenIn(crateBox(center))));
		};
		const glm::vec2 center = worldview::packagedFootprintCenter(at);

		const auto search = [&](const std::function<bool(glm::vec2)>& ground) {
			const ecs::PileDropPlan plan = ecs::resourcePileDrops(
				1, 1, frame.point(center), worldview::kPackagedFootprintRadius, occupants,
				[&](world::WorldPoint point) { return ground(frame.meters(point)); }, [&](world::WorldPoint point) { return kept(frame.meters(point)); }
			);
			return frame.meters(plan.spawns.front().first);
		};
		// Each search's own last resort lays the crate by clearance alone, so a spot that fails its search's ground test
		// sends it to the next: reachable buildable ground, then reachable clear ground, then any clear ground.
		const std::array<std::function<bool(glm::vec2)>, 3> grounds{
			[&](glm::vec2 point) { return buildable(point) && reachable(point); },
			[&](glm::vec2 point) { return clearGround(point) && reachable(point); },
			clearGround,
		};
		glm::vec2 spot = center;
		for (const std::function<bool(glm::vec2)>& ground : grounds) {
			spot = search(ground);
			if (ground(spot)) {
				break;
			}
		}
		return frame.point(at + (spot - center));
	}

	ecs::EntityID
	PlacementSystem::spawnCrate(const std::string& defName, world::WorldPoint station, const std::vector<ecs::GroundOccupant>& occupants) {
		const world::WorldPoint spot = crateSetDownSpot(station, occupants);
		const ecs::EntityID		entity = spawnEntity(defName, spot, 0);
		ecsWorld->addComponent<ecs::Packaged>(entity, ecs::Packaged{});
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

	std::optional<PlacementSystem::Refusal>
	PlacementSystem::refusedAt(const std::string& defName, world::WorldPoint point, uint32_t turnQuanta, ecs::EntityID ignore, PlacementRules rules) const {
		if (!isPartsDef(defName)) {
			return Refusal{.reason = construction::PlacementRefusal::NotPlaceable};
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
		items.query(frame.point(lower - reach), frame.point(upper + reach), near);
		for (const ecs::PlacedItemIndex::Entry* other : near) {
			if (other->entity == ecs::kInvalidEntity || other->entity == ignore || other->use != ecs::UseState::Usable || other->world.useAreas.empty()) {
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
		settleGhost(placementMode.ghostTurnQuanta());
		const bool turnedByDrag = press.has_value() && press->turning;
		press.reset();
		lastMove.reset();
		if (turnedByDrag) {
			// The drag only turned the item; the turn stays and the ghost goes back to following the pointer.
			return false;
		}
		if (placementMode.tryPlace()) {
			// Successfully placed - update UI state
			if (callbacks.onBuildMenuVisibility) {
				callbacks.onBuildMenuVisibility(false);
			}
			if (callbacks.onHideBuildMenu) {
				callbacks.onHideBuildMenu();
			}
			return true;
		}
		return false;
	}

	void PlacementSystem::dropPress() {
		press.reset();
		lastMove.reset();
	}

	bool PlacementSystem::takeReleaseOfCancelledPress() {
		return std::exchange(cancelledPress, false);
	}

	void PlacementSystem::leftButtonUp() {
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

		if (callbacks.onBuildMenuVisibility) {
			callbacks.onBuildMenuVisibility(false);
		}
		if (callbacks.onHideBuildMenu) {
			callbacks.onHideBuildMenu();
		}
	}

	void PlacementSystem::render(worldview::InstancedEntityRenderer& itemViews, int viewportW, int viewportH, float uiScale) {
		if (camera == nullptr) {
			return;
		}

		ghostRenderer.beginFrame();
		// Render active placement ghost (during placement mode)
		if (placementMode.state() == PlacementState::Placing) {
			ghostRenderer.render(
				itemViews, placementMode.selectedDefName(), placementMode.ghostPosition(), placementMode.ghostTurnQuanta(), *camera,
				viewportW, viewportH, true,
				placementMode.isValidPlacement(),
				uiScale
			);
			// The item it would block: its use areas, refused (rotatable-placed-items 14.4).
			const ecs::PlacedItemIndex*		   items = placedItems();
			const ecs::PlacedItemIndex::Entry* blocked = items != nullptr && blockedItem != ecs::kInvalidEntity ? items->find(blockedItem) : nullptr;
			if (blocked != nullptr) {
				ghostRenderer.renderBlockedUseAreas(
					blocked->defName, blocked->position, assets::turnQuantaFromRadians(blocked->turnRadians), *camera, viewportW,
					viewportH, uiScale
				);
			}
			if (refusal.has_value()) {
				// East of the ghost's outlines and the blocked item's areas, so the label covers none of what it explains.
				const world::WorldPoint ghost = placementMode.ghostPosition();
				const world::Frame		frame = world::Frame::at(ghost);
				const glm::vec2			pivot = frame.meters(ghost);
				const ecs::ItemOutlines held = outlinesAt(placementMode.selectedDefName(), frame, ghost, placementMode.ghostTurnQuanta());
				float					east = pivot.x;
				const auto				reach = [&east](const std::vector<glm::vec2>& ring) {
					 for (const glm::vec2 point : ring) {
						 east = std::max(east, point.x);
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
					east = std::max(east, frame.meters(blocked->frame.point(blocked->useUpper)).x);
				}
				ghostRenderer.renderRefusal(
					construction::placementRefusalLabel(*refusal), frame.point(glm::vec2{east, pivot.y}), *camera, viewportW, viewportH, uiScale
				);
			}
		}

		// Render ghosts for all packaged items awaiting colonist delivery, at their target's turn
		// (Skip items already being carried - they'll be placed shortly)
		if (ecsWorld != nullptr) {
			for (auto [entity, packaged, appearance] : ecsWorld->view<ecs::Packaged, ecs::Appearance>()) {
				if (packaged.targetPosition.has_value() && !packaged.beingCarried) {
					const auto& target = packaged.targetPosition.value();
					const auto* rotation = ecsWorld->getComponent<ecs::Rotation>(entity);
					const float turn = packaged.targetRotation.value_or(rotation != nullptr ? rotation->radians : 0.0F);
					ghostRenderer.render(
						itemViews,
						appearance.defName,
						target,
						assets::turnQuantaFromRadians(turn),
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
		if (assetDef != nullptr) {
			appearance.traits =
				assets::placedTreeTraits(*assetDef, world::WorldGrid::active(), point, generationMeters(point), worldSeed);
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

		// Harvestables with a resource pool need that pool seeded, as a placed chunk seeds its own from the chunk's
		// stream (PlacementExecutor::storeChunkResult). Without this a dev- or tool-placed tree has no wood to give and a
		// chop withdraws nothing. A spawn has no stream to draw from, so its pool rolls from its own seed.
		if (placementExecutor != nullptr && assetDef != nullptr && assetDef->capabilities.harvestable.has_value()) {
			const auto& harv = assetDef->capabilities.harvestable.value();
			if (harv.totalResourceMin > 0 && harv.totalResourceMax > 0) {
				std::mt19937 rng(resourcePoolSeed(defName, point, worldSeed));
				std::uniform_int_distribution<uint32_t> dist(harv.totalResourceMin, harv.totalResourceMax);
				const uint32_t initialCount = dist(rng);
				placementExecutor->initResourceCount(point, defName, initialCount);
			}
		}

		return entity;
	}

} // namespace world_sim
