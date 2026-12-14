#pragma once

#include "../ISystem.h"

#include <core/Vec2i64.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <vector>

namespace construction {
	class ConstructionWorld;
}

namespace ecs {

/// Processes entities with MovementTarget to set their velocity.
/// Priority: 100 (runs before PhysicsSystem)
class MovementSystem : public ISystem {
public:
    void update(float deltaTime) override;

    /// A mover this close to its target has arrived.
    static constexpr float kArrivalMeters = 0.1F;

    [[nodiscard]] int priority() const override { return 100; }
    [[nodiscard]] const char* name() const override { return "Movement"; }

    /// Built foundations scale the speed of a mover whose centre stands on one by their material's speed
    /// modifier. Without a construction world every mover walks at his own speed.
    void setConstructionWorld(const construction::ConstructionWorld* world);

    /// The speed scale of the built floor at `position`, 1 off every built floor. Read from the floors as the
    /// last update saw them.
    [[nodiscard]] float floorSpeedScale(glm::vec2 position) const;

private:
    struct BuiltFloor {
        geometry::Vec2i64              lowCorner;
        geometry::Vec2i64              highCorner;
        std::vector<geometry::Vec2i64> ring;
        float                          speedModifier = 1.0F;
    };

    void refreshFloors();

    const construction::ConstructionWorld* constructionWorld = nullptr;
    std::uint64_t                          floorsVersion = 0;
    bool                                   floorsRead = false;
    std::vector<BuiltFloor>                builtFloors;
};

}  // namespace ecs
