#include "scenes/game/dev/DevWorldRefusal.h"

#include "scenes/game/world/placement/PlacementSystem.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionValidator.h>
#include <construction/ConstructionWorld.h>
#include <construction/ItemClearance.h>
#include <construction/SnapEngine.h>
#include <construction/SnapGuidesDetail.h>
#include <construction/StructureFrame.h>
#include <ecs/ColliderEntityIndex.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/PlacedItemIndex.h>
#include <ecs/SpawnedThings.h>
#include <ecs/UniqueItems.h>
#include <ecs/World.h>
#include <ecs/WorkingStation.h>
#include <ecs/ColonyMembership.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/FieldArea.h>
#include <ecs/components/Location.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/Transform.h>
#include <ecs/components/Structure.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/components/UniqueItem.h>
#include <ecs/components/WildAnimal.h>
#include <offset/WallOffset.h>
#include <predicates/Predicates.h>
#include <world/coordinates/Frame.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <utility>
#include <variant>

namespace world_sim {

	namespace {

		const char* structureName(ecs::StructureKind kind) {
			switch (kind) {
				case ecs::StructureKind::Foundation:
					return "a foundation";
				case ecs::StructureKind::Wall:
					return "a wall";
				case ecs::StructureKind::Opening:
					return "a door or window";
				case ecs::StructureKind::FloorRemoval:
					return "a floor removal";
				case ecs::StructureKind::Room:
					return "a room";
			}
			return "a structure";
		}

	} // namespace

	std::string killRefusal(const ecs::World& world, ecs::EntityID entity) {
		const std::string id = "#" + std::to_string(static_cast<unsigned long long>(entity));
		if (!world.isAlive(entity)) {
			return "no entity " + id;
		}
		if (const auto* structure = world.getComponent<ecs::Structure>(entity)) {
			return id + " is " + structureName(structure->kind) +
				   ", whose construction record would stay behind; take it down as the game does, from its panel "
				   "(Cancel or Demolish), or order a wall down with the work verb";
		}
		if (world.hasComponent<ecs::FieldArea>(entity)) {
			return id + " is a field, whose record would stay behind; take it away with the field-remove verb";
		}
		if (world.hasComponent<ecs::UniqueItem>(entity)) {
			std::string refusal = id + " is an item on its way to a place; kill the pile it lands in";
			ecs::forEachPlacedStack(world, [&](const ecs::PlacedStack& stack) {
				if (stack.uniqueItem == entity) {
					const std::string holder = "#" + std::to_string(static_cast<unsigned long long>(stack.holder));
					refusal = id + " is an item " + holder + " holds, which would keep its id; kill " + holder + ", and the item ends with it";
				}
			});
			return refusal;
		}
		return {};
	}

	std::string standingThingRefusal(
		const ecs::World& world, const assets::AssetRegistry& registry, const world::PointRing& footprint, bool skipsClearing
	) {
		const ecs::FootprintBounds bounds(footprint);
		std::string				   refusal;
		ecs::forEachSpawnedThing(world, [&](ecs::EntityID entity, world::WorldPoint point, const ecs::Appearance& appearance) {
			const assets::AssetDefinition* def = registry.getDefinition(appearance.defName);
			if (def == nullptr || def->isPlacedItem() || def->parts != nullptr) {
				return true;
			}
			const bool harvestable = def->capabilities.harvestable.has_value();
			const bool solid = std::ranges::any_of(def->collisions, [](const auto& shape) { return shape.blocks(); });
			if (!(harvestable ? skipsClearing : solid) ||
				!bounds.overlappedBy(registry, point, ecs::spawnedPlacement(world, entity, point, appearance))) {
				return true;
			}
			refusal = registry.labelOf(appearance.defName) + " #" + std::to_string(static_cast<unsigned long long>(entity)) +
					  " is in the way, and building would leave it standing (kill?colonist=<id> removes it)";
			return false;
		});
		return refusal;
	}

	std::string standingOnWallsRefusal(
		const ecs::World&					  world,
		const assets::AssetRegistry&		  registry,
		const std::vector<world::WorldPoint>& chain,
		std::int64_t						  halfThicknessMm,
		bool								  skipsClearing
	) {
		for (std::size_t i = 0; i + 1 < chain.size(); ++i) {
			const world::Frame		frame = world::Frame::at(chain[i]);
			const geometry::Vec2i64 start = frame.millimeters(chain[i]);
			const geometry::Vec2i64 end = frame.millimeters(chain[i + 1]);
			if (start == end) {
				continue;
			}
			world::PointRing footprint;
			for (const geometry::Vec2i64& corner : geometry::band(start, end, halfThicknessMm)) {
				footprint.push_back(frame.point(corner));
			}
			if (std::string refusal = standingThingRefusal(world, registry, footprint, skipsClearing); !refusal.empty()) {
				return refusal;
			}
		}
		return {};
	}

	std::string standingOnBlueprintRefusal(
		const ecs::World&					   world,
		const assets::AssetRegistry&		   registry,
		const construction::ConstructionWorld& constructionWorld,
		ecs::EntityID						   entity
	) {
		const auto* structure = world.getComponent<ecs::Structure>(entity);
		const auto* blueprint = world.getComponent<ecs::StructureBlueprint>(entity);
		if (structure == nullptr || blueprint == nullptr || blueprint->demolishing ||
			blueprint->phase == ecs::StructureBlueprint::BuildPhase::Complete) {
			return {};
		}
		if (structure->kind == ecs::StructureKind::Foundation) {
			const construction::Foundation* floor = constructionWorld.get(structure->graphId);
			return floor != nullptr ? standingThingRefusal(world, registry, floor->ring, true) : std::string{};
		}
		if (structure->kind == ecs::StructureKind::Wall) {
			const construction::WallSegment* segment = constructionWorld.getSegment(structure->graphId);
			if (segment == nullptr) {
				return {};
			}
			const assets::ThicknessPreset* preset =
				assets::ConstructionRegistry::Get().getThicknessPreset(segment->material, segment->thicknessPreset);
			const construction::Vertex* start = constructionWorld.getVertex(segment->v0);
			const construction::Vertex* end = constructionWorld.getVertex(segment->v1);
			if (preset == nullptr || start == nullptr || end == nullptr) {
				return {};
			}
			return standingOnWallsRefusal(world, registry, {start->point, end->point}, preset->halfThicknessMm, true);
		}
		return {};
	}

	std::string freeBuildRefusal(
		const ecs::World& world, const assets::AssetRegistry& registry, const construction::ConstructionWorld& constructionWorld
	) {
		std::string refusal;
		world.visitEach<ecs::StructureBlueprint>([&](ecs::EntityID entity, const ecs::StructureBlueprint&) {
			refusal = standingOnBlueprintRefusal(world, registry, constructionWorld, entity);
			return refusal.empty();
		});
		return refusal;
	}

	bool hostClearsItsGround(const ecs::World& world, construction::FoundationId host) {
		using BuildPhase = ecs::StructureBlueprint::BuildPhase;
		bool clears = false;
		world.visitEach<ecs::Structure>([&](ecs::EntityID entity, const ecs::Structure& structure) {
			if (structure.kind != ecs::StructureKind::Foundation || structure.graphId != host) {
				return true;
			}
			const auto* blueprint = world.getComponent<ecs::StructureBlueprint>(entity);
			clears = blueprint != nullptr && !blueprint->demolishing &&
					 (blueprint->phase == BuildPhase::Clearing || blueprint->phase == BuildPhase::AwaitingMaterials);
			return false;
		});
		return clears;
	}

	std::string wallItemsRefusal(
		const ecs::PlacedItemIndex&			   items,
		const construction::ConstructionWorld& constructionWorld,
		const std::vector<world::WorldPoint>&  chain,
		std::int64_t						   halfThicknessMm
	) {
		if (chain.empty()) {
			return {};
		}
		const world::Frame frame = world::Frame::at(chain.front());
		geometry::Ring	   drawn;
		for (const world::WorldPoint& point : chain) {
			drawn.push_back(frame.millimeters(point));
			if (construction::wallMeetsItems(items, frame, construction::drawnWallOutline(constructionWorld, frame, drawn, halfThicknessMm))) {
				return construction::validationReason(construction::ValidationCode::MeetsPlacedItem) + " (segment " +
					   std::to_string(drawn.size() - 1) + " of the chain)";
			}
		}
		return {};
	}

	std::optional<Selection> entitySelection(const ecs::World& world, ecs::EntityID entity) {
		const auto* location = world.isAlive(entity) ? world.getComponent<ecs::Location>(entity) : nullptr;
		if (location == nullptr || world.hasComponent<ecs::Structure>(entity)) {
			return std::nullopt;
		}
		if (ecs::isColonyMember(world, entity)) {
			return ColonistSelection{entity};
		}
		const auto* appearance = world.getComponent<ecs::Appearance>(entity);
		if (appearance == nullptr) {
			return std::nullopt;
		}
		if (world.hasComponent<ecs::WildAnimal>(entity)) {
			return AnimalSelection{entity};
		}
		const auto* crate = world.getComponent<ecs::Packaged>(entity);
		if (PlacementSystem::isPartsDef(appearance->defName)) {
			if (ecs::isInstalledStation(world, entity)) {
				return CraftingStationSelection{entity, appearance->defName, location->point};
			}
			if (crate != nullptr && crate->beingCarried && !crate->targetPosition.has_value()) {
				return std::nullopt;
			}
			return FurnitureSelection{entity, appearance->defName, location->point, crate != nullptr};
		}
		if (world.hasComponent<ecs::ResourceStack>(entity)) {
			return ResourcePileSelection{entity, appearance->defName, location->point};
		}
		const assets::AssetDefinition* def = assets::AssetRegistry::Get().getDefinition(appearance->defName);
		if (crate != nullptr || ecs::isInstalledStation(world, entity) || world.hasComponent<ecs::AgentRadius>(entity) ||
			!world.hasComponent<ecs::Rotation>(entity) || def == nullptr || !def->capabilities.hasAny()) {
			return std::nullopt;
		}
		return GroundThingSelection{entity, appearance->defName, location->point};
	}

	bool selectionNames(const Selection& selection, ecs::EntityID entity) {
		return std::visit(
			[entity](const auto& selected) {
				if constexpr (requires { selected.entityId; }) {
					return selected.entityId == entity;
				} else {
					return false;
				}
			},
			selection
		);
	}

	std::vector<world::WorldPoint> flushWithHost(
		const construction::ConstructionWorld& constructionWorld,
		std::vector<world::WorldPoint>		   chain,
		std::int64_t						   halfThicknessMm,
		construction::FoundationId			   host
	) {
		constexpr double			   kOffFlushMillimeters = 2.0;
		const construction::Foundation* floor = constructionWorld.get(host);
		if (floor == nullptr || halfThicknessMm <= 0) {
			return chain;
		}
		const world::Frame&	   frame = constructionWorld.structureFrame(floor->structure);
		const geometry::RegionRings region = floor->region();
		const double		   flushMillimeters = static_cast<double>(halfThicknessMm + construction::snap_guides::kFlushInsetSafetyMm);
		for (world::WorldPoint& place : chain) {
			const std::optional<geometry::Vec2i64> end = construction::inFrame(frame, place);
			if (!end) {
				continue;
			}
			for (std::size_t ringIndex = 0; ringIndex < region.size(); ++ringIndex) {
				const geometry::Ring&	 ring = region[ringIndex];
				std::vector<std::size_t> edges;
				bool					 besideAnEdge = false;
				geometry::Vec2d			 toFlush{0.0, 0.0}; // for the edge whose line is nearest
				double					 nearest = std::numeric_limits<double>::max();
				for (std::size_t index = 0; index < ring.size(); ++index) {
					const geometry::Vec2d along = world::differenceMillimeters(ring[index], ring[(index + 1) % ring.size()]);
					const geometry::Vec2d from = world::differenceMillimeters(ring[index], *end);
					const double		  length = std::hypot(along.x, along.y);
					const double		  way = (from.x * along.x + from.y * along.y) / length;
					const double		  off = (along.x * from.y - along.y * from.x) / length;
					if (std::abs(std::abs(off) - static_cast<double>(halfThicknessMm)) > kOffFlushMillimeters) {
						continue;
					}
					const double past = std::max(-way, way - length);
					// Where the floor turns outward, as at a courtyard's corner, the flush lines meet past both edges' ends.
					if (past > 0.0 && (off < 0.0 || past > static_cast<double>(halfThicknessMm) + kOffFlushMillimeters)) {
						continue;
					}
					edges.push_back(index);
					besideAnEdge = besideAnEdge || past <= 0.0;
					if (std::abs(off) < nearest) {
						nearest = std::abs(off);
						const double move = std::copysign(flushMillimeters, off) - off;
						toFlush = {-along.y / length * move, along.x / length * move};
					}
				}
				if (edges.size() == 1 && besideAnEdge) {
					place = frame.point(world::rounded(*end, toFlush));
				} else if (edges.size() == 2) {
					const bool atSecond = edges[1] == edges[0] + 1;
					if (atSecond || (edges[0] == 0 && edges[1] + 1 == ring.size())) {
						const std::size_t corner = atSecond ? edges[1] : 0;
						// One no farther off the straight than a floor is fitted to its neighbour by is no corner to a wall.
						const bool straight = geometry::withinDistanceOfSegment(
							ring[corner],
							ring[(corner + ring.size() - 1) % ring.size()],
							ring[(corner + 1) % ring.size()],
							construction::kFloorGapClosedMm
						);
						place = frame.point(
							straight ? world::rounded(*end, toFlush)
									 : construction::outerFaceFlushCorner(region, ringIndex, corner, halfThicknessMm)
						);
					}
				}
				if (besideAnEdge || edges.size() == 2) {
					break;
				}
			}
		}
		return chain;
	}

	std::string wallHostRefusal(
		const construction::ConstructionWorld& constructionWorld,
		const std::vector<world::WorldPoint>&  chain,
		const assets::ThicknessPreset&		   thickness,
		construction::FoundationId			   host
	) {
		if (host == construction::kInvalidFoundation) {
			return {};
		}
		const construction::Foundation* floor = constructionWorld.get(host);
		if (floor == nullptr) {
			return "no foundation #" + std::to_string(host) + " (host=0 is a freestanding wall)";
		}
		const auto&								  registry = assets::ConstructionRegistry::Get();
		const world::Frame&						  frame = constructionWorld.structureFrame(floor->structure);
		const construction::ConstructionValidator validator(registry.constraints(), constructionWorld, frame);
		for (std::size_t i = 0; i + 1 < chain.size(); ++i) {
			const construction::ValidationResult span =
				validator.validateWallSpan(frame.millimeters(chain[i]), frame.millimeters(chain[i + 1]), thickness, host);
			// The rest of what the validator finds (a wall already there, an opening) the commit counts as skipped.
			if (span.code == construction::ValidationCode::NotContainedInHostFoundation ||
				span.code == construction::ValidationCode::SegmentTooShort) {
				return construction::validationReason(span.code) + " (segment " + std::to_string(i + 1) + " of the chain, host #" +
					   std::to_string(host) + ")";
			}
		}
		return {};
	}

} // namespace world_sim
