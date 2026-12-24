#include "ViewFrame.h"

#include <array>
#include <cstddef>
#include <utility>

namespace worldview {

	ViewFrame::ViewFrame(world::WorldPoint origin, world::GroundTurn ground)
		: originPoint(origin),
		  ground(std::move(ground)) {
		face(this->ground.at(origin));
	}

	ViewFrame ViewFrame::at(world::WorldPoint subject) const {
		ViewFrame there(*this);
		if (const double radians = ground.at(subject); static_cast<float>(radians) != turnRadians) {
			there.face(radians);
		}
		return there;
	}

	void ViewFrame::face(double radians) {
		const double laid = ground.laidFor(radians);
		turned = world::ViewTurn(radians);
		turnRadians = static_cast<float>(radians);
		laidQuanta = assets::turnQuantaFromRadians(static_cast<float>(laid));
		restRadians = static_cast<float>(world::turnPast(laid, radians));
	}

	ecs::CardinalDirection ViewFrame::facing(ecs::CardinalDirection onGround) const {
		using enum ecs::CardinalDirection;
		constexpr std::array<ecs::CardinalDirection, 4> kClockwise{Up, Right, Down, Left};
		constexpr uint32_t								kQuarter = assets::kTurnQuantaPerTurn / 4;
		const size_t									quarters = (assets::turnQuantaFromRadians(turnRadians) + kQuarter / 2) / kQuarter;
		size_t											side = 0;
		while (kClockwise[side] != onGround) {
			++side;
		}
		return kClockwise[(side + quarters) % kClockwise.size()];
	}

} // namespace worldview
