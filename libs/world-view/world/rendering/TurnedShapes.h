#pragma once

// A wall graph's and a floor group's plan shape as they stand on the screen when the view is turned: the wall and floor
// views cut strips, light faces, and drop steps by the shape's own axes, so what they are given is the shape turned to
// the screen's (world-coordinates.md 7). Every point is turned about the plan's zero, the origin
// with them, to the nearest millimetre: points that were one stay one, and the floorboards, laid from that zero, stay
// where they are on the ground. A shape's originPoint is the ground's and stays.

#include <construction/FloorShape.h>
#include <construction/WallShape.h>

#include <cstdint>

namespace worldview {

	/// `shape` turned by `turnQuanta` hundredths of a degree clockwise on the screen; itself at 0. Its hashes hold the turn.
	[[nodiscard]] construction::WallGraphShape turnedShape(const construction::WallGraphShape& shape, std::uint32_t turnQuanta);
	[[nodiscard]] construction::FloorGroup	   turnedShape(const construction::FloorGroup& shape, std::uint32_t turnQuanta);

} // namespace worldview
