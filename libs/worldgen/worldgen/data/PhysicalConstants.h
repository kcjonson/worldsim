#pragma once

// Every physical constant worldgen uses, shared by derive() and the orbit code.
// docs/technical/planet-orbit-and-rotation.md#constants lists the sources.

namespace worldgen {

inline constexpr double kAstronomicalUnitMeters = 1.495978707e11; // m, IAU 2012, exact
inline constexpr double kSunRadiusMeters        = 6.957e8;        // m, IAU 2015 nominal; starRadius unit
inline constexpr double kSunLuminosityWatts     = 3.828e26;       // W, IAU 2015 nominal
inline constexpr double kEarthRadiusMeters      = 6.371e6;        // m, mean; planetRadius unit
inline constexpr double kSecondsPerEarthDay     = 86400.0;        // rotationRate unit
inline constexpr double kSecondsPerYear         = 31557600.0;     // Julian year; planetAge and starAge unit

// derive()'s own, outside the orbit spec's table.
inline constexpr double kSunTemperatureKelvin    = 5778.0;  // starTemperature reference for luminosity
inline constexpr double kEarthSurfaceGravity     = 9.81;    // m/s^2
inline constexpr double kStefanBoltzmannConstant = 5.67e-8; // W m^-2 K^-4

} // namespace worldgen
