#pragma once

#include "assets/placement/EntitySprite.h"
#include <ecs/ISystem.h>
#include <ecs/components/Appearance.h>
#include <world/chunk/ChunkCoordinate.h>

#include <deque>
#include <vector>

namespace worldview {

/// Collects renderable entities and produces PlacedEntity data for EntityRenderer.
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

    /// The render data's positions are metres from this chunk's corner, read from each entity's Location. The game sets
    /// it to the camera's chunk before the update, so the floats are small where the camera looks; the renderer shifts
    /// them into its frame by whole chunks.
    void setOrigin(world::ChunkCoordinate chunk) { origin = chunk; }
    [[nodiscard]] world::ChunkCoordinate renderDataOrigin() const { return origin; }

private:
    /// One record a depth strip of a parts item at its turn, at scale 1 and rotation 0 (the view is turned).
    void pushItemStrips(uint32_t templateId, const ecs::Appearance& appearance, glm::vec2 position, uint32_t turnQuanta);

    std::vector<assets::EntitySprite> renderData;
    world::ChunkCoordinate            origin;

    // Per-frame backing store for animated entities' per-part transforms. A deque so push_back
    // keeps earlier entries' addresses stable (EntitySprite::partTransforms points in here).
    // Cleared at the top of each update.
    std::deque<std::vector<assets::PartTransform>> partTransformStore;
};

}  // namespace worldview
