#pragma once

#include "assets/placement/EntitySprite.h"
#include "world/rendering/DrawnAnimation.h"
#include "world/rendering/DrawnMovers.h"
#include "world/rendering/FigureDrawing.h"
#include "world/rendering/TemplateBounds.h"
#include <assets/DetailLevels.h>
#include <ecs/EntityID.h>
#include <ecs/components/Appearance.h>
#include <world/chunk/ChunkCoordinate.h>

#include <deque>
#include <limits>
#include <unordered_map>
#include <vector>

namespace ecs {
class World;
}

namespace worldview {

/// Collects renderable entities and produces their records for the entity renderer. A creature whose def is a
/// skeleton figure is FigureDrawing's; every other creature draws its facing's cutout sprite.
/// Movers are drawn as `movers` shows them and everything else as the world has it. Run once a frame, after the
/// simulation's updates; it is no part of them.
class DynamicEntityRenderSystem {
public:
    /// Makes the frame's records. Clips and turns advance by the play between the time `movers` shows and the time it
    /// showed at the last collect, so they stand still in a pause and follow the game's speed.
    void collect(ecs::World& world, const DrawnMovers& movers);

    /// The last collect's records.
    [[nodiscard]] const std::vector<assets::EntitySprite>& getRenderData() const {
        return renderData;
    }

    /// The render data's positions are metres from this chunk's middle, read from each entity's Location, along the
    /// render frame's axes: the ground as `ground` has it turned (world::WorldCamera::ground). The game sets it to the
    /// camera's before the collect, so the floats are small where the camera looks; the renderer shifts them into its
    /// frame by the middle's place there.
    void setOrigin(world::ChunkCoordinate chunk, const world::GroundTurn& ground) {
        origin = chunk;
        view = ViewFrame(chunk, ground);
    }
    /// What the last collect's positions, and every record's side, turn, and depth, are in.
    [[nodiscard]] const ViewFrame& renderDataView() const { return view; }

    /// The camera's density in pixels a metre, which picks the detail level a skeleton figure's mesh is cut at. The
    /// game sets it before the collect, as it sets the origin.
    void setScreenDensity(float pixelsPerMeter) { screenPixelsPerMeter = pixelsPerMeter; }

    /// The ground the camera shows, in the render data's metres: skeleton figures far off it hold no mesh, and
    /// one near it has a mesh built ahead. Everywhere until the game sets it, before the collect, as it sets the origin.
    void setVisibleGround(glm::vec2 low, glm::vec2 high) {
        visibleLow = low;
        visibleHigh = high;
    }

    /// What the last collect's skeleton figures cost (/api/state?what=uprights).
    [[nodiscard]] const FigureDrawing::Counters& figureCounters() const { return figures.counters(); }
    /// The last collect's skeleton figures as drawn, for a click, the selection outline, and a marker over a head.
    [[nodiscard]] FigureDrawing& figureDrawing() { return figures; }
    /// Where `entity`'s clip and turn have got to; null for one not drawn yet. Only tests ask: a record has the shape the
    /// cycle makes and not how far round it is, and a mover out of sight, whose cycle runs on, has no record.
    [[nodiscard]] const DrawnAnimation* animationOf(ecs::EntityID entity) const {
        const auto found = animations.find(entity);
        return found != animations.end() ? &found->second : nullptr;
    }
    [[nodiscard]] world::ChunkCoordinate renderDataOrigin() const { return origin; }

private:
    /// One record a depth strip of a parts item at its turn as `seen` has it, at scale 1.
    void pushItemStrips(uint32_t templateId, const ecs::Appearance& appearance, glm::vec2 position, float groundRadians, const StandingView& seen);

    std::unordered_map<ecs::EntityID, DrawnAnimation> animations; // every mover's, kept while it is out of sight
    double                            lastShown = 0.0; // DrawnMovers::shownTime at the last collect

    std::vector<assets::EntitySprite> renderData;
    world::ChunkCoordinate            origin;
    ViewFrame                         view;
    float                             screenPixelsPerMeter = assets::kReferencePixelsPerMeter;
    glm::vec2                         visibleLow{std::numeric_limits<float>::lowest()};
    glm::vec2                         visibleHigh{std::numeric_limits<float>::max()};
    FigureDrawing                     figures;
    TemplateBoundsCache               spriteBoxes; // a still or cutout sprite's template bounds, read for each of its records

    std::vector<assets::GroundSpan> groundSpans; // this frame's item strips, pile sprites, and still sprites with no footprint

    // Per-frame backing store for animated entities' per-part transforms. A deque so push_back
    // keeps earlier entries' addresses stable (EntitySprite::partTransforms points in here).
    // Cleared at the top of each collect.
    std::deque<std::vector<assets::PartTransform>> partTransformStore;
};

}  // namespace worldview
