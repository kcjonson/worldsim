#pragma once

// Binary planet file format ("WSPL"), version 5.
//
// Version history:
//   1 — initial format (quad-cell grid, 8-neighbor downhill index, tile count 10*n*n)
//   2 — Goldberg hex grid: tile count = 10*n*n + 2 (+ 2 pole tiles); downhill
//       indexes the 6-neighbor order from SphereGrid::neighbors() (range 0..5,
//       or 0xFF for sink). Version 1 files are rejected; no fallback path.
//   3 — WorldData adds crustAge (uint16, Myr) and orogenyAge (uint16, Myr);
//       WorldField bits 15/16 (CrustAge, OrogenyAge). Version 2 files are
//       rejected; caller auto-regenerates (existing path).
//   4 — WorldData adds iceThickness (uint16, m) and iceFlow (uint8, dir);
//       WorldField bits 17/18 (IceThickness, IceFlow). Version 3 files are
//       rejected; caller auto-regenerates (existing path).
//   5: PlanetParams adds axialTilt (after rotationRate); the orbital alignment
//      (seasonAngleAtPerihelionDegrees, noonLongitudeAtPerihelionDegrees) follows
//      seaLevelMeters. derive()'s astronomical unit moves to 1.495978707e11 m.
//      Version 4 files are rejected; caller auto-regenerates (existing path).
//
// All multi-byte values are little-endian. Every target platform is
// little-endian; this is asserted at compile time in PlanetIO.cpp.
// All fields are written individually (never as raw struct memcpy) so
// compiler-inserted struct padding can never reach disk.
//
// Layout (offsets in bytes, sequential):
//   magic                             char[4]   "WSPL"
//   formatVersion                     uint32    = 5
//   --- PlanetParams ---
//   starMass                          float64
//   starRadius                        float64
//   starTemperature                   float64
//   starAge                           float64
//   planetRadius                      float64
//   planetMass                        float64
//   rotationRate                      float64
//   axialTilt                         float64   (degrees, 0..180)
//   tectonicPlateCount                int32
//   waterAmount                       float64
//   atmosphereStrength                float64
//   planetAge                         float64
//   semiMajorAxis                     float64
//   eccentricity                      float64
//   seed                              uint64
//   gridSubdivision                   uint32    (n; tile count = 10*n*n + 2)
//   --- scalars ---
//   seaLevelMeters                    float32
//   seasonAngleAtPerihelionDegrees    float64   (OrbitalAlignment, degrees, [0, 360))
//   noonLongitudeAtPerihelionDegrees  float64   (OrbitalAlignment, degrees, [0, 360))
//   validFields                       uint32    (WorldField bits)
//   worldHash                         uint64    (FNV-1a over valid arrays, see below)
//   --- WorldSummary ---
//   landFraction                      float32
//   meanTemperatureC                  float32
//   riverTileCount                    uint32
//   habitability                      float32
//   biomeHistogramCount               uint32    (= Biome::Count; mismatch rejects the file)
//   biomeHistogram                    uint32 x biomeHistogramCount
//   --- plates ---
//   plateCount                        uint32
//   per plate:
//     eulerPole.x/y/z                 float64 x 3
//     angularSpeed                    float32
//     isContinental                   uint8     (0 or 1)
//   --- WorldData ---
//   tileCount                         uint32    (must equal 10 * gridSubdivision^2 + 2)
//   per WorldField, ascending bit order, ONLY if its validFields bit is set:
//     contiguous array of tileCount elements (element types from WorldData.h:
//     elevation f32, temperatureMean i16, temperatureRange i16,
//     precipitation u16, windDir u8, windSpeed u8, plateId u8,
//     boundaryType u8, boundaryDistance u16, biome u8, flags u8,
//     waterDepth u16, flowAccum f32, downhill u8, snowCover u8,
//     crustAge u16, orogenyAge u16, iceThickness u16, iceFlow u8)
//
// Not serialized, rebuilt on load:
//   DerivedPlanetValues  — recomputed via derive(params)
//   PlanetOrbit          — recomputed via derivePlanetOrbit(params, derived, orbitalAlignment)
//   SphereGrid           — reconstructed from gridSubdivision
//
// Integrity: readPlanet recomputes the FNV-1a hash over the loaded valid
// arrays (same field order and algorithm as PlanetGenerator's worldHash)
// and rejects the file if it differs from the stored worldHash.

#include "worldgen/data/GeneratedWorld.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <stop_token>
#include <string>

namespace worldgen {

// Serialize a generated world to a binary planet file.
// Writes to a temp file in the same directory, then renames over the target,
// so a crash mid-write never leaves a truncated file at `path`.
// Returns false (with LOG_ERROR) on any I/O failure.
bool savePlanet(const GeneratedWorld& world, const std::filesystem::path& path);

struct PlanetRead {
	std::shared_ptr<const GeneratedWorld> world;
	// Why there is no world, naming the file, for the player to read. Empty when the read was stopped.
	std::string problem;
};

// Read a planet file written by savePlanet. The problem is a missing file, bad magic, unsupported version,
// params that fail PlanetParams::validate(), structural mismatch, truncation, hash mismatch, or
// fields that need more memory than is free. A stop is answered within a few milliseconds of reading, plus giving
// the memory back. onProgress has the share of the file read and checked, 0 to 1, on the calling thread.
PlanetRead readPlanet(
	const std::filesystem::path& path, const std::stop_token& stop = {}, const std::function<void(float)>& onProgress = {}
);

// readPlanet to its end, the problem logged. Returns nullptr when there is one.
std::shared_ptr<const GeneratedWorld> loadPlanet(const std::filesystem::path& path);

} // namespace worldgen
