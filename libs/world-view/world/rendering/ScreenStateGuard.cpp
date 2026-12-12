#include "world/rendering/ScreenStateGuard.h"

#include <cedar/primitives/Primitives.h>

namespace worldview {

	ScreenStateGuard::ScreenStateGuard(cedar::CoordinateSystem* restore)
		: coordinateSystem(restore) {
		cedar::Primitives::getViewport(width, height);
	}

	ScreenStateGuard::~ScreenStateGuard() {
		cedar::Primitives::setCoordinateSystem(coordinateSystem);
		cedar::Primitives::setViewport(width, height);
	}

} // namespace worldview
