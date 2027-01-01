#pragma once

// A look for which of many places somebody has a way to, taken a few steps at a time over as many updates as it needs.

#include "../EntityID.h"

#include <nav/PathQuery.h>
#include <world/coordinates/WorldPoint.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace ecs {

	class NavigationSystem;

	/// Which places `mover` has no way to from `from`, neither to the place nor to a spot standPointsBeside finds for it: as
	/// NavigationSystem::requestRoute would find. One list of places after another is looked for, and the walk over his own
	/// ground is kept from each to the next.
	///
	/// What it tells is never put together from two states of the ground, the walls, or the doors. When one of those changes
	/// where his side of the walk has read it, all of it is begun again; where only the places' side has, or what is beside a
	/// place may be another, the places are. So once it is done, it is what one whole walk would tell in the last state.
	class WayLook {
	  public:
		WayLook(const NavigationSystem& navigation, world::WorldPoint from, float agentRadiusMeters, EntityID mover);
		~WayLook();
		WayLook(WayLook&& other) noexcept;
		WayLook& operator=(WayLook&& other) noexcept;
		WayLook(const WayLook&) = delete;
		WayLook& operator=(const WayLook&) = delete;

		/// In place of the places asked about so far.
		void lookFor(std::vector<world::WorldPoint> places);

		enum class Progress : std::uint8_t {
			Looking,
			Done,
			NowhereToStand, // at `from`, which tells nothing of the places
			OnOtherGround,	// he has no way to `stand` from `from`, so what was found is not true of him there
		};
		/// Goes on for at most `steps` steps, which those taken come off. `belief` must be what it was each time before, and
		/// `stand` is where he is now.
		Progress goOn(const geometry::nav::BeliefFilter& belief, world::WorldPoint stand, std::size_t& steps);

		/// Whether any of it had to begin again since this was last asked.
		[[nodiscard]] bool takeBegunAgain();

		/// Of the places asked about so far, in their order.
		[[nodiscard]] std::span<const world::WorldPoint> noWayTo() const;
		[[nodiscard]] std::size_t						 placesAsked() const;
		[[nodiscard]] std::size_t						 stepsFromStart() const;

	  private:
		struct Impl;
		std::unique_ptr<Impl> impl;
	};

} // namespace ecs
