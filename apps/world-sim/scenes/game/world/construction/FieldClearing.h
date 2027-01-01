#pragma once

// What a field has to clear, in the player's words, for the strip while one is drawn and the panel of one placed.

#include <ecs/systems/RegionClearing.h>
#include <world/coordinates/WorldPoint.h>

#include <chrono>
#include <functional>
#include <optional>
#include <string>

namespace world_sim {

	/// "12 berry bushes, 3 trees, 2 loose items". Empty with nothing left.
	[[nodiscard]] std::string leftText(const ecs::FieldLeft& left);

	/// A look over the ground in an outline (ConstructionSystem::wouldClear), kept for the frames that ask again: `look` is
	/// called when the outline changes, and once a second, since what lies there changes too. An outline still `held`, which
	/// changes with every move of the brush, is looked over a few times a second and once more when it stops.
	class KeptLook {
	  public:
		const ecs::FieldLeft& over(
			const world::PointRing&				   outline,
			bool								   held,
			std::chrono::steady_clock::time_point  now,
			const std::function<ecs::FieldLeft()>& look
		);

	  private:
		struct Taken {
			world::PointRing					  outline;
			std::chrono::steady_clock::time_point at;
			ecs::FieldLeft						  left;
		};
		std::optional<Taken> last;
	};

} // namespace world_sim
