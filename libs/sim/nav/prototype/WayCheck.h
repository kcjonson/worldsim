#pragma once

#include "KindMesh.h"

#include <globe/Place.h>

#include <vector>

namespace prototype {

	// Whether a way found on one version can still be walked on a later one: on ground its walker may use, touching nothing
	// solid, and with as much room as he needs or as it had. Another way may be shorter by now.
	bool isStillOpen(
		const std::vector<geometry::globe::Place>& waypoints,
		const geometry::globe::KindMesh&		   began,
		const geometry::globe::KindMesh&		   newest,
		bool									   keepsToDetailed
	);

} // namespace prototype
