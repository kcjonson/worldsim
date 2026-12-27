#pragma once

#include "Country.h"

namespace prototype {

	// Puts small pens on the country's open ground, one in about every 60 m: solid all round but for a slit too narrow for any
	// mover. No label tells a goal in one from any other, so a search for it reads all the ground there is. The recorded ground
	// has no such place of its own (none in 17,000 tried on the river country), and brush or a player's walls could make one.
	void addPens(Country& country);

} // namespace prototype
