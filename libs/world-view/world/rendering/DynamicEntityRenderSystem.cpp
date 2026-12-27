#include "DynamicEntityRenderSystem.h"

#include <ecs/World.h>
#include <ecs/CreaturePose.h>
#include <ecs/MoverSight.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/FacingDirection.h>
#include <ecs/components/Location.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/Transform.h>
#include <ecs/systems/PlayerVisibilitySystem.h>

#include "assets/AssetRegistry.h"
#include "assets/MotionEval.h"
#include "assets/placement/WorldDepthSort.h"		// computeAnchorY (canonical ground-contact rule)
#include "world/rendering/PackagedLayout.h"			// a packaged entity's item on its crate
#include "world/rendering/PileLayout.h"				// shared loose-pile placement (no drift)
#include "world/rendering/TemplateBounds.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace worldview {

namespace {

std::string_view facingSide(std::optional<ecs::CardinalDirection> facing, const StandingView& seen) {
    return facing.has_value() ? ecs::directionSuffix(seen.facing(*facing)) : std::string_view{};
}

std::optional<ecs::CardinalDirection> facingOf(const ecs::World& world, ecs::EntityID entity) {
    const auto* facing = world.getComponent<ecs::FacingDirection>(entity);
    return facing != nullptr ? std::optional(facing->direction) : std::nullopt;
}

} // namespace

void DynamicEntityRenderSystem::collect(ecs::World& world, const DrawnMovers& movers) {
    renderData.clear();
    partTransformStore.clear();
    groundSpans.clear();

    auto& assetRegistry = assets::AssetRegistry::Get();
    // Last frame's records are gone, so the layouts no item asked for then can go too; every installed item asks for
    // its own below (rotatable-placed-items 10).
    assetRegistry.releaseUnaskedLayouts();
    const ecs::PlayerVisibilitySystem* visibility = ecs::PlayerVisibilitySystem::gate(world);

    // Velocity is held while paused, so the walk cycle runs on the play shown and not the frame's own seconds, which
    // would keep the legs going.
    const auto seconds = static_cast<float>(std::max(0.0, movers.shownTime() - lastShown));
    lastShown = movers.shownTime();
    std::erase_if(animations, [&world](const auto& entry) { return !world.isAlive(entry.first); });

    figures.beginFrame({
        .seconds = seconds,
        .view = view,
        .pixelsPerMeter = screenPixelsPerMeter,
        .visibleLow = visibleLow,
        .visibleHigh = visibleHigh,
    });

    // A thing that does not walk is made into records only within kStillReach of the ground the camera shows, wider
    // than any sprite reaches: one far off (a storage container holding its chunks) costs the frame nothing. Creatures are
    // all made, as the figures' builds and markers read every one.
    constexpr glm::vec2 kStillReach(512.0F);
    const glm::vec2 nearLow = visibleLow - kStillReach;
    const glm::vec2 nearHigh = visibleHigh + kStillReach;

    // Collect all entities with position and appearance
    for (auto [entity, location, rot, appearance] :
         world.view<ecs::Location, ecs::Rotation, ecs::Appearance>()) {
        std::optional<DrawnMover> mover;
        if (ecs::isMover(world, entity)) {
            mover = movers.shown(entity);
            if (!mover.has_value()) {
                continue;
            }
        }
        const world::WorldPoint place = mover.has_value() ? mover->place : location.point;
        const std::optional<ecs::CardinalDirection> facing = mover.has_value() ? mover->facing : facingOf(world, entity);
        const StandingView seen = view.at(place);
        if (!mover.has_value()) {
            const glm::vec2 at = seen.position();
            if (at.x < nearLow.x || at.y < nearLow.y || at.x > nearHigh.x || at.y > nearHigh.y) {
                // A pending install, and an installed parts item, keep their layouts asked for wherever they lie, as
                // below, so one coming into view draws on its first frame.
                if (const auto* packaged = world.getComponent<ecs::Packaged>(entity)) {
                    if (packaged->targetPosition.has_value()) {
                        (void)assetRegistry.stripLayout(
                            assetRegistry.templateId(appearance.defName, {}),
                            view.at(*packaged->targetPosition).itemTurnOf(packaged->targetRotation.value_or(rot.radians))
                        );
                    }
                } else {
                    const uint32_t templateId = assetRegistry.templateId(appearance.defName + std::string(facingSide(facing, seen)), appearance.traits);
                    if (const assets::AssetDefinition* def = assetRegistry.templateRecord(templateId).def; def != nullptr && def->parts != nullptr) {
                        (void)assetRegistry.stripLayout(templateId, seen.itemTurnOf(rot.radians));
                    }
                }
                continue;
            }
        }
        if (!ecs::moverShows(world, entity, place, visibility)) {
            continue;
        }
        // What a mover is doing may put it somewhere and turn it (a bed).
        const glm::vec2 position = mover.has_value() ? view.meters(mover->drawnAt()) : seen.position();

        // Check if entity is packaged
        auto* packaged = world.getComponent<ecs::Packaged>(entity);

        if (packaged != nullptr) {
            const bool pending = packaged->targetPosition.has_value();
            // One a colonist carries is drawn by its carrier, in his arms (FigureDrawing, skeleton-figures 4.11): the
            // sim lifts it and gives it to him in one step, so it is never both here and there, nor neither.
            if (packaged->beingCarried && !pending) {
                continue;
            }
            const uint32_t packagedTemplate = assetRegistry.templateId(appearance.defName, {});
            // A pending install asks for the layout at its target's turn, carried or not, so the item's reference view
            // stays resident until a colonist installs it there and it draws on its first frame (rotatable-placed-items 10).
            if (pending) {
                (void)assetRegistry.stripLayout(
                    packagedTemplate, view.at(*packaged->targetPosition).itemTurnOf(packaged->targetRotation.value_or(rot.radians))
                );
            }
            if (packaged->beingCarried) {
                continue;
            }

            // Packaged furniture on the ground: the item on its crate, as the strips of their layouts, which the
            // packaged hit-test and outline read too.
            worldview::cratedRecords(
                worldview::cratedItem(appearance.defName), worldview::crateStands(seen),
                seen.itemTurn(worldview::kGroundCrateTurnQuanta), renderData, &groundSpans, seen.itemRest()
            );
            continue;
        }

        // Normal (non-packaged) entity rendering
        assets::EntitySprite placed;

        // A thing with a FacingDirection draws the sprite of its side.
        const std::string_view side = facingSide(facing, seen);
        std::string defName = appearance.defName + std::string(side);

        placed.traits = appearance.traits;
        const auto*           stack = world.getComponent<ecs::ResourceStack>(entity);
        const worldview::LooseItem look = stack != nullptr ? worldview::looseItem(world, defName, appearance.traits, stack->uniqueItem)
                                                           : worldview::LooseItem{.templateId = assetRegistry.templateId(defName, appearance.traits)};
        placed.templateId = look.templateId;

        // A parts item enters the stream as its depth strips, each anchored on its own stretch of the
        // item's collider, its turn carried by the strip layout (rotatable-placed-items 8). Told by the
        // template's def, read with its mesh under the one lock that lookup always took.
        const assets::AssetRegistry::TemplateRecord templateRecord = assetRegistry.templateRecord(placed.templateId);
        // A skeleton figure: its records come after every item's, below.
        if (templateRecord.def != nullptr && templateRecord.def->figure != nullptr) {
            if (mover.has_value()) {
                figures.add(world, entity, *templateRecord.def, *mover, animations[entity]);
            }
            continue;
        }
        if (templateRecord.def != nullptr && templateRecord.def->parts != nullptr) {
            pushItemStrips(placed.templateId, appearance, position, mover.has_value() ? mover->headingRadians : rot.radians, seen);
            continue;
        }
        placed.defName = defName;

        // The mesh is about the def's pivot, which the entity's position is: drawn at it, as
        // the outline and hit-test place it.
        const auto*            mesh   = templateRecord.mesh;
        const cedar::Rect bounds = spriteBoxes.bounds(assetRegistry, placed.templateId);

        // Loose ground pile: a heap of sprites sized by its count, laid out by the shared pile
        // layout so the hit-test and outline match what's drawn.
        if (stack != nullptr) {
            const worldview::PileItem   item = worldview::pileItem(assetRegistry.getDefinition(appearance.defName));
            const worldview::PileLayout pile = worldview::pileLayout(
                position, defName, look, appearance.scale, appearance.colorTint, bounds, item, stack->quantity
            );
            for (std::size_t i = 0; i < pile.count; ++i) {
                const assets::EntitySprite& sprite = pile.sprites[i];
                if (item.flat) {
                    renderData.push_back(sprite);
                    continue;
                }
                // A pile is low and its sprite is drawn about the middle of its ground: the lower half is what a
                // colonist walking through it stands in.
                groundSpans.push_back({
                    .minX = sprite.position.x + bounds.x * sprite.scale,
                    .maxX = sprite.position.x + (bounds.x + bounds.width) * sprite.scale,
                    .backY = sprite.position.y + (bounds.y + 0.5F * bounds.height) * sprite.scale,
                    .frontKey = sprite.anchorY,
                });
                renderData.push_back(sprite);
            }
            continue;
        }

        placed.position = position;
        placed.scale = appearance.scale;
        placed.colorTint = appearance.colorTint;
        placed.anchorY = worldview::dynamicDrawKey(assetRegistry, defName, bounds, placed.traits.ageClass, placed.position.y, placed.scale);
        // A thing with no footprint that does not move (a bush) stands in ground a colonist can stand in too, as a
        // pile does: its sprite is keyed at its lower edge, and its lower half is the ground a figure beside it is in.
        if (templateRecord.def != nullptr && templateRecord.def->collisionFor(placed.traits.ageClass).type == assets::CollisionShapeType::None &&
            !mover.has_value()) {
            groundSpans.push_back({
                .minX = placed.position.x + bounds.x * placed.scale,
                .maxX = placed.position.x + (bounds.x + bounds.width) * placed.scale,
                .backY = placed.position.y + (bounds.y + 0.5F * bounds.height) * placed.scale,
                .frontKey = placed.anchorY,
            });
        }

        // Motion: the walk clip while it moves, else the clip of what it is doing, else the rest pose on the
        // fast instanced path. The clip's cycle runs on the play shown, by metres walked or by seconds.
        if (mover.has_value() && mesh != nullptr && !mesh->parts.empty()) {
            DrawnAnimation& animation = animations[entity];
            const assets::MotionDef* motion = assetRegistry.getMotion(defName);
            constexpr float kMovingSpeed = 0.05F; // m/s; slower is standing
            const std::string_view wanted = mover->speed > kMovingSpeed ? std::string_view("walk") : mover->pose.motion;
            const assets::MotionClip* clip = motion != nullptr && !wanted.empty() ? motion->findClip(wanted, side) : nullptr;
            if (clip == nullptr) {
                animation.clip.clear();
                animation.phase = 0.0F;
            } else {
                if (animation.clip != wanted) {
                    animation.clip = wanted;
                    animation.phase = 0.0F;
                }
                const float cycles = clip->timed() ? seconds / clip->period
                                                   : mover->speed * seconds / clip->stride;
                animation.phase += cycles;
                animation.phase -= std::floor(animation.phase);

                std::unordered_map<std::string, assets::PartTransform> transforms;
                assets::evaluateClip(*clip, animation.phase, transforms);
                if (!transforms.empty()) {
                    std::vector<assets::PartTransform> aligned(mesh->parts.size());
                    for (size_t part = 0; part < mesh->parts.size(); ++part) {
                        const auto found = transforms.find(mesh->parts[part].name);
                        if (found != transforms.end()) {
                            aligned[part] = found->second;
                        }
                    }
                    partTransformStore.push_back(std::move(aligned));
                    placed.partTransforms = &partTransformStore.back();
                }
            }
        }

        renderData.push_back(std::move(placed));
    }
    // Every figure is in, so what must be built in this frame is built together, and every item and pile is in, so a
    // figure standing beside one can be keyed after it (skeleton-figures 5.9, 5.15).
    figures.buildNeeded();
    figures.finish(renderData, groundSpans);
    figures.endFrame();
}

void DynamicEntityRenderSystem::pushItemStrips(uint32_t templateId, const ecs::Appearance& appearance, glm::vec2 position, float groundRadians, const StandingView& seen) {
    // The generation is read first, so a record is never stamped newer than its layout. Layouts go at the next
    // collect's releaseUnaskedLayouts or at a registry clear; the renderer reads a record's layout only while the
    // registry's generation is still the record's, so a clear between this collect and the render can't leave it
    // reading a freed layout.
    auto&                     registry = assets::AssetRegistry::Get();
    const uint64_t            generation = registry.generation();
    const assets::ItemLayout* layout = registry.stripLayout(templateId, seen.itemTurnOf(groundRadians));
    if (layout == nullptr) {
        return;
    }
    // Carried by template id and layout: no name on the records.
    for (uint32_t strip = 0; strip < layout->layout.strips.size(); ++strip) {
        assets::EntitySprite placed;
        placed.traits = appearance.traits;
        placed.templateId = templateId;
        placed.position = position;
        placed.rotation = seen.itemRest();
        placed.colorTint = appearance.colorTint;
        const assets::ItemStrip& cut = layout->layout.strips[strip];
        placed.anchorY = assets::computeAnchorY(position.y, cut.anchorLocalY, 1.0F);
        if (!cut.flat) {
            groundSpans.push_back({
                .minX = position.x + cut.minX,
                .maxX = position.x + cut.maxX,
                .backY = position.y + cut.backLocalY,
                .frontKey = placed.anchorY,
            });
        }
        placed.itemLayout = layout;
        placed.strip = strip;
        placed.layoutGeneration = generation;
        renderData.push_back(std::move(placed));
    }
}

}  // namespace worldview
