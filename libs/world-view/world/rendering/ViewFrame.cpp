#include "ViewFrame.h"

#include <array>
#include <cstddef>

namespace worldview {

	ViewFrame::ViewFrame(world::WorldPoint origin, double drawnTurn)
		: originPoint(origin),
		  turned(drawnTurn),
		  turnRadians(static_cast<float>(drawnTurn)),
		  turnQuanta(assets::turnQuantaFromRadians(static_cast<float>(drawnTurn))) {}

	ecs::CardinalDirection ViewFrame::facing(ecs::CardinalDirection onGround) const {
		using enum ecs::CardinalDirection;
		constexpr std::array<ecs::CardinalDirection, 4> kClockwise{Up, Right, Down, Left};
		constexpr uint32_t								kQuarter = assets::kTurnQuantaPerTurn / 4;
		const size_t									quarters = (turnQuanta + kQuarter / 2) / kQuarter;
		size_t											side = 0;
		while (kClockwise[side] != onGround) {
			++side;
		}
		return kClockwise[(side + quarters) % kClockwise.size()];
	}

} // namespace worldview
