#pragma once

// Every physical constant worldgen uses, shared by derive() and the orbit code.
// docs/technical/planet-orbit-and-rotation.md#constants lists the sources.

namespace worldgen {

inline constexpr double kSunGravitationalParameter   = 1.32712440018e20; // m^3/s^2, IAU 2015
inline constexpr double kEarthGravitationalParameter = 3.986004418e14;   // m^3/s^2, IERS 2010
inline constexpr double kGravitationalConstant       = 6.67430e-11;      // m^3 kg^-1 s^-2, CODATA 2018
inline constexpr double kAstronomicalUnitMeters      = 1.495978707e11;   // m, IAU 2012, exact
inline constexpr double kSunRadiusMeters             = 6.957e8;          // m, IAU 2015 nominal; starRadius unit
inline constexpr double kSunLuminosityWatts          = 3.828e26;         // W, IAU 2015 nominal
inline constexpr double kEarthRadiusMeters           = 6.371e6;          // m, mean; planetRadius unit
inline constexpr double kSecondsPerEarthDay          = 86400.0;          // rotationRate unit
inline constexpr double kSecondsPerYear              = 31557600.0;       // Julian year; planetAge and starAge unit

// Tidal despinning (docs/technical/planet-orbit-and-rotation.md#4-tidal-despinning).
// Every planet takes these, whatever its size.
inline constexpr double kTidalLoveNumber       = 0.30;   // Earth's k2, IERS 2010
inline constexpr double kTidalQualityFactor    = 100.0;  // Gladman et al. 1996
inline constexpr double kMomentOfInertiaFactor = 0.3308; // Earth's, Williams 1994

// derive()'s own, outside the orbit spec's table.
inline constexpr double kSunTemperatureKelvin    = 5778.0;  // starTemperature reference for luminosity
inline constexpr double kEarthSurfaceGravity     = 9.81;    // m/s^2
inline constexpr double kStefanBoltzmannConstant = 5.67e-8; // W m^-2 K^-4

} // namespace worldgen
