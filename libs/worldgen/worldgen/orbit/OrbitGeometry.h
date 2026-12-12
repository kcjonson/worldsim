#pragma once

// The pieces the orbit sources share: angle reduction, Kepler's equation, the sun's geometry at an
// orbit cycle count, the sunrise half-angle and the arc average. Defined in SunPosition.cpp.

#include "worldgen/orbit/PlanetOrbit.h"
#include "worldgen/orbit/SunPosition.h"

#include <vector>

namespace worldgen::orbit_geometry {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kTwoPi = 2.0 * kPi;
inline constexpr double kHalfPi = 0.5 * kPi;
inline constexpr double kRadiansPerDegree = kPi / 180.0;

double wrap(double angle);         // into (-pi, pi]
double wrapPositive(double angle); // into [0, 2 pi)
double frac(double value);         // into [0, 1)
double sign(double value);         // +1 at 0
double arcCosine(double value);    // atan2(sqrt((1 - x)(1 + x)), x), clamped to [-1, 1]

// The eccentric anomaly for a mean anomaly in (-pi, pi]: Danby's start, then 8 Newton steps.
double solveKepler(double meanAnomaly, double eccentricity);

// +1 when the actual tilt is at most 90 degrees, -1 above.
double spinSign(const PlanetOrbit& orbit);

double orbitCyclesAt(const PlanetOrbit& orbit, PlanetTime time);

// Everything about the sun that is the same over the whole planet at one instant.
struct SunGeometry {
    double orbitFraction{};
    double seasonAngle{};
    double distanceRatio{};
    double sinDeclination{};
    double cosDeclination{};
    double declination{};
    double flux{};
    double noonLongitude{};
    double equationOfTime{};
    double sinThreshold{}; // sine of the disk-top threshold elevation, -starRadius / distance
};

SunGeometry sunGeometryAt(const PlanetOrbit& orbit, double orbitCycles);

// The sunrise half-angle of hour angle for a threshold elevation (section 6): 0 for polar night,
// pi for polar day.
double sunriseHourAngle(double sinLatitude, double cosLatitude, double sinDeclination,
                        double cosDeclination, double sinThreshold);

// The mean of max(0, sunHeight + sunSwing cos(hourAngle)) over the hour angles within halfWidth of
// centre, given the daylight half-angle (section 9).
double arcAverage(double sunHeight, double sunSwing, double centre, double halfWidth, double daylight);

// The half-width of the hour angles the season window sweeps: pi * min(1, |solarDaysPerOrbit| / 12).
double seasonArcHalfWidth(const PlanetOrbit& orbit);

double seasonSignalAt(const SunGeometry& geometry, double sinLatitude, double cosLatitude,
                      double hourAngle, double halfWidth);

// Every event of the kind within the window, as seconds after from.secondsSinceStart, in time order.
std::vector<double> sunEventsInWindow(const PlanetOrbit& orbit, PlanetTime from, double windowSeconds,
                                      LatLon place, SunEventKind kind);

} // namespace worldgen::orbit_geometry
