#pragma once

#include "../EntityID.h"
#include "../ISystem.h"

#include <world/Surface.h>
#include <world/coordinates/WorldPoint.h>

namespace construction {
	class ConstructionWorld;
}

namespace world::globe {
class GroundKeeper;
}

namespace ecs {

class NavigationSystem;
struct Location;
struct MovementTarget;
struct NavPath;

/// Processes entities with MovementTarget to set their velocity. One pushed off the stand point he uses an item from steps
/// back to it and works on meanwhile.
/// Priority: 100 (runs before PhysicsSystem)
class MovementSystem : public ISystem {
public:
    void update(float deltaTime) override;

    /// A mover this close to its target has arrived.
    static constexpr float kArrivalMeters = 0.1F;

    [[nodiscard]] int priority() const override { return 100; }
    [[nodiscard]] const char* name() const override { return "Movement"; }

    /// The construction world answers the built floor under a mover, the terrain the ground where there is none.
    /// Without either, every mover walks at his own speed.
    void setConstructionWorld(const construction::ConstructionWorld* world) { constructionWorld = world; }
    void setGround(const world::globe::GroundKeeper* chunkGround, const world::SurfaceSpeedModifiers& land, float wading) {
        ground = chunkGround;
        landModifiers = land;
        wadingModifier = wading;
    }

    /// The speed scale of the ground at `position`: a built floor's modifier where one is, whatever is under it,
    /// else the terrain's.
    [[nodiscard]] float groundSpeedScale(world::WorldPoint position) const;

private:
    /// Called for a mover told to walk kStallLooks metres who has not left the spot he is on. He learns the built walls he
    /// is against, as sight teaches them, and the AI asks for his route again for that. Knowing them all, he stands and
    /// his route is asked for again once; held on the same spot again, it is answered as no known way,
    /// which is held against the target only when no other mover is what he is against.
    void stall(EntityID entity, const Location& location, MovementTarget& target, NavPath& route, NavigationSystem* nav);

    const construction::ConstructionWorld* constructionWorld = nullptr;
    const world::globe::GroundKeeper*      ground = nullptr;
    world::SurfaceSpeedModifiers           landModifiers{};
    float                                  wadingModifier = 1.0F;
};

}  // namespace ecs
