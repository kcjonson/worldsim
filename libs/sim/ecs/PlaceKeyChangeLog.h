#pragma once

#include "PlaceKey.h"

#include <world/ChangeLog.h>

namespace ecs {

	/// The changes to a set of place keys, the last 1024 named once kept: a colonist's memory and route verdicts.
	using PlaceKeyChangeLog = world::ChangeLog<PlaceKey, 1024>;

} // namespace ecs
