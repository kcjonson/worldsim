#include "SelectionSystem.h"
#include "SelectionPick.h"
#include "WorldEntityResolve.h"

#include "scenes/game/world/PlayerSight.h"
#include "scenes/game/world/placement/PendingInstall.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/placement/InstanceTransform.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/TurnQuanta.h>
#include <assets/placement/WorldDepthSort.h>
#include <boolean/RingBoolean.h>
#include <construction/ConstructionWorld.h>
#include <construction/OpeningGeometry.h>
#include <construction/StructureFrame.h>
#include <core/Vec2i64.h>
#include <ecs/components/Appearance.h>
#include <ecs/ColonyMembership.h>
#include <ecs/components/FacingDirection.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/LaidByPack.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/Location.h>
#include <ecs/components/Transform.h>
#include <ecs/components/WildAnimal.h>
#include <ecs/components/WorkQueue.h>
#include <ecs/WorkingStation.h>
#include <ecs/SpawnedThings.h>
#include <ecs/UniqueItems.h>
#include <ecs/MoverSight.h>
#include <ecs/PointText.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <offset/WallOffset.h>
#include <predicates/Predicates.h>
#include <cedar/primitives/Primitives.h>
#include <cedar/utils/Log.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/rendering/DynamicEntityRenderSystem.h>
#include <world/rendering/PackagedLayout.h> // a packaged entity's item on its crate
#include <world/rendering/PileLayout.h>	   // shared loose-pile placement (no drift)
#include <world/rendering/PosedSprite.h>
#include <world/rendering/TemplateBounds.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace world_sim {

namespace {
	// A segment's half-thickness in mm from its material/thickness preset, or 0 if
	// the material has no wall config. The topology store is config-agnostic (it
	// holds the preset NAME), so the renderer and this hit-test both resolve the
	// number through ConstructionRegistry; same lookup as DrawingSystem's band render.
	std::int64_t segmentHalfThicknessMm(const construction::WallSegment& seg) {
		const auto* preset = assets::ConstructionRegistry::Get().getThicknessPreset(seg.material, seg.thicknessPreset);
		return (preset != nullptr) ? preset->halfThicknessMm : 0;
	}

	// Widest wall half-thickness any segment could have, from the config presets (a
	// handful), NOT by scanning committed segments (which grows with wall count). Used
	// only to size the single-radius segmentAt query; the hit is then confirmed against
	// the picked segment's own radius.
	std::int64_t maxWallHalfThicknessMm() {
		std::int64_t maxHalf = 0;
		for (const auto& [name, material] : assets::ConstructionRegistry::Get().getAllMaterials()) {
			for (const auto& preset : material.wallThicknesses) {
				maxHalf = std::max(maxHalf, preset.halfThicknessMm);
			}
		}
		return maxHalf;
	}

	// The defName the dynamic render path resolves for an entity (SelectionSystem::drawn): its base Appearance
	// defName plus the facing suffix when it faces a way. Uses the shared ecs::directionSuffix so the
	// hit-test/outline pick the exact template the entity draws.
	std::string dynamicRenderDefName(const worldview::DrawnMover& drawn, const std::string& baseDefName, const worldview::ViewFrame& view) {
		return drawn.facing.has_value() ? baseDefName + ecs::directionSuffix(view.at(drawn.place).facing(*drawn.facing)) : baseDefName;
	}

	// True if `local` (template-local meters) lies inside the silhouette's closed hitRegion (whole-clump: gaps
	// between disjoint blobs are clickable), not the crisp outline rings.
	bool silhouetteContains(const assets::AssetSilhouette& silhouette, glm::vec2 local) {
		const geometry::Vec2i64 localMm = geometry::quantize(cedar::Vec2{local.x, local.y});
		for (const auto& ring : silhouette.hitRegion) {
			if (geometry::pointInPolygon(localMm, ring) == geometry::PointInPolygon::Inside) {
				return true;
			}
		}
		return false;
	}

	// True if the click is under a cutout creature's sprite as its pose draws it, `drawnAt` its drawn
	// position. No cached silhouette: true, deferring to the caller's pre-cull.
	bool posedUnderClick(const worldview::PosedSprite& posed, const ecs::Appearance& appearance, glm::vec2 drawnAt, glm::vec2 worldPos) {
		auto&		registry = assets::AssetRegistry::Get();
		const auto* silhouette = registry.getSilhouette(registry.templateId(posed.defName, appearance.traits));
		if (silhouette == nullptr || !silhouette->valid) {
			return true;
		}
		return silhouetteContains(*silhouette, posed.toLocal(drawnAt, appearance.scale, worldPos));
	}

	// True if `worldPos` (meters) lies inside any ring of `sil` under transform `t`. The
	// click is mapped into the template-local frame and quantized to mm to match the
	// silhouette rings (which are template-local integer millimeters).
	bool silhouetteRingsContain(
		const assets::AssetSilhouette& sil, const assets::InstanceTransform& t, glm::vec2 worldPos
	) {
		return silhouetteContains(sil, t.toLocal(worldPos));
	}

	// True if the click is under a placed (static/baked) entity's rendered silhouette,
	// placed by the same InstanceTransform the renderers draw it with.
	// Falls back to a centroid radius test when the def has no cached silhouette so a
	// silhouette-less asset stays selectable. Reused for world entities and for a pile's sprites.
	bool underClick(uint32_t templateId, const assets::InstanceTransform& drawn, glm::vec2 worldPos, float fallbackRadius) {
		const auto* sil = assets::AssetRegistry::Get().getSilhouette(templateId);
		if (sil == nullptr || !sil->valid) {
			const glm::vec2 offset = drawn.position - worldPos;
			return (offset.x * offset.x + offset.y * offset.y) < (fallbackRadius * fallbackRadius);
		}
		return silhouetteRingsContain(*sil, drawn, worldPos);
	}

	// `viewMeters` is the click in `view`, where the entity is placed too.
	bool placedUnderClick(const ThingUnder& thing, const worldview::ViewFrame& view, glm::vec2 viewMeters, float fallbackRadius) {
		const assets::PlacedEntity& pe = thing.placed;
		return underClick(pe.templateId, assets::InstanceTransform(view.meters(thing.point), pe.rotation, pe.scale), viewMeters, fallbackRadius);
	}

	bool spriteUnderClick(const assets::EntitySprite& sprite, glm::vec2 worldPos, float fallbackRadius) {
		return underClick(sprite.templateId, assets::InstanceTransform(sprite.position, sprite.rotation, sprite.scale), worldPos, fallbackRadius);
	}

	// The template a dynamic entity draws, as DynamicEntityRenderSystem resolves it.
	uint32_t dynamicRenderTemplate(const worldview::DrawnMover& drawn, const ecs::Appearance& appearance, const worldview::ViewFrame& view) {
		return assets::AssetRegistry::Get().templateId(dynamicRenderDefName(drawn, appearance.defName, view), appearance.traits);
	}

	// A skeleton figure has no template mesh: it is clicked and outlined as FigureDrawing last drew it.
	bool isFigureTemplate(uint32_t templateId) {
		const assets::AssetDefinition* def = assets::AssetRegistry::Get().templateRecord(templateId).def;
		return def != nullptr && def->figure != nullptr;
	}

	bool isPartsTemplate(uint32_t templateId) {
		const assets::AssetDefinition* def = assets::AssetRegistry::Get().templateRecord(templateId).def;
		return def != nullptr && def->parts != nullptr;
	}

	// A parts item's turn in the view, from its heading as DynamicEntityRenderSystem reads it.
	uint32_t turnOf(const worldview::DrawnMover& drawn, const worldview::ViewFrame& view) {
		return view.at(drawn.place).itemTurnOf(drawn.headingRadians);
	}

	// `point` in metres of the view, on the item standing at `position` before the last of its turn, `rest` radians: where
	// it is on the item's own view.
	glm::vec2 beforeRest(glm::vec2 point, glm::vec2 position, float rest) {
		return rest == 0.0F ? point : position + world::ViewTurn(static_cast<double>(rest)).toGround(point - position);
	}

	// True if the click is under a parts item standing at `itemPos`: its hit region is its view's at `turnQuanta`, the turn
	// already in it, so placed with no rotation but `rest` (rotatable-placed-items 15). No cached silhouette: within
	// `fallbackRadius` of where it stands.
	bool itemUnderClick(uint32_t templateId, uint32_t turnQuanta, float rest, glm::vec2 itemPos, glm::vec2 worldPos, float fallbackRadius) {
		const assets::ItemSilhouette* item = assets::AssetRegistry::Get().itemSilhouette(templateId, turnQuanta);
		if (item == nullptr || !item->silhouette.valid) {
			return glm::distance(itemPos, worldPos) < fallbackRadius;
		}
		return silhouetteRingsContain(item->silhouette, assets::InstanceTransform(itemPos, rest, 1.0F), worldPos);
	}

	// True if the click is under a dynamic ECS entity's rendered silhouette. Resolves the
	// render defName (Appearance defName + facing suffix) and the instance transform
	// exactly as DynamicEntityRenderSystem. One with no cached silhouette is hit within
	// `fallbackRadius` of its position, so silhouette-less types stay selectable.
	bool dynamicUnderClick(
		const worldview::DrawnMover& drawn, const ecs::Appearance& appearance, const worldview::ViewFrame& view, glm::vec2 worldPos,
		float fallbackRadius
	) {
		const glm::vec2 entityPos = view.meters(drawn.place);
		const uint32_t	templateId = dynamicRenderTemplate(drawn, appearance, view);
		if (isPartsTemplate(templateId)) {
			return itemUnderClick(templateId, turnOf(drawn, view), view.at(drawn.place).itemRest(), entityPos, worldPos, fallbackRadius);
		}
		return underClick(templateId, assets::InstanceTransform(entityPos, 0.0F, appearance.scale), worldPos, fallbackRadius);
	}

	// The depth a placed parts item draws at a world point: the largest anchor among its strips whose region
	// (assets::stripRegions) lies within the outline's half width of the point, else the nearest strip's
	// (rotatable-placed-items 15). The registry builds a parts def's layout on first ask, and it has a strip for every part.
	float frontAnchorAt(uint32_t templateId, uint32_t turnQuanta, float rest, glm::vec2 position, glm::vec2 worldPos) {
		auto&						   registry = assets::AssetRegistry::Get();
		const assets::ItemLayout*	   layout = registry.stripLayout(templateId, turnQuanta);
		const assets::AssetDefinition* def = registry.templateRecord(templateId).def;
		const assets::ViewConfig& config = assets::GameViewConfig::Get().config();
		const auto regions = assets::stripRegions(*def->parts, layout->layout, assets::turnRadiansFromQuanta(turnQuanta), config);
		const glm::vec2			  local = beforeRest(worldPos, position, rest) - position;
		std::optional<float>	  front;
		size_t					  nearest = 0;
		float					  nearestDistance = std::numeric_limits<float>::infinity();
		for (size_t strip = 0; strip < regions.size(); ++strip) {
			const float distance = assets::distanceOutsideStrip(regions[strip], local);
			if (distance < nearestDistance) {
				nearestDistance = distance;
				nearest = strip;
			}
			if (distance <= config.outlineReachMeters(def->detailLevels)) {
				const float anchor = assets::computeAnchorY(position.y, layout->layout.strips[strip].anchorLocalY, 1.0F);
				front = front.has_value() ? std::max(*front, anchor) : anchor;
			}
		}
		return front.has_value() ? *front : assets::computeAnchorY(position.y, layout->layout.strips[nearest].anchorLocalY, 1.0F);
	}

	// The sprites a loose pile draws, laid out exactly as DynamicEntityRenderSystem lays them
	// (shared pileLayout).
	worldview::PileLayout pileLayoutFor(const ecs::World& world, const ecs::Appearance& appearance, const ecs::ResourceStack& stack, glm::vec2 entityPos) {
		auto&					   registry = assets::AssetRegistry::Get();
		const worldview::LooseItem look = worldview::looseItem(world, appearance.defName, appearance.traits, stack.uniqueItem);
		return worldview::pileLayout(
			entityPos,
			appearance.defName,
			look,
			appearance.scale,
			appearance.colorTint,
			worldview::templateBounds(registry.getTemplate(look.templateId)),
			worldview::pileItem(registry.getDefinition(appearance.defName)),
			stack.quantity
		);
	}

	// Stable identity for a candidate: (variant type index, structure/entity id). Lets
	// handleClick tell "the same stack is under the cursor" from "a different stack",
	// so a same-spot click only cycles when the set is unchanged. NoSelection never
	// appears in a candidate list, so its id (0) is inert.
	std::pair<int, std::uint64_t> candidateKey(const Selection& sel) {
		// Type discriminant taken from the outer variant so the visitor never copies
		// the alternative (string-bearing alternatives would otherwise allocate).
		const int type = static_cast<int>(sel.index());
		return std::visit(
			[type](const auto& s) -> std::pair<int, std::uint64_t> {
				using T = std::decay_t<decltype(s)>;
				if constexpr (std::is_same_v<T, ColonistSelection>) {
					return {type, static_cast<std::uint64_t>(s.entityId)};
				} else if constexpr (std::is_same_v<T, AnimalSelection>) {
					return {type, static_cast<std::uint64_t>(s.entityId)};
				} else if constexpr (std::is_same_v<T, CraftingStationSelection>) {
					return {type, static_cast<std::uint64_t>(s.entityId)};
				} else if constexpr (std::is_same_v<T, FurnitureSelection>) {
					return {type, static_cast<std::uint64_t>(s.entityId)};
				} else if constexpr (std::is_same_v<T, ResourcePileSelection>) {
					return {type, static_cast<std::uint64_t>(s.entityId)};
				} else if constexpr (std::is_same_v<T, GroundThingSelection>) {
					return {type, static_cast<std::uint64_t>(s.entityId)};
				} else if constexpr (std::is_same_v<T, OpeningSelection>) {
					return {type, static_cast<std::uint64_t>(s.id)};
				} else if constexpr (std::is_same_v<T, WallSegmentSelection>) {
					return {type, static_cast<std::uint64_t>(s.id)};
				} else if constexpr (std::is_same_v<T, FoundationSelection>) {
					return {type, static_cast<std::uint64_t>(s.id)};
				} else if constexpr (std::is_same_v<T, FloorRemovalSelection>) {
					return {type, static_cast<std::uint64_t>(s.id)};
				} else if constexpr (std::is_same_v<T, FieldSelection>) {
					return {type, static_cast<std::uint64_t>(s.id)};
				} else if constexpr (std::is_same_v<T, WorldEntitySelection>) {
					// Positional, no integer id: the point's hash folded with the defName's, so two different-defName
					// entities stacked at the same spot get distinct, frame-stable keys (same entity -> same key, so
					// click-cycling holds).
					return {type, static_cast<std::uint64_t>(std::hash<world::WorldPoint>{}(s.point) ^ std::hash<std::string>{}(s.defName))};
				} else {
					// No click lands on NoSelection, a room, or an item in a container.
					return {type, 0};
				}
			},
			sel
		);
	}

	// Map each template-local silhouette ring through `t` into the view's meters and append
	// it as a closed loop. Degenerate rings (<2 verts) are skipped so worldRings stays
	// free of undrawable entries.
	void appendWorldRings(
		const std::vector<geometry::Ring>&			 rings,
		const assets::InstanceTransform& t,
		std::vector<std::vector<cedar::Vec2>>&	 out
	) {
		for (const auto& ring : rings) {
			if (ring.size() < 2) {
				continue;
			}
			std::vector<cedar::Vec2> worldRing;
			worldRing.reserve(ring.size());
			for (const geometry::Vec2i64& mm : ring) {
				const cedar::Vec2 dq = geometry::dequantize(mm);
				const glm::vec2		   w = t.toWorld({dq.x, dq.y});
				worldRing.push_back(cedar::Vec2{w.x, w.y});
			}
			out.push_back(std::move(worldRing));
		}
	}

	// The same mapping into the view's millimeters, for a composite outline's union.
	void appendWorldRingsMm(
		const std::vector<geometry::Ring>& rings, const assets::InstanceTransform& t, std::vector<geometry::Ring>& out
	) {
		for (const auto& ring : rings) {
			if (ring.size() < 3) {
				continue;
			}
			geometry::Ring worldRing;
			worldRing.reserve(ring.size());
			for (const geometry::Vec2i64& mm : ring) {
				const cedar::Vec2 dq = geometry::dequantize(mm);
				const glm::vec2		   w = t.toWorld({dq.x, dq.y});
				worldRing.push_back(geometry::quantize(cedar::Vec2{w.x, w.y}));
			}
			out.push_back(std::move(worldRing));
		}
	}

	// ecs::findItem of one holder alone.
	std::optional<ecs::ItemWhere> findItemIn(const ecs::World& world, ecs::EntityID holder, ecs::EntityID item) {
		std::optional<ecs::ItemWhere> where;
		if (item == ecs::kInvalidEntity) {
			return where;
		}
		const auto lookIn = [&](const ecs::Inventory& inventory) {
			ecs::forEachStackIn(holder, inventory, [&](const ecs::PlacedStack& stack) {
				if (stack.uniqueItem == item) {
					where = ecs::ItemWhere{.holder = holder, .place = stack.place};
				}
			});
		};
		if (const auto* inventory = world.getComponent<ecs::Inventory>(holder)) {
			lookIn(*inventory);
		}
		if (const auto* pile = world.getComponent<ecs::ResourceStack>(holder); pile != nullptr && pile->uniqueItem == item) {
			where = ecs::ItemWhere{.holder = holder, .place = ecs::ItemPlace::Pile};
		}
		if (const auto* laidBy = world.getComponent<ecs::LaidByPack>(holder)) {
			lookIn(laidBy->goods);
		}
		return where;
	}
} // namespace

const std::vector<geometry::Ring>& SelectionSystem::unionCompositeRings(std::vector<geometry::Ring> ringsMm) const {
	if (ringsMm == compositeOutlineInput) {
		return compositeOutlineRings;
	}
	compositeOutlineInput = ringsMm;

	bool merged = true;
	while (merged) {
		merged = false;
		for (std::size_t i = 0; i < ringsMm.size() && !merged; ++i) {
			for (std::size_t j = i + 1; j < ringsMm.size(); ++j) {
				geometry::BooleanResult u = geometry::unionRegions(ringsMm[i], ringsMm[j]);
				if (u.ok() && u.region.holes.empty()) {
					ringsMm[i] = std::move(u.region.outer);
					ringsMm.erase(ringsMm.begin() + static_cast<std::ptrdiff_t>(j));
					merged = true;
					break;
				}
			}
		}
	}
	compositeOutlineRings = std::move(ringsMm);
	return compositeOutlineRings;
}

SelectionSystem::SelectionSystem(const Args& args)
	: ecsWorld(args.world)
	, camera(args.camera)
	, placementExecutor(args.placementExecutor)
	, constructionWorld(args.constructionWorld)
	, fieldStore(args.fields)
	, movers(args.movers)
	, renderSystem(args.renderSystem)
	, callbacks(args.callbacks) {}

namespace {
	/// Whether `a` is drawn in front of `b`: the larger anchorY.
	bool frontOf(const worldview::ViewFrame& view, const ThingUnder& a, const ThingUnder& b) {
		return view.meters(a.point).y + a.placed.anchorRise > view.meters(b.point).y + b.placed.anchorRise;
	}
} // namespace

worldview::ViewFrame SelectionSystem::viewAt(world::WorldPoint point) const {
	return camera != nullptr ? worldview::ViewFrame(point, camera->ground()) : worldview::ViewFrame(point);
}

std::optional<worldview::DrawnMover> SelectionSystem::drawn(ecs::EntityID entity) const {
	if (ecs::isMover(*ecsWorld, entity)) {
		return movers->shown(entity);
	}
	const auto* location = ecsWorld->getComponent<ecs::Location>(entity);
	if (location == nullptr) {
		return std::nullopt;
	}
	const auto* rotation = ecsWorld->getComponent<ecs::Rotation>(entity);
	const auto* facing = ecsWorld->getComponent<ecs::FacingDirection>(entity);
	return worldview::DrawnMover{
		.place = location->point,
		.headingRadians = rotation != nullptr ? rotation->radians : 0.0F,
		.facing = facing != nullptr ? std::optional(facing->direction) : std::nullopt
	};
}

std::vector<ThingUnder> SelectionSystem::placedUnder(world::WorldPoint point) const {
	// Broad-phase every placed entity out to the farthest any template reaches from its origin (a large canopy can sit
	// far from its trunk anchor, or straddle a chunk edge), never under the centroid fallback radius; the precise
	// silhouette test then filters the false positives.
	std::vector<ThingUnder> hits;
	if (placementExecutor == nullptr) {
		return hits;
	}
	const worldview::ViewFrame		   view = viewAt(point);
	const glm::vec2					   worldPos = view.meters(point);
	const ecs::PlayerVisibilitySystem* visibility = ecs::PlayerVisibilitySystem::gate(*ecsWorld);
	auto&							   assetRegistry = assets::AssetRegistry::Get();
	const float						   queryRadius = std::max(assetRegistry.maxReachMeters(), kSelectionRadius);
	for (const assets::PlacementExecutor::PlacedHit& hit : placementExecutor->placedNear(point, queryRadius)) {
		const assets::PlacedEntity* placedEntity = hit.entity;
		// Only what can be used or has something to say (not grass/decorative)
		const auto* def = assetRegistry.getDefinition(placedEntity->defName);
		if (def == nullptr || (!def->capabilities.hasAny() && def->note.empty())) {
			continue;
		}
		if (visibility != nullptr && !visibility->isSeen(hit.point)) {
			continue;
		}
		ThingUnder thing{hit.point, *placedEntity};
		if (!placedUnderClick(thing, view, worldPos, kSelectionRadius)) {
			continue;
		}
		hits.push_back(std::move(thing));
	}

	// stable_sort so entities with equal anchorY keep a deterministic order (matches WorldDepthSort's stability): the
	// candidate-key vector stays identical across same-spot clicks, so click-cycling advances instead of resetting.
	std::ranges::stable_sort(hits, [&view](const ThingUnder& a, const ThingUnder& b) { return frontOf(view, a, b); });
	return hits;
}

std::vector<ecs::EntityID> SelectionSystem::animalsUnder(world::WorldPoint point) const {
	const worldview::ViewFrame view = viewAt(point);
	const glm::vec2	   worldPos = view.meters(point);
	const PlayerSight  sight = PlayerSight::of(*ecsWorld);
	std::vector<std::pair<float, ecs::EntityID>> hits;
	for (auto [entity, animal, appearance] : ecsWorld->view<ecs::WildAnimal, ecs::Appearance>()) {
		const std::optional<worldview::DrawnMover> shown = drawn(entity);
		if (!shown.has_value()) {
			continue;
		}
		const float distance = glm::length(view.meters(shown->place) - worldPos);
		if (distance >= kSelectionRadius || !sight.seesCreature(*ecsWorld, *movers, entity) ||
			!dynamicUnderClick(*shown, appearance, view, worldPos, kSelectionRadius)) {
			continue;
		}
		hits.emplace_back(distance, entity);
	}
	std::ranges::sort(hits);
	std::vector<ecs::EntityID> animals;
	animals.reserve(hits.size());
	for (const auto& [distance, entity] : hits) {
		animals.push_back(entity);
	}
	return animals;
}

std::vector<ThingUnder> SelectionSystem::thingsUnder(world::WorldPoint point, const ecs::SpawnedHarvestables& spawned) const {
	std::vector<ThingUnder> hits = placedUnder(point);
	const worldview::ViewFrame		   view = viewAt(point);
	const glm::vec2					   worldPos = view.meters(point);
	const ecs::PlayerVisibilitySystem* visibility = ecsWorld != nullptr ? ecs::PlayerVisibilitySystem::gate(*ecsWorld) : nullptr;
	auto&		 assetRegistry = assets::AssetRegistry::Get();
	const double reach = std::max(assetRegistry.maxReachMeters(), kSelectionRadius);
	std::vector<const ecs::SpawnedHarvestables::Entry*> near;
	spawned.inBox(point + glm::dvec2(-reach), glm::dvec2(2.0 * reach), near);
	for (const ecs::SpawnedHarvestables::Entry* entry : near) {
		if (visibility != nullptr && !visibility->isSeen(entry->point)) {
			continue;
		}
		// Its template and depth as the placement executor stamps a placed thing's, so the two sort as one.
		assets::PlacedEntity thing = entry->placed;
		thing.templateId = assetRegistry.templateId(thing.defName, thing.traits);
		thing.anchorRise = assets::computeAnchorY(
			0.0F,
			assets::anchorLocalY(
				assetRegistry.getDefinition(thing.defName), thing.traits.ageClass, assets::meshYExtent(assetRegistry.getTemplate(thing.templateId)),
				thing.rotation
			),
			thing.scale
		);
		ThingUnder under{entry->point, std::move(thing)};
		if (placedUnderClick(under, view, worldPos, kSelectionRadius)) {
			hits.push_back(std::move(under));
		}
	}
	std::ranges::stable_sort(hits, [&view](const ThingUnder& a, const ThingUnder& b) { return frontOf(view, a, b); });
	return hits;
}

std::vector<Selection> SelectionSystem::gatherCandidates(world::WorldPoint point) {
	// What stands on the ground is hit as it is drawn, in metres of the view at the click; construction is asked on the
	// ground's own axes at the point, exactly.
	const worldview::ViewFrame view = viewAt(point);
	const glm::vec2			   worldPos = view.meters(point);
	const world::Frame		   clickFrame = world::Frame::at(point);
	const geometry::Vec2i64 clickMm = clickFrame.millimeters(point);
	std::vector<Selection> candidates;

	// Player visibility (player-visibility.md 3.7): what does not move by itself only where its position is seen. Movers are
	// no things on the ground: colonists and animals are picked first, where they are drawn.
	const ecs::PlayerVisibilitySystem* visibility = ecs::PlayerVisibilitySystem::gate(*ecsWorld);
	const auto						   selectableAt = [this, visibility](ecs::EntityID entity, world::WorldPoint position) {
		  return !ecs::isMover(*ecsWorld, entity) && (visibility == nullptr || visibility->isSeen(position));
	};

	// Priority 1: colonists first. A skeleton figure is clicked on the shape the last frame drew; a colony member drawn
	// as a cutout sprite on its silhouette where its pose draws it. Both are pre-culled to kSelectionRadius of where
	// they are drawn, and the nearest hit wins (single-select). The bound only shrinks on an accepted hit, so a closer
	// miss never blocks a farther hit.
	float		  closestColonistDist = kSelectionRadius;
	ecs::EntityID closestColonist = 0;

	worldview::FigureDrawing* const figures = renderSystem != nullptr ? &renderSystem->figureDrawing() : nullptr;
	for (auto [entity, member] : ecsWorld->view<ecs::ColonyMember>()) {
		const std::optional<worldview::DrawnMover> shown = drawn(entity);
		if (!shown.has_value()) {
			continue;
		}
		// A colonist without an Appearance has no template to test; accept on the pre-cull.
		const auto* appearance = ecsWorld->getComponent<ecs::Appearance>(entity);
		if (appearance != nullptr && isFigureTemplate(dynamicRenderTemplate(*shown, *appearance, view))) {
			// A skeleton figure: the click is on his drawn shape, a raised arm or his head high above his feet included,
			// and the ground beside his legs is not him. One the last frame did not draw has no shape to click.
			const std::optional<worldview::FigureDrawing::Placed> placed = figures != nullptr ? figures->placed(entity) : std::nullopt;
			if (!placed.has_value()) {
				continue;
			}
			const float distance = glm::length(view.meters(placed->origin) - worldPos);
			if (distance < closestColonistDist && figures->covers(entity, point)) {
				closestColonistDist = distance;
				closestColonist = entity;
			}
			continue;
		}
		const worldview::PosedSprite posed =
			appearance != nullptr ? worldview::posedSprite(*shown, appearance->defName, view.at(shown->place)) : worldview::PosedSprite{};
		const glm::vec2 drawnAt = view.meters(shown->drawnAt());
		float dx = drawnAt.x - worldPos.x;
		float dy = drawnAt.y - worldPos.y;
		float dist = std::sqrt(dx * dx + dy * dy);

		if (dist >= closestColonistDist) {
			continue;
		}
		if (appearance != nullptr && !posedUnderClick(posed, *appearance, drawnAt, worldPos)) {
			continue;
		}
		closestColonistDist = dist;
		closestColonist = entity;
	}

	if (closestColonist != 0) {
		candidates.emplace_back(ColonistSelection{closestColonist});
	}

	// Priority 1.1: Wild animals, picked like colonists, and only while one is in sight.
	if (const std::vector<ecs::EntityID> animals = animalsUnder(point); !animals.empty()) {
		candidates.emplace_back(AnimalSelection{animals.front()});
	}

	// A candidate's SelectionPick, at the depth it draws at under the click, as the renderer sorts it: a packaged
	// entity the front strip there of its item or its crate, a placed parts item (every station and piece of furniture)
	// its front strip's there.
	const auto pickOf = [&](ecs::EntityID entity, const ecs::Appearance& appearance, const worldview::DrawnMover& thing, float distance,
							bool packaged) {
		SelectionPick pick{.entity = entity, .distance = distance};
		if (packaged) {
			const worldview::CratedItem& crated = worldview::cratedItem(appearance.defName);
			const worldview::StandingView seen = view.at(thing.place);
			const glm::vec2				 stands = worldview::crateStands(seen);
			const uint32_t				 turn = seen.itemTurn(worldview::kGroundCrateTurnQuanta);
			const float					 turnRadians = assets::turnRadiansFromQuanta(turn) + seen.itemRest();
			pick.anchorY = frontAnchorAt(crated.crateTemplate, turn, seen.itemRest(), stands, worldPos);
			if (crated.itemTemplate != 0) {
				pick.anchorY = std::max(
					pick.anchorY,
					frontAnchorAt(crated.itemTemplate, turn, seen.itemRest(), worldview::cratedItemPosition(crated, stands, turnRadians), worldPos)
				);
			}
			return pick;
		}
		const glm::vec2 position = view.meters(thing.place);
		const uint32_t	templateId = dynamicRenderTemplate(thing, appearance, view);
		if (isPartsTemplate(templateId)) {
			pick.anchorY = frontAnchorAt(templateId, turnOf(thing, view), view.at(thing.place).itemRest(), position, worldPos);
		} else {
			const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			pick.anchorY = worldview::dynamicDrawKey(
				registry, dynamicRenderDefName(thing, appearance.defName, view),
				worldview::templateBounds(registry.templateRecord(templateId).mesh),
				appearance.traits.ageClass, position.y, appearance.scale
			);
		}
		return pick;
	};

	// Priority 1.5: Check ECS stations, installed ones only (a station in its crate is picked as crated furniture
	// below). Same centroid pre-cull then silhouette test as colonists.
	SelectionPick station;
	for (auto [entity, location, appearance, workQueue] : ecsWorld->view<ecs::Location, ecs::Appearance, ecs::WorkQueue>()) {
		const glm::vec2 meters = view.meters(location.point);
		if (!ecs::isInstalledStation(*ecsWorld, entity) || movers->carries(entity)) {
			continue;
		}
		if (!selectableAt(entity, location.point)) {
			continue;
		}
		float dx = meters.x - worldPos.x;
		float dy = meters.y - worldPos.y;
		float dist = std::sqrt(dx * dx + dy * dy);

		const std::optional<worldview::DrawnMover> thing = drawn(entity);
		if (dist >= kSelectionRadius || !isPartsTemplate(dynamicRenderTemplate(*thing, appearance, view))) {
			continue;
		}
		if (!dynamicUnderClick(*thing, appearance, view, worldPos, kSelectionRadius)) {
			continue;
		}
		if (const SelectionPick pick = pickOf(entity, appearance, *thing, dist, false); pick.beats(station)) {
			station = pick;
		}
	}

	if (const ecs::EntityID closestStation = station.entity; closestStation != 0) {
		auto* location = ecsWorld->getComponent<ecs::Location>(closestStation);
		auto* appearance = ecsWorld->getComponent<ecs::Appearance>(closestStation);
		if (location != nullptr && appearance != nullptr) {
			candidates.emplace_back(CraftingStationSelection{closestStation, appearance->defName, location->point});
		}
	}

	// Priority 1.6: Furniture and placed objects: every placed parts item but an installed station (storage,
	// a table, a test box, any item on its crate). Packaged ones test the item and the crate under it; placed ones test their
	// own silhouette. The same loop picks a loose ground thing: a drawn, non-moving entity with no
	// stack and no crate whose def has capabilities (the rule placed world entities use). It is a small target, so a
	// click within kPilePickSlop of its center also hits. Centroid pre-cull first, same as the other dynamic types.
	SelectionPick furniture;
	SelectionPick groundThing;
	// A thing not in its crate is hit on all it draws, as a placed one is: a spawned tree's crown is far from its foot.
	const float drawnReach = std::max(assets::AssetRegistry::Get().maxReachMeters(), kSelectionRadius);
	for (auto [entity, location, appearance] : ecsWorld->view<ecs::Location, ecs::Appearance>()) {
		const glm::vec2 meters = view.meters(location.point);
		float dx = meters.x - worldPos.x;
		float dy = meters.y - worldPos.y;
		float dist = std::sqrt(dx * dx + dy * dy);

		const auto* packaging = ecsWorld->getComponent<ecs::Packaged>(entity);
		if (dist >= (packaging != nullptr ? kSelectionRadius : drawnReach)) {
			continue;
		}
		// Installed stations are picked above.
		if (ecs::isInstalledStation(*ecsWorld, entity)) {
			continue;
		}
		// A thing drawn in a colonist's arms is not drawn here (DynamicEntityRenderSystem skips it), so it isn't picked
		// here either.
		if (movers->carries(entity)) {
			continue;
		}
		if (!selectableAt(entity, location.point)) {
			continue;
		}
		const std::optional<worldview::DrawnMover> thing = drawn(entity);
		// A packaged thing is picked by what it is drawn as, its item on the crate or a bare crate, whatever its own def is.
		if (packaging == nullptr && !isPartsTemplate(dynamicRenderTemplate(*thing, appearance, view))) {
			// Piles are picked below, and the renderer draws only what has a Rotation.
			if (ecsWorld->hasComponent<ecs::ResourceStack>(entity) || ecs::isColonyMember(*ecsWorld, entity) ||
				!ecsWorld->hasComponent<ecs::Rotation>(entity)) {
				continue;
			}
			const assets::AssetDefinition* def = assets::AssetRegistry::Get().getDefinition(appearance.defName);
			if (def == nullptr || !def->capabilities.hasAny()) {
				continue;
			}
			if (dist >= kPilePickSlop && !dynamicUnderClick(*thing, appearance, view, worldPos, kSelectionRadius)) {
				continue;
			}
			if (const SelectionPick pick = pickOf(entity, appearance, *thing, dist, false); pick.beats(groundThing)) {
				groundThing = pick;
			}
			continue;
		}
		const bool packaged = packaging != nullptr;
		const worldview::StandingView seen = view.at(location.point);
		const bool under = packaged
							 ? worldview::cratedUnder(
								   worldview::cratedItem(appearance.defName), worldview::crateStands(seen),
								   seen.itemTurn(worldview::kGroundCrateTurnQuanta), worldPos, seen.itemRest()
							   )
							 : dynamicUnderClick(*thing, appearance, view, worldPos, kSelectionRadius);
		if (!under) {
			continue;
		}
		if (const SelectionPick pick = pickOf(entity, appearance, *thing, dist, packaged); pick.beats(furniture)) {
			furniture = pick;
		}
	}

	// The ghost of an item waiting to be installed picks that item. Ghosts draw over everything on the ground, so one comes
	// before the furniture under it, which the next click on the spot reaches.
	SelectionPick ghost;
	for (auto [entity, packaging, appearance] : ecsWorld->view<ecs::Packaged, ecs::Appearance>()) {
		const std::optional<PendingInstall> install = pendingInstall(*ecsWorld, entity, packaging);
		if (!install.has_value()) {
			continue;
		}
		const glm::vec2 stands = view.meters(install->point);
		const float		distance = glm::distance(stands, worldPos);
		const uint32_t	templateId = assets::AssetRegistry::Get().templateId(appearance.defName, {});
		if (distance >= kSelectionRadius || !isPartsTemplate(templateId)) {
			continue;
		}
		const worldview::StandingView seen = view.at(install->point);
		const uint32_t				  turn = seen.itemTurn(install->turnQuanta);
		if (!itemUnderClick(templateId, turn, seen.itemRest(), stands, worldPos, kSelectionRadius)) {
			continue;
		}
		const SelectionPick pick{
			.entity = entity, .anchorY = frontAnchorAt(templateId, turn, seen.itemRest(), stands, worldPos), .distance = distance
		};
		if (pick.beats(ghost)) {
			ghost = pick;
		}
	}

	const auto addFurniture = [&](ecs::EntityID entity) {
		const auto* location = ecsWorld->getComponent<ecs::Location>(entity);
		const auto* appearance = ecsWorld->getComponent<ecs::Appearance>(entity);
		if (location != nullptr && appearance != nullptr) {
			candidates.emplace_back(FurnitureSelection{entity, appearance->defName, location->point, ecsWorld->hasComponent<ecs::Packaged>(entity)});
		}
	};
	if (ghost.entity != 0) {
		addFurniture(ghost.entity);
	}
	if (furniture.entity != 0 && furniture.entity != ghost.entity) {
		addFurniture(furniture.entity);
	}

	// Priority 1.8: Loose ground piles (ResourceStack). Same centroid pre-cull, then the
	// silhouette of every sprite the pile draws. A single log or tool is a small target, so a
	// click within kPilePickSlop of the pile center also hits (like kWallPickSlopMm for thin
	// walls), but only when no pile's sprites contain the click, so slop around a small pile
	// never steals a click on a big neighbour's sprite. Nearest pile wins within each kind.
	float		  closestHitDist = kSelectionRadius;
	ecs::EntityID closestHit = 0;
	float		  closestSlopDist = kPilePickSlop;
	ecs::EntityID closestSlop = 0;

	for (auto [entity, location, appearance, stack] : ecsWorld->view<ecs::Location, ecs::Appearance, ecs::ResourceStack>()) {
		const glm::vec2 meters = view.meters(location.point);
		if (!selectableAt(entity, location.point)) {
			continue;
		}
		const float dx = meters.x - worldPos.x;
		const float dy = meters.y - worldPos.y;
		const float dist = std::sqrt(dx * dx + dy * dy);
		if (dist < closestSlopDist) {
			closestSlopDist = dist;
			closestSlop = entity;
		}
		if (dist >= closestHitDist) {
			continue;
		}
		const worldview::PileLayout pile = pileLayoutFor(*ecsWorld, appearance, stack, meters);
		bool						under = false;
		for (std::size_t i = 0; i < pile.count && !under; ++i) {
			under = spriteUnderClick(pile.sprites[i], worldPos, kPilePickSlop);
		}
		if (under) {
			closestHitDist = dist;
			closestHit = entity;
		}
	}

	if (const ecs::EntityID closestPile = closestHit != 0 ? closestHit : closestSlop; closestPile != 0) {
		auto* location = ecsWorld->getComponent<ecs::Location>(closestPile);
		auto* appearance = ecsWorld->getComponent<ecs::Appearance>(closestPile);
		if (location != nullptr && appearance != nullptr) {
			candidates.emplace_back(ResourcePileSelection{closestPile, appearance->defName, location->point});
		}
	}

	// Priority 1.9: the loose ground thing the furniture loop picked.
	if (const ecs::EntityID closestGround = groundThing.entity; closestGround != 0) {
		const auto* location = ecsWorld->getComponent<ecs::Location>(closestGround);
		const auto* appearance = ecsWorld->getComponent<ecs::Appearance>(closestGround);
		if (location != nullptr && appearance != nullptr) {
			candidates.emplace_back(GroundThingSelection{closestGround, appearance->defName, location->point});
		}
	}

	// Priority 2: Check world entities (static placed assets). Every one under the click is pushed as its own
	// candidate, frontmost first, so a same-spot click cycles front to back through the stack.
	for (const ThingUnder& thing : placedUnder(point)) {
		candidates.emplace_back(WorldEntitySelection{thing.placed.defName, thing.point});
	}

	// Priority 2.3: Openings (doors/windows). An opening sits IN the wall it cuts,
	// so a click on its footprint must beat the wall band underneath it (and the
	// foundation below that), while still losing to anything resting on top
	// (entities/items/colonists, handled above). Test the click against each
	// opening's oriented footprint (the same rectangle the render and indicator use)
	// in integer mm via exact point-in-polygon. Iterate openings() in its stable
	// insertion order; a contained hit wins, tie-break the highest id (deterministic,
	// matching foundationAt / segmentAt). Openings don't overlap, so "contained"
	// resolves uniquely except on a shared boundary, which the id tie-break settles.
	const bool clickSeen = visibility == nullptr || visibility->isSeen(point);
	if (constructionWorld != nullptr && clickSeen) {
		construction::OpeningId hitOpening = construction::kInvalidOpening;
		for (const auto& opening : constructionWorld->openings()) {
			const geometry::Ring footprint = construction::openingFootprint(*constructionWorld, clickFrame, opening);
			if (footprint.size() < 3) {
				continue;
			}
			if (geometry::pointInPolygon(clickMm, footprint) == geometry::PointInPolygon::Outside) {
				continue;
			}
			if (opening.id >= hitOpening) { // highest-id tie-break; ids are monotonic
				hitOpening = opening.id;
			}
		}
		if (hitOpening != construction::kInvalidOpening) {
			candidates.emplace_back(OpeningSelection{hitOpening});
		}
	}

	// Priority 2.5: Wall segments. A wall stands ON a foundation, so it must beat
	// foundation selection (a click on the wall band selects the wall, not the floor
	// under it) while still losing to anything that sits on the wall (entities, items,
	// colonists handled above). The per-segment pick radius is max(half-thickness,
	// UI slop): a thin wall gets a forgiving target, a thick wall keeps its own face.
	// segmentAt applies one radius to every segment (the topology store is
	// config-agnostic), so query with the widest needed radius, then confirm the hit
	// lies within its OWN segment's radius.
	if (constructionWorld != nullptr && clickSeen) {

		const std::int64_t queryRadiusMm = std::max(kWallPickSlopMm, maxWallHalfThicknessMm());

		const auto segmentId = constructionWorld->segmentAt(point, queryRadiusMm);
		if (segmentId != construction::kInvalidSegment) {
			const auto*								seg = constructionWorld->getSegment(segmentId);
			const std::optional<geometry::Vec2i64> v0 =
				seg != nullptr ? construction::vertexInFrame(clickFrame, *constructionWorld, seg->v0) : std::nullopt;
			const std::optional<geometry::Vec2i64> v1 =
				seg != nullptr ? construction::vertexInFrame(clickFrame, *constructionWorld, seg->v1) : std::nullopt;
			if (seg != nullptr && v0 && v1) {
				const std::int64_t segRadiusMm = std::max(kWallPickSlopMm, segmentHalfThicknessMm(*seg));
				if (geometry::withinDistanceOfSegment(clickMm, *v0, *v1, segRadiusMm)) {
					candidates.emplace_back(WallSegmentSelection{segmentId});
				}
			}
		}
	}

	// Priority 2.8: a pending floor removal, the part of a floor a cut is taking off. It lies over the
	// foundation it comes off, so it comes before it, and a click again on the spot reaches the foundation.
	if (constructionWorld != nullptr && clickSeen) {
		const construction::RemovalId removalId =
			constructionWorld->removalAt(point);
		if (removalId != construction::kInvalidRemoval) {
			candidates.emplace_back(FloorRemovalSelection{removalId});
		}
	}

	// Priority 3: Foundations. Quantize the click to integer mm and ask
	// the ConstructionWorld for the topmost foundation containing it. A colonist or
	// item sitting on the foundation outranks it via its earlier candidate slot.
	if (constructionWorld != nullptr && clickSeen) {
		auto foundationId = constructionWorld->foundationAt(point);
		if (foundationId != construction::kInvalidFoundation) {
			candidates.emplace_back(FoundationSelection{foundationId});
		}
	}

	if (fieldStore != nullptr && clickSeen) {
		for (const fields::Field& field : fieldStore->all()) {
			if (field.frame.reaches(point) &&
				geometry::pointInPolygon(field.frame.millimeters(point), field.ring) != geometry::PointInPolygon::Outside) {
				candidates.emplace_back(FieldSelection{field.id});
			}
		}
	}

	return candidates;
}

void SelectionSystem::handleClick(float screenX, float screenY, int viewportW, int viewportH) {
	if (ecsWorld == nullptr || camera == nullptr) {
		return;
	}

	// Convert screen position to world position
	const world::WorldPoint point = camera->screenToWorld(screenX, screenY, viewportW, viewportH, kPixelsPerMeter);

	LOG_DEBUG(Game, "Click at screen (%.1f, %.1f) -> %s", screenX, screenY, ecs::pointText(point).c_str());

	// Gather every entity under the cursor, ordered highest-priority-first, then build
	// the matching identity keys so we can tell a repeat same-spot click from a new one.
	const std::vector<Selection> candidates = gatherCandidates(point);
	std::vector<CandidateKey>	 keys;
	keys.reserve(candidates.size());
	for (const auto& candidate : candidates) {
		keys.emplace_back(candidateKey(candidate));
	}

	const glm::vec2 clickScreen{screenX, screenY};
	const float		dx = clickScreen.x - lastClickScreen.x;
	const float		dy = clickScreen.y - lastClickScreen.y;
	// 2D (Euclidean) distance, not per-axis: a diagonal click just outside the
	// radius must not count as the same spot and wrongly advance the cycle.
	const bool sameSpot = hasLastClick && (dx * dx + dy * dy) <= (kClickCycleTolerancePx * kClickCycleTolerancePx);

	if (sameSpot && !keys.empty() && keys == lastCandidateKeys) {
		// Same stack, same spot: advance to the next thing underneath.
		cycleIndex = (cycleIndex + 1) % candidates.size();
	} else {
		// New spot, or the stack changed: start fresh at the top-priority hit.
		cycleIndex = 0;
		lastCandidateKeys = keys;
	}

	hasLastClick = true;
	lastClickScreen = clickScreen;

	if (candidates.empty()) {
		selection = NoSelection{};
		LOG_DEBUG(Game, "No selectable entity found, deselecting");
	} else {
		selection = candidates[cycleIndex];
		LOG_DEBUG(
			Game,
			"Selected candidate %zu/%zu (type index %d)",
			cycleIndex + 1,
			candidates.size(),
			static_cast<int>(selection.index())
		);
	}

	if (callbacks.onSelectionChanged) {
		callbacks.onSelectionChanged(selection);
	}
}

void SelectionSystem::resetCycleState() {
	hasLastClick = false;
	lastCandidateKeys.clear();
	cycleIndex = 0;
}

void SelectionSystem::clearSelection() {
	resetCycleState();
	selection = NoSelection{};
	if (callbacks.onSelectionChanged) {
		callbacks.onSelectionChanged(selection);
	}
}

void SelectionSystem::selectColonist(ecs::EntityID entityId) {
	resetCycleState();
	selection = ColonistSelection{entityId};
	if (callbacks.onSelectionChanged) {
		callbacks.onSelectionChanged(selection);
	}
}

void SelectionSystem::setSelection(const Selection& newSelection) {
	resetCycleState();
	selection = newSelection;
	if (callbacks.onSelectionChanged) {
		callbacks.onSelectionChanged(selection);
	}
}

void SelectionSystem::renderIndicator(int viewportW, int viewportH) {
	if (ecsWorld == nullptr || camera == nullptr) {
		return;
	}

	// A ring stored in the ConstructionWorld, outlined in gold above the interim foundation render.
	const auto outlineRing = [&](const world::PointRing& ring, const char* id) {
		if (ring.size() < 3) {
			return;
		}
		const std::size_t corners = ring.size();
		for (std::size_t i = 0; i < corners; ++i) {
			const auto fromOnScreen = camera->worldToScreen(ring[i], viewportW, viewportH, kPixelsPerMeter);
			const auto toOnScreen = camera->worldToScreen(ring[(i + 1) % corners], viewportW, viewportH, kPixelsPerMeter);
			cedar::Primitives::drawLine(
				cedar::Primitives::LineArgs{
					.start = cedar::Vec2{fromOnScreen.x, fromOnScreen.y},
					.end = cedar::Vec2{toOnScreen.x, toOnScreen.y},
					.style =
						cedar::LineStyle{
							.color = cedar::Color(1.0F, 0.85F, 0.0F, 0.9F), // Gold, matches entity indicator
							.width = 3.0F,
						},
					.id = id,
					.key = 100,
				}
			);
		}
	};

	const auto outlineRings = [&](const world::PointRing& ring, const std::vector<world::PointRing>& holes, const char* id) {
		outlineRing(ring, id);
		for (const world::PointRing& hole : holes) {
			outlineRing(hole, id);
		}
	};

	// Foundations: outline the selected one's every ring (no single point).
	if (auto* foundationSel = std::get_if<FoundationSelection>(&selection)) {
		const construction::Foundation* foundation =
			(constructionWorld != nullptr) ? constructionWorld->get(foundationSel->id) : nullptr;
		if (foundation != nullptr) {
			outlineRings(foundation->ring, foundation->holes, "foundation-selection-indicator");
		}
		return;
	}

	if (auto* fieldSel = std::get_if<FieldSelection>(&selection)) {
		const fields::Field* field = fieldStore != nullptr ? fieldStore->get(fieldSel->id) : nullptr;
		if (field != nullptr) {
			outlineRing(field->outline, "field-selection-indicator");
		}
		return;
	}

	// A floor removal: outline the part it takes off.
	if (auto* removalSel = std::get_if<FloorRemovalSelection>(&selection)) {
		const construction::FloorRemoval* removal = constructionWorld != nullptr ? constructionWorld->getRemoval(removalSel->id) : nullptr;
		if (removal != nullptr) {
			outlineRings(removal->piece, removal->pieceHoles, "removal-selection-indicator");
		}
		return;
	}

	// Openings: outline the selected opening's footprint (the same oriented rectangle
	// the render and hit-test use), mirroring the foundation/wall gold-ring. Drawn
	// above the committed opening fill (z 63-64) at z 100.
	if (auto* openingSel = std::get_if<OpeningSelection>(&selection)) {
		const construction::Opening* opening =
			(constructionWorld != nullptr) ? constructionWorld->getOpening(openingSel->id) : nullptr;
		const construction::StructureGroup* structure =
			opening != nullptr ? constructionWorld->structureOfWall(opening->segment) : nullptr;
		if (structure != nullptr) {
			const world::Frame&	 frame = structure->frame;
			const geometry::Ring footprint = construction::openingFootprint(*constructionWorld, frame, *opening);
			const std::size_t	 n = footprint.size();
			for (std::size_t i = 0; i < n; ++i) {
				auto sa = camera->worldToScreen(frame.point(footprint[i]), viewportW, viewportH, kPixelsPerMeter);
				auto sb = camera->worldToScreen(frame.point(footprint[(i + 1) % n]), viewportW, viewportH, kPixelsPerMeter);
				cedar::Primitives::drawLine(
					cedar::Primitives::LineArgs{
						.start = cedar::Vec2{sa.x, sa.y},
						.end = cedar::Vec2{sb.x, sb.y},
						.style =
							cedar::LineStyle{
								.color = cedar::Color(1.0F, 0.85F, 0.0F, 0.9F), // Gold, matches wall/foundation indicator
								.width = 3.0F,
							},
						.id = "opening-selection-indicator",
						.key = 100,
					}
				);
			}
		}
		return;
	}

	// Wall segments: outline the selected segment's BAND (centerline offset by its
	// half-thickness), mirroring the foundation gold-ring. Using geometry::band for
	// the single segment keeps the indicator independent of the whole-graph junction
	// trim the interim wall render runs; the outline reads cleanly even where two
	// bands meet. Drawn above the wall band render (z 60-62) at z 100.
	if (auto* wallSel = std::get_if<WallSegmentSelection>(&selection)) {
		const construction::WallSegment* seg =
			(constructionWorld != nullptr) ? constructionWorld->getSegment(wallSel->id) : nullptr;
		const construction::Vertex* v0 = (seg != nullptr) ? constructionWorld->getVertex(seg->v0) : nullptr;
		const construction::Vertex* v1 = (seg != nullptr) ? constructionWorld->getVertex(seg->v1) : nullptr;
		if (seg != nullptr && v0 != nullptr && v1 != nullptr) {
			const std::int64_t halfThicknessMm = std::max<std::int64_t>(1, segmentHalfThicknessMm(*seg));
			const world::Frame	 frame = world::Frame::at(v0->point);
			const geometry::Ring band = geometry::band(frame.millimeters(v0->point), frame.millimeters(v1->point), halfThicknessMm);
			const std::size_t	 n = band.size();
			for (std::size_t i = 0; i < n; ++i) {
				auto sa = camera->worldToScreen(frame.point(band[i]), viewportW, viewportH, kPixelsPerMeter);
				auto sb = camera->worldToScreen(frame.point(band[(i + 1) % n]), viewportW, viewportH, kPixelsPerMeter);
				cedar::Primitives::drawLine(
					cedar::Primitives::LineArgs{
						.start = cedar::Vec2{sa.x, sa.y},
						.end = cedar::Vec2{sb.x, sb.y},
						.style =
							cedar::LineStyle{
								.color = cedar::Color(1.0F, 0.85F, 0.0F, 0.9F), // Gold, matches foundation indicator
								.width = 3.0F,
							},
						.id = "wall-segment-selection-indicator",
						.key = 100,
					}
				);
			}
		}
		return;
	}

	// Entity-backed selections (world entities, colonists, stations, furniture,
	// packaged items, loose piles) no longer draw here: their outlines are built by
	// buildEntityOutline and injected into the entity depth-sort render pass so a
	// nearer entity correctly occludes a farther selection's outline.
}

std::optional<ecs::ItemWhere> SelectionSystem::whereItemIs(ecs::EntityID item) const {
	std::optional<ecs::ItemWhere> where = findItemIn(*ecsWorld, lastItemHolder, item);
	if (!where.has_value()) {
		where = ecs::findItem(*ecsWorld, item);
		lastItemHolder = where.has_value() ? where->holder : ecs::kInvalidEntity;
	}
	return where;
}

worldview::SelectionOutline SelectionSystem::buildEntityOutline() const {
	worldview::SelectionOutline outline;
	if (ecsWorld == nullptr) {
		return outline;
	}

	auto& assetRegistry = assets::AssetRegistry::Get();
	// An ECS entity's outline is measured in the view DynamicEntityRenderSystem measures it in, from where that draws it
	// (drawn), so its depth keys equal the renderer's bit for bit.
	const world::ChunkCoordinate renderOrigin = renderSystem != nullptr ? renderSystem->renderDataOrigin()
												: camera != nullptr		? camera->currentChunk()
																		: world::ChunkCoordinate{};
	const worldview::ViewFrame	 view = renderSystem != nullptr ? renderSystem->renderDataView()
																: worldview::ViewFrame(renderOrigin, camera != nullptr ? camera->ground() : world::GroundTurn{});
	// The entity's own depth key, exactly as the renderer sorts it, so the outline injects at the depth the
	// entity draws (a silhouette's or a unioned ring's lowest point can differ from it).
	float anchorY = 0.0F;
	// Composite selections (a pile's sprites) collect world-mm rings here to union.
	std::vector<geometry::Ring> compositeMm;
	// Everything but a parts item is one piece of closed rings.
	std::vector<std::vector<cedar::Vec2>> worldRings;

	ecs::EntityID pile = ecs::kInvalidEntity;
	ecs::EntityID container = ecs::kInvalidEntity; // the storage container a selected item is in
	if (const auto* pileSel = std::get_if<ResourcePileSelection>(&selection)) {
		pile = pileSel->entityId;
	} else if (const auto* itemSel = std::get_if<ItemSelection>(&selection)) {
		if (const std::optional<ecs::ItemWhere> where = whereItemIs(itemSel->entityId); where.has_value()) {
			if (where->place == ecs::ItemPlace::Pile) {
				pile = where->holder;
			} else if (ecsWorld->hasComponent<ecs::StorageConfiguration>(where->holder)) {
				container = where->holder;
			}
		}
	}

	// World entities: re-resolve the live PlacedEntity by defName + position and
	// build its silhouette at the static/baked transform. A felled or unloaded
	// entity resolves to nullptr -> invalid outline (draws nothing).
	if (const auto* worldSel = std::get_if<WorldEntitySelection>(&selection)) {
		world::ChunkCoordinate		indexedIn;
		const assets::PlacedEntity* pe = placementExecutor != nullptr ? resolveWorldEntity(*placementExecutor, *worldSel, &indexedIn) : nullptr;
		if (pe == nullptr) {
			return outline;
		}
		// Measured from the middle of the chunk whose index holds it, as the depth gather keeps it, so the keys match.
		const assets::Upright drawn = assets::staticUprightOf(*pe, world::ViewTurn(view.turns().of(indexedIn)));
		outline.origin = indexedIn;
		anchorY = drawn.anchorY;
		const auto* sil = assetRegistry.getSilhouette(pe->templateId);
		if (sil == nullptr || !sil->valid) {
			return outline;
		}
		appendWorldRings(sil->rings, assets::InstanceTransform(drawn.position, drawn.rotation, drawn.scale), worldRings);
	} else if (pile != ecs::kInvalidEntity) {
		// Loose pile: every sprite of the shared pile layout at its instance
		// transform, unioned into one outline around the heap as drawn. A drained (destroyed)
		// pile -> invalid outline.
		outline.origin = renderOrigin;
		const std::optional<worldview::DrawnMover> shown = drawn(pile);
		const auto*								   appearance = ecsWorld->getComponent<ecs::Appearance>(pile);
		const auto*								   stack = ecsWorld->getComponent<ecs::ResourceStack>(pile);
		if (!shown.has_value() || appearance == nullptr || stack == nullptr) {
			return outline;
		}
		const worldview::PileLayout heap = pileLayoutFor(*ecsWorld, *appearance, *stack, view.meters(shown->place));
		const auto*					sil = assetRegistry.getSilhouette(heap.sprites[0].templateId);
		if (sil == nullptr || !sil->valid) {
			return outline;
		}
		for (std::size_t i = 0; i < heap.count; ++i) {
			const assets::EntitySprite& sprite = heap.sprites[i];
			appendWorldRingsMm(sil->rings, assets::InstanceTransform(sprite.position, sprite.rotation, sprite.scale), compositeMm);
		}
		anchorY = heap.sprites[heap.count - 1].anchorY; // the front-most sprite's key
	} else {
		// Colonists, animals, crafting stations, and placed furniture all resolve from the ECS.
		ecs::EntityID entityId = container;
		if (const auto* colonistSel = std::get_if<ColonistSelection>(&selection)) {
			entityId = colonistSel->entityId;
		} else if (const auto* animalSel = std::get_if<AnimalSelection>(&selection)) {
			entityId = animalSel->entityId;
		} else if (const auto* stationSel = std::get_if<CraftingStationSelection>(&selection)) {
			entityId = stationSel->entityId;
		} else if (const auto* furnitureSel = std::get_if<FurnitureSelection>(&selection)) {
			entityId = furnitureSel->entityId;
		} else if (const auto* groundSel = std::get_if<GroundThingSelection>(&selection)) {
			entityId = groundSel->entityId;
		}
		if (entityId == 0) {
			return outline; // construction / room / an item someone has on them / no selection: nothing of its own drawn
		}
		// An animal selected by its held hunt badge is out of sight: an outline would show where it has gone.
		if (std::holds_alternative<AnimalSelection>(selection) && !PlayerSight::of(*ecsWorld).seesCreature(*ecsWorld, *movers, entityId)) {
			return outline;
		}

		outline.origin = renderOrigin;
		const std::optional<worldview::DrawnMover> shown = drawn(entityId);
		const auto*								   appearance = ecsWorld->getComponent<ecs::Appearance>(entityId);
		if (!shown.has_value() || appearance == nullptr) {
			return outline;
		}

		// A thing drawn in a colonist's arms is not where its entity is and has no outline.
		if (movers->carries(entityId)) {
			return outline;
		}
		// A packaged entity, furniture or station, is outlined as the item that stands on its crate (the crate for an
		// item with no parts), which is a parts item at the size it is drawn there.
		const bool packaged = ecsWorld->hasComponent<ecs::Packaged>(entityId);
		const worldview::CratedItem* crated = packaged ? &worldview::cratedItem(appearance->defName) : nullptr;
		const uint32_t templateId = !packaged ? dynamicRenderTemplate(*shown, *appearance, view)
									: crated->itemTemplate != 0 ? crated->itemTemplate : crated->crateTemplate;
		if (isPartsTemplate(templateId)) {
			const worldview::StandingView seen = view.at(shown->place);
			const uint32_t	turn = packaged ? seen.itemTurn(worldview::kGroundCrateTurnQuanta) : turnOf(*shown, view);
			const glm::vec2 stands = packaged ? worldview::crateStands(seen) : view.meters(shown->place);
			const glm::vec2 itemPosition =
				packaged && crated->itemTemplate != 0 ? worldview::cratedItemPosition(*crated, stands, assets::turnRadiansFromQuanta(turn) + seen.itemRest()) : stands;
			const assets::InstanceTransform drawnAs(itemPosition, seen.itemRest(), 1.0F);
			// A parts item: its view's outline at its turn, a piece a depth strip, each drawn at its strip's anchor, so
			// something sorting among the strips draws over the outline where it is in front (rotatable-placed-items 15).
			const assets::ItemSilhouette* item = assetRegistry.itemSilhouette(templateId, turn);
			const assets::ItemLayout*	  layout = assetRegistry.stripLayout(templateId, turn);
			if (item == nullptr || layout == nullptr || !item->silhouette.valid) {
				return outline;
			}
			for (size_t strip = 0; strip < layout->layout.strips.size() && strip < item->stripLines.size(); ++strip) {
				if (item->stripLines[strip].empty()) {
					continue;
				}
				worldview::SelectionOutline::Piece& piece = outline.pieces.emplace_back();
				piece.closed = false;
				piece.anchorY = assets::computeAnchorY(itemPosition.y, layout->layout.strips[strip].anchorLocalY, 1.0F);
				for (const std::vector<glm::vec2>& line : item->stripLines[strip]) {
					std::vector<cedar::Vec2>& worldLine = piece.lines.emplace_back();
					worldLine.reserve(line.size());
					for (const glm::vec2& point : line) {
						const glm::vec2 drawn = drawnAs.toWorld(point);
						worldLine.push_back(cedar::Vec2{drawn.x, drawn.y});
					}
				}
			}
			outline.itemLayout = layout;
			outline.itemPosition = itemPosition;
			outline.valid = !outline.pieces.empty();
			outline.rgba = {1.0F, 0.85F, 0.0F, 0.9F};
			outline.widthPx = kOutlineWidthPx;
			return outline;
		} else if (isFigureTemplate(templateId)) {
			// A skeleton figure: the outline of his shape at his pose, limbs and all, at the depth key his record has,
			// behind him so his own parts cover the inner half of the line standing or walking. Under a bed's cover the
			// cloth lying flat round him is in his mesh and would hide the line, so there it is drawn over him.
			worldview::FigureDrawing* const						  figures = renderSystem != nullptr ? &renderSystem->figureDrawing() : nullptr;
			const std::optional<worldview::FigureDrawing::Placed> placed = figures != nullptr ? figures->placed(entityId) : std::nullopt;
			const assets::AssetSilhouette*						  shape = placed.has_value() ? figures->outlineOf(entityId) : nullptr;
			if (shape == nullptr || !shape->valid) {
				return outline;
			}
			const assets::InstanceTransform drawnAs(placed->position, placed->rotation, 1.0F);
			// Seated in an item he is drawn slice by slice among its strips, and his outline with him: each slice's
			// lines behind that slice, so the chair's back covers the line where it covers him.
			if (std::vector<worldview::FigureDrawing::OutlinePiece> slices = figures->slicedOutlineOf(entityId); !slices.empty()) {
				for (worldview::FigureDrawing::OutlinePiece& slice : slices) {
					worldview::SelectionOutline::Piece& piece = outline.pieces.emplace_back();
					piece.closed = false;
					piece.anchorY = slice.anchorY;
					for (const std::vector<glm::vec2>& line : slice.lines) {
						std::vector<cedar::Vec2>& worldLine = piece.lines.emplace_back();
						worldLine.reserve(line.size());
						for (const glm::vec2& point : line) {
							const glm::vec2 drawn = drawnAs.toWorld(point);
							worldLine.push_back(cedar::Vec2{drawn.x, drawn.y});
						}
					}
				}
				outline.behindOwner = true;
				outline.valid = true;
				outline.rgba = {1.0F, 0.85F, 0.0F, 0.9F};
				outline.widthPx = kOutlineWidthPx;
				return outline;
			}
			appendWorldRings(shape->rings, drawnAs, worldRings);
			anchorY = placed->anchorY;
			outline.behindOwner = !placed->paintsPastOutline;
		} else {
			// A cutout creature or a loose thing: the facing sprite's silhouette where its pose puts it, at the depth
			// key DynamicEntityRenderSystem draws it by. The silhouette is the rest pose, so a sprite with a motion (an
			// animal walking) has its outline behind it, where the swinging limbs draw over the line.
			const auto* sil = assetRegistry.getSilhouette(templateId);
			if (sil == nullptr || !sil->valid) {
				return outline;
			}
			// A clip that moves the creature as one (laid down to sleep) moves its outline with it.
			const worldview::PosedSprite posed = worldview::posedSprite(*shown, appearance->defName, view.at(shown->place));
			const glm::vec2 drawnAt = view.meters(shown->drawnAt());
			for (const geometry::Ring& ring : sil->rings) {
				if (ring.size() < 2) {
					continue;
				}
				std::vector<cedar::Vec2>& worldRing = worldRings.emplace_back();
				worldRing.reserve(ring.size());
				for (const geometry::Vec2i64& millimetres : ring) {
					const cedar::Vec2 local = geometry::dequantize(millimetres);
					const glm::vec2	  world = posed.toWorld(drawnAt, appearance->scale, {local.x, local.y});
					worldRing.push_back(cedar::Vec2{world.x, world.y});
				}
			}
			anchorY = worldview::dynamicDrawKey(
				assetRegistry, posed.defName, worldview::templateBounds(assetRegistry.templateRecord(templateId).mesh), appearance->traits.ageClass, drawnAt.y,
				appearance->scale
			);
			outline.behindOwner = posed.motion != nullptr && !posed.motion->clips.empty();
		}
	}

	if (!compositeMm.empty()) {
		for (const geometry::Ring& ring : unionCompositeRings(std::move(compositeMm))) {
			std::vector<cedar::Vec2> worldRing;
			worldRing.reserve(ring.size());
			for (const geometry::Vec2i64& mm : ring) {
				const cedar::Vec2 w = geometry::dequantize(mm);
				worldRing.push_back(w);
			}
			worldRings.push_back(std::move(worldRing));
		}
	}

	outline.valid = !worldRings.empty();
	if (outline.valid) {
		outline.pieces.push_back({.lines = std::move(worldRings), .closed = true, .anchorY = anchorY});
		outline.rgba	= {1.0F, 0.85F, 0.0F, 0.9F};
		outline.widthPx = kOutlineWidthPx;
	}
	return outline;
}

} // namespace world_sim
