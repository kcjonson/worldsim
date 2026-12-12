#pragma once

namespace worldgen {

// The one latitude and longitude type: a place on the planet, in degrees.
struct LatLon {
    double latDeg{};
    double lonDeg{};
};

} // namespace worldgen
