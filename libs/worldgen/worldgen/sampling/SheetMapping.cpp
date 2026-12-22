#include "worldgen/sampling/SheetMapping.h"

#include <math/DeterministicMath.h>

#include <algorithm>
#include <cassert>
#include <cmath> // std::floor, std::abs and std::frexp only: exact on all platforms

namespace worldgen {

	namespace {

		constexpr double kPi = 3.14159265358979323846;
		constexpr double kDegToRad = kPi / 180.0;
		constexpr double kRadToDeg = 180.0 / kPi;
		constexpr double kLn2 = 0.69314718055994530942;
		constexpr double kSqrtHalf = 0.70710678118654752440;
		// atanh(sin(60 degrees)), written out so that no library call decides the world's layout (section 2.1).
		constexpr double kJoinLineStretch = 1.3169578969248166;
		// Short of a pole, where the cylinder runs to infinity; far past the join lines either way.
		constexpr double kLargestSine = 1.0 - 1e-12;

		double normalizeLonDeg(double lonDeg) {
			return lonDeg - 360.0 * std::floor((lonDeg + 180.0) / 360.0);
		}

	} // namespace

	double naturalLog(double x) {
		assert(x > 0.0 && std::isfinite(x));
		int	   exponent = 0;
		double mantissa = std::frexp(x, &exponent);
		if (mantissa < kSqrtHalf) {
			mantissa *= 2.0;
			--exponent;
		}
		// log(m) = 2 atanh(z), |z| under 0.172, so 21 odd terms are past a double's precision.
		const double z = (mantissa - 1.0) / (mantissa + 1.0);
		const double zSquared = z * z;
		double		 power = z;
		double		 sum = 0.0;
		for (int k = 1; k <= 41; k += 2) {
			sum += power / static_cast<double>(k);
			power *= zSquared;
		}
		return 2.0 * sum + static_cast<double>(exponent) * kLn2;
	}

	SheetMapping::SheetMapping(double planetRadiusMeters, double widthMeters)
		: width(widthMeters),
		  sheetScale(widthMeters / (2.0 * kPi * planetRadiusMeters)),
		  scaledRadius(planetRadiusMeters * sheetScale),
		  poleReach(scaledRadius * foundation::det_math::exp(static_cast<double>(rowsEachWay()) * kChunkMeters / scaledRadius)) {}

	SheetMapping SheetMapping::mainSheet(double planetRadiusMeters, double widthMeters) {
		assert(planetRadiusMeters > 0.0 && widthMeters > 0.0 && widthMeters == std::floor(widthMeters));
		return SheetMapping(planetRadiusMeters, widthMeters);
	}

	SheetMapping SheetMapping::onto(Sheet cap) const {
		SheetMapping mapping = *this;
		mapping.sheet = cap;
		return mapping;
	}

	LatLon SheetMapping::toLatLon(double xMeters, double yMeters) const {
		if (sheet != Sheet::Main) {
			const bool	 north = sheet == Sheet::NorthCap;
			const double fromPole = foundation::det_math::sqrt(xMeters * xMeters + yMeters * yMeters);
			const double degreesFromPole = 2.0 * foundation::det_math::atan2(fromPole, poleReach) * kRadToDeg;
			const double lonDeg = foundation::det_math::atan2(xMeters, north ? yMeters : -yMeters) * kRadToDeg;
			return {north ? 90.0 - degreesFromPole : degreesFromPole - 90.0, normalizeLonDeg(lonDeg)};
		}
		// asin(tanh(u)) is atan(sinh(u)), which atan2 holds closer than asin does near the poles. y runs south, so u is
		// -y / (R s).
		const double growth = foundation::det_math::exp(yMeters / scaledRadius);
		const double latDeg = foundation::det_math::atan2(0.5 * (1.0 / growth - growth), 1.0) * kRadToDeg;
		return {latDeg, normalizeLonDeg(xMeters * 360.0 / width)};
	}

	WorldPos2d SheetMapping::toSheet(LatLon latLon) const {
		if (sheet != Sheet::Main) {
			const bool	 north = sheet == Sheet::NorthCap;
			const double halfFromPole = 0.5 * (north ? 90.0 - latLon.latDeg : 90.0 + latLon.latDeg) * kDegToRad;
			// Short of the other pole, which is at no distance from this one.
			const double cosine = std::max(foundation::det_math::cos(halfFromPole), 1e-6);
			const double fromPole = poleReach * foundation::det_math::sin(halfFromPole) / cosine;
			const double lon = latLon.lonDeg * kDegToRad;
			const double towardZero = fromPole * foundation::det_math::cos(lon);
			return {fromPole * foundation::det_math::sin(lon), north ? towardZero : -towardZero};
		}
		double x = normalizeLonDeg(latLon.lonDeg) * width / 360.0;
		if (x < 0.0) {
			x += width;
		}
		if (x >= width) {
			x -= width;
		}
		const double sine = std::clamp(foundation::det_math::sin(latLon.latDeg * kDegToRad), -kLargestSine, kLargestSine);
		return {x, scaledRadius * 0.5 * naturalLog((1.0 - sine) / (1.0 + sine))};
	}

	Vec3d SheetMapping::toUnitVector(double xMeters, double yMeters) const {
		using foundation::det_math::cos;
		using foundation::det_math::sin;
		const LatLon latLon = toLatLon(xMeters, yMeters);
		const double lat = latLon.latDeg * kDegToRad;
		const double lon = latLon.lonDeg * kDegToRad;
		const double cosLat = cos(lat);
		return {cosLat * cos(lon), cosLat * sin(lon), sin(lat)};
	}

	double SheetMapping::localScale(double xMeters, double yMeters) const {
		if (sheet != Sheet::Main) {
			// 2 p / (1 + cos(a)) is p / cos^2(a / 2), and 1 / cos^2 is 1 + tan^2.
			const double tangentSquared = (xMeters * xMeters + yMeters * yMeters) / (poleReach * poleReach);
			return 0.5 * sheetScale * (poleReach / scaledRadius) * (1.0 + tangentSquared);
		}
		// s / cos(latitude), and on this cylinder 1 / cos(latitude) is cosh(y / (R s)).
		const double growth = foundation::det_math::exp(yMeters / scaledRadius);
		return sheetScale * 0.5 * (growth + 1.0 / growth);
	}

	double SheetMapping::localScaleAtSine(double sineOfLatitude) const {
		const double sine = std::clamp(sineOfLatitude, -kLargestSine, kLargestSine);
		const double mainSheet = sheetScale / foundation::det_math::sqrt((1.0 - sine) * (1.0 + sine));
		const double cap = sheetScale * (poleReach / scaledRadius) / (1.0 + std::abs(sine));
		// The two meet at the line, where the cylinder's scale climbs past the disc's.
		return std::min(mainSheet, cap);
	}

	std::int32_t SheetMapping::rowsEachWay() const {
		return static_cast<std::int32_t>(std::floor(scaledRadius * kJoinLineStretch / kChunkMeters));
	}

	double SheetMapping::wrapEast(double dxMeters) const {
		if (sheet != Sheet::Main) {
			return dxMeters;
		}
		return dxMeters - width * std::floor(dxMeters / width + 0.5);
	}

} // namespace worldgen
