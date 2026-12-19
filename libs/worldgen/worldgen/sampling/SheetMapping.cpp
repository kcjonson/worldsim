#include "worldgen/sampling/SheetMapping.h"

#include <math/DeterministicMath.h>

#include <algorithm>
#include <cassert>
#include <cmath> // std::floor and std::frexp only: exact on all platforms

namespace worldgen {

	namespace {

		constexpr double kPi = 3.14159265358979323846;
		constexpr double kDegToRad = kPi / 180.0;
		constexpr double kRadToDeg = 180.0 / kPi;
		constexpr double kLn2 = 0.69314718055994530942;
		constexpr double kSqrtHalf = 0.70710678118654752440;
		// atanh(sin(60 degrees)), written out so that no library call decides the world's layout (section 2.1).
		constexpr double kJoinLineStretch = 1.3169578969248166;
		constexpr double kChunkMeters = 512.0;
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
		// log(m) = 2 atanh(z), |z| under 0.172, so twenty odd terms are past a double's precision.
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

	SheetMapping::SheetMapping(std::optional<SphericalProjection> landingProjection, double planetRadiusMeters, double widthMeters)
		: landing(landingProjection),
		  width(widthMeters),
		  sheetScale(widthMeters > 0.0 ? widthMeters / (2.0 * kPi * planetRadiusMeters) : 0.0),
		  scaledRadius(planetRadiusMeters * sheetScale) {}

	SheetMapping SheetMapping::landingLaid(double planetRadiusMeters, double landingLatDeg, double landingLonDeg) {
		return SheetMapping(SphericalProjection(planetRadiusMeters, landingLatDeg, landingLonDeg), planetRadiusMeters, 0.0);
	}

	SheetMapping SheetMapping::mainSheet(double planetRadiusMeters, double widthMeters) {
		assert(planetRadiusMeters > 0.0 && widthMeters > 0.0 && widthMeters == std::floor(widthMeters));
		return SheetMapping(std::nullopt, planetRadiusMeters, widthMeters);
	}

	LatLon SheetMapping::toLatLon(double xMeters, double yMeters) const {
		if (landing) {
			return landing->worldToLatLon(xMeters, yMeters);
		}
		// asin(tanh(u)) is atan(sinh(u)), which atan2 holds closer than asin does near the poles.
		const double rise = foundation::det_math::exp(yMeters / scaledRadius);
		const double latDeg = foundation::det_math::atan2(0.5 * (rise - 1.0 / rise), 1.0) * kRadToDeg;
		return {latDeg, normalizeLonDeg(xMeters * 360.0 / width)};
	}

	WorldPos2d SheetMapping::toSheet(LatLon latLon) const {
		if (landing) {
			return landing->latLonToWorld(latLon);
		}
		double x = normalizeLonDeg(latLon.lonDeg) * width / 360.0;
		if (x < 0.0) {
			x += width;
		}
		if (x >= width) {
			x -= width;
		}
		const double sine = std::clamp(foundation::det_math::sin(latLon.latDeg * kDegToRad), -kLargestSine, kLargestSine);
		return {x, scaledRadius * 0.5 * naturalLog((1.0 + sine) / (1.0 - sine))};
	}

	Vec3d SheetMapping::toUnitVector(double xMeters, double yMeters) const {
		if (landing) {
			return landing->worldToUnitVector(xMeters, yMeters);
		}
		using foundation::det_math::cos;
		using foundation::det_math::sin;
		const LatLon latLon = toLatLon(xMeters, yMeters);
		const double lat = latLon.latDeg * kDegToRad;
		const double lon = latLon.lonDeg * kDegToRad;
		const double cosLat = cos(lat);
		return {cosLat * cos(lon), cosLat * sin(lon), sin(lat)};
	}

	double SheetMapping::localScale(double yMeters) const {
		if (landing) {
			return 1.0;
		}
		// s / cos(latitude), and on this cylinder 1 / cos(latitude) is cosh(y / (R s)).
		const double rise = foundation::det_math::exp(yMeters / scaledRadius);
		return sheetScale * 0.5 * (rise + 1.0 / rise);
	}

	std::int32_t SheetMapping::rowsEachWay() const {
		assert(wraps());
		return static_cast<std::int32_t>(std::floor(scaledRadius * kJoinLineStretch / kChunkMeters));
	}

	double SheetMapping::wrapEast(double dxMeters) const {
		if (!wraps()) {
			return dxMeters;
		}
		return dxMeters - width * std::floor(dxMeters / width + 0.5);
	}

} // namespace worldgen
