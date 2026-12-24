#pragma once

#include "assets/placement/EntitySprite.h"
#include "world/rendering/FigureDrawing.h"
#include "world/rendering/TemplateBounds.h"
#include <assets/DetailLevels.h>
#include <ecs/ISystem.h>
#include <ecs/components/Appearance.h>
#include <world/chunk/ChunkCoordinate.h>

#include <deque>
#include <limits>
#include <vector>

namespace worldview {

/// Collects renderable entities and produces their records for the entity renderer. A creature whose def is a
/// skeleton figure is FigureDrawing's; every other creature draws its facing's cutout sprite.
/// Priority: 900 (runs late, after all movement/physics updates)
class DynamicEntityRenderSystem : public ecs::ISystem {
public:
    void update(float deltaTime) override;

    [[nodiscard]] int priority() const override { return 900; }
    [[nodiscard]] const char* name() const override { return "DynamicEntityRender"; }

    /// Get the render data for this frame.
    /// Call this after update() to get entities for rendering.
    [[nodiscard]] const std::vector<assets::EntitySprite>& getRenderData() const {
        return renderData;
    }

    /// The render data's positions are metres from this chunk's corner, read from each entity's Location, along the
    /// render frame's axes: the ground as `ground` has it turned (world::WorldCamera::ground). The game sets it to the
    /// camera's before the update, so the floats are small where the camera looks; the renderer shifts them into its
    /// frame by the corner's place there.
    void setOrigin(world::ChunkCoordinate chunk, const world::GroundTurn& ground) {
        origin = chunk;
        view = ViewFrame(world::WorldPoint(chunk, glm::dvec2(0.0)), ground);
    }
    /// What the last update's positions, and every record's side, turn, and depth, are in.
    [[nodiscard]] const ViewFrame& renderDataView() const { return view; }

    /// The camera's density in pixels a metre, which picks the detail level a skeleton figure's mesh is cut at. The
    /// game sets it before the update, as it sets the origin.
    void setScreenDensity(float pixelsPerMeter) { screenPixelsPerMeter = pixelsPerMeter; }

    /// The ground the camera shows, in the render data's metres: skeleton figures far off it hold no mesh, and
    /// one near it has a mesh built ahead. Everywhere until the game sets it, before the update, as it sets the origin.
    void setVisibleGround(glm::vec2 low, glm::vec2 high) {
        visibleLow = low;
        visibleHigh = high;
    }

    /// What the last update's skeleton figures cost (/api/state?what=uprights).
    [[nodiscard]] const FigureDrawing::Counters& figureCounters() const { return figures.counters(); }
    /// The last update's skeleton figures as drawn, for a click, the selection outline, and a marker over a head.
    [[nodiscard]] FigureDrawing& figureDrawing() { return figures; }
    [[nodiscard]] world::ChunkCoordinate renderDataOrigin() const { return origin; }

private:
    /// One record a depth strip of a parts item at its turn as `seen` has it, at scale 1.
    void pushItemStrips(uint32_t templateId, const ecs::Appearance& appearance, glm::vec2 position, float groundRadians, const ViewFrame& seen);

    std::vector<assets::EntitySprite> renderData;
    world::ChunkCoordinate            origin;
    ViewFrame                         view{world::WorldPoint(world::ChunkCoordinate{}, glm::dvec2(0.0))};
    float                             screenPixelsPerMeter = assets::kReferencePixelsPerMeter;
    glm::vec2                         visibleLow{std::numeric_limits<float>::lowest()};
    glm::vec2                         visibleHigh{std::numeric_limits<float>::max()};
    FigureDrawing                     figures;
    TemplateBoundsCache               spriteBoxes; // a still or cutout sprite's template bounds, read for each of its records

    std::vector<assets::GroundSpan> groundSpans; // this frame's item strips, pile sprites, and still sprites with no footprint

    // Per-frame backing store for animated entities' per-part transforms. A deque so push_back
    // keeps earlier entries' addresses stable (EntitySprite::partTransforms points in here).
    // Cleared at the top of each update.
    std::deque<std::vector<assets::PartTransform>> partTransformStore;
};

}  // namespace worldview
