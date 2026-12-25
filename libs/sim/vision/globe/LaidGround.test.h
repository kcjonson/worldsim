#pragma once

#include <core/Vec2i64.h>
#include <globe/Frame.h>
#include <globe/Place.h>
#include <polygon/Polygon.h>
#include <visibility/Visibility.h>

#include <algorithm>
#include <iterator>
#include <ostream>
#include <span>
#include <vector>

// Flat scenes laid on a planet, so that the round sight is asked what the flat one is.

namespace vision::globe::testing {

	struct Spot {
		const char*	 name;
		std::int64_t planetRadius;
		double		 latitude;
		double		 longitude;

		friend std::ostream& operator<<(std::ostream& out, const Spot& spot) { return out << spot.name; }
	};

	inline constexpr std::int64_t kSmallPlanet = 637'100'000;

	// On an edge of the cube, up north, as near a pole as anyone builds, and over the pole itself.
	inline constexpr Spot kSpots[] = {
		{"Equator", kSmallPlanet, 0.0, 45.0},
		{"Sixty", 6'371'000'000, 60.0, 40.0},
		{"ByThePole", kSmallPlanet, 85.4136, -100.0},
		{"OverThePole", kSmallPlanet, 90.0, 0.0},
	};

	// Ground laid at a spot, flat round it in millimetres.
	struct LaidGround {
		geometry::globe::Planet planet;
		geometry::globe::Frame	frame;

		explicit LaidGround(const Spot& spot)
			: planet(spot.planetRadius),
			  frame(planet, geometry::globe::placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude)) {}

		geometry::globe::Place at(const geometry::Vec2i64& point) const { return frame.toPlace(point); }

		geometry::globe::Frame eyeAt(const geometry::Vec2i64& point) const { return {planet, at(point)}; }

		std::vector<geometry::globe::Place> places(std::span<const geometry::Vec2i64> points) const {
			std::vector<geometry::globe::Place> out;
			std::ranges::transform(points, std::back_inserter(out), [&](const geometry::Vec2i64& point) { return at(point); });
			return out;
		}

		geometry::Ring ringFrom(const geometry::globe::Frame& eye, std::span<const geometry::Vec2i64> ring) const {
			geometry::Ring out;
			std::ranges::transform(ring, std::back_inserter(out), [&](const geometry::Vec2i64& point) {
				return eye.toMillimeters(at(point));
			});
			return out;
		}

		std::vector<geometry::OccluderSegment>
		edgesFrom(const geometry::globe::Frame& eye, std::span<const geometry::OccluderSegment> edges) const {
			std::vector<geometry::OccluderSegment> out;
			std::ranges::transform(edges, std::back_inserter(out), [&](const geometry::OccluderSegment& edge) {
				return geometry::OccluderSegment{eye.toMillimeters(at(edge.a)), eye.toMillimeters(at(edge.b))};
			});
			return out;
		}

		geometry::Vec2i64 backFrom(const geometry::globe::Frame& eye, const geometry::Vec2i64& point) const {
			return frame.toMillimeters(eye.toPlace(point));
		}
	};

} // namespace vision::globe::testing
