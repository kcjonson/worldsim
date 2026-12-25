#include "ViewFrame.h"

#include <array>
#include <cstddef>
#include <utility>

namespace worldview {

	StandingView::StandingView(const world::GroundTurn& ground, double radians)
		: turned(radians),
		  turnRadians(static_cast<float>(radians)) {
		const double laid = ground.laidFor(radians);
		laidQuanta = assets::turnQuantaFromRadians(static_cast<float>(laid));
		restRadians = static_cast<float>(world::turnPast(laid, radians));
	}

	ViewFrame::ViewFrame(world::WorldPoint origin, world::GroundTurn turns, const world::Footing& footing)
		: originPoint(origin),
		  ground(std::move(turns)),
		  originFromMiddle(ground.flat() ? glm::dvec2(0.0) : footing.meters(origin)),
		  whenFlat(ground, ground.view()) {}

	ViewFrame::ViewFrame(world::WorldPoint origin, world::GroundTurn ground)
		: ViewFrame(origin, ground, ground.footing(origin)) {}

	ViewFrame::ViewFrame(world::ChunkCoordinate chunk, world::GroundTurn ground)
		: ViewFrame(world::WorldPoint::fromCorner(chunk), ground, ground.footing(chunk)) {}

	StandingView ViewFrame::at(world::WorldPoint subject) const {
		if (ground.flat()) {
			StandingView there = whenFlat;
			there.frameMeters = ground.meters(originPoint, subject);
			return there;
		}
		const world::Footing footing = ground.footing(subject);
		StandingView		 there(ground, footing.turn);
		there.frameMeters = glm::vec2(footing.meters(subject) - originFromMiddle);
		return there;
	}

	ecs::CardinalDirection StandingView::facing(ecs::CardinalDirection onGround) const {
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
