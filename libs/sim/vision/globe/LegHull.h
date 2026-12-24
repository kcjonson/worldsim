#pragma once

#include <polygon/Polygon.h>

namespace vision::globe {

	// geometry::convexHull of two rings that are convex already, without sorting them again: a leg grows every tick. Corners lie
	// well under 2^31 mm apart.
	class HullJoiner {
	  public:
		// `out` may be `first`.
		void join(const geometry::Ring& first, const geometry::Ring& second, geometry::Ring& out);

	  private:
		geometry::Ring firstLower;
		geometry::Ring firstUpper;
		geometry::Ring secondLower;
		geometry::Ring secondUpper;
		geometry::Ring lower;
		geometry::Ring upper;
	};

} // namespace vision::globe
