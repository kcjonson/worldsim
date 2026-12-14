#pragma once

#include "../ISystem.h"

#include <glm/vec2.hpp>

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
    void setConstructionWorld(const construction::ConstructionWorld* world) { constructionWorld = world; }

    /// The speed scale of the built floor at `position`, 1 off every built floor.
    [[nodiscard]] float floorSpeedScale(glm::vec2 position) const;

private:
    const construction::ConstructionWorld* constructionWorld = nullptr;
};

}  // namespace ecs
