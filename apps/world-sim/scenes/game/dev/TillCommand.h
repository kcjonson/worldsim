#pragma once

// /api/dev/till: works part of a field at once, as colonists would strip by strip.

#include <cstddef>

namespace fields {
	struct Field;
	struct StripSize;
	class WorkedGround;
}

namespace world_sim {

	struct Tilled {
		double		squareMeters = 0.0;
		std::size_t corners = 0; // of all that is Tilled in the field's rows, which grow with every seam left in it
	};

	/// Works the field's open strips by their keys' order until so much is done, the last one from its low end to partway.
	Tilled till(const fields::Field& field, fields::WorkedGround& worked, const fields::StripSize& strips, double squareMeters);

} // namespace world_sim
