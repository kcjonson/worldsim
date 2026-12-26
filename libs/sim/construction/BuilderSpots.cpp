#include "BuilderSpots.h"

#include "StructureFrame.h"

#include <core/Vec2d.h>
#include <core/Vec2i64.h>
#include <predicates/Predicates.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace construction {

	namespace {

		// Float config values land a hair off their decimal (0.7F is 0.69999998), so a product that
		// should be a whole number of spots is lifted past the floor's edge before it is taken.
		constexpr double kWholeSpotTolerance = 1e-6;

		geometry::Vec2d toDouble(const geometry::Vec2i64& point) {
			return {static_cast<double>(point.x), static_cast<double>(point.y)};
		}

		double crossProduct(const geometry::Vec2d& first, const geometry::Vec2d& second) {
			return first.x * second.y - first.y * second.x;
		}

		// The ring's coordinates are whole millimetres, so a spot nearer a vertex than one of them is at
		// that vertex: it insets along the corner's bisector rather than along one edge's normal, which
		// would run along the other edge.
		constexpr double kVertexToleranceMm = 1.0;

		/// One ring of a footprint, with what its spots are laid by.
		struct SpottedRing {
			const geometry::Ring* corners = nullptr;
			std::vector<double>	  edgeLengths;
			double				  perimeterMm = 0.0;
			double				  interiorSide = 1.0; // 1 with the footprint to the left of its edges, -1 to the right
			int					  spots = 0;
		};

		/// The rings of a footprint with `count` spots shared out among them. Each goes where it leaves the widest
		/// spacing, so no two on one ring are nearer than they have to be.
		std::vector<SpottedRing> spottedRings(const geometry::RegionRings& footprint, int count) {
			std::vector<SpottedRing> rings;
			rings.reserve(footprint.size());
			for (const geometry::Ring& corners : footprint) {
				SpottedRing& ring = rings.emplace_back();
				ring.corners = &corners;
				ring.edgeLengths.resize(corners.size());
				for (std::size_t index = 0; index < corners.size(); ++index) {
					ring.edgeLengths[index] = geometry::length(toDouble(corners[(index + 1) % corners.size()]) - toDouble(corners[index]));
					ring.perimeterMm += ring.edgeLengths[index];
				}
				const bool clockwise = geometry::windingOrder(corners) == geometry::Winding::Clockwise;
				const bool hole = rings.size() > 1;
				ring.interiorSide = clockwise == hole ? 1.0 : -1.0;
			}
			for (int spot = 0; spot < count; ++spot) {
				const auto spacing = [](const SpottedRing& ring) {
					return ring.perimeterMm / static_cast<double>(ring.spots + 1);
				};
				++std::ranges::max_element(rings, {}, spacing)->spots;
			}
			return rings;
		}

		/// The unit normal of `edge` pointing into the footprint, zero for an edge of no length.
		geometry::Vec2d inwardNormal(const SpottedRing& ring, std::size_t edge) {
			if (ring.edgeLengths[edge] == 0.0) {
				return {0.0, 0.0};
			}
			const geometry::Ring& corners = *ring.corners;
			const geometry::Vec2d edgeVector = toDouble(corners[(edge + 1) % corners.size()]) - toDouble(corners[edge]);
			return geometry::Vec2d{-edgeVector.y, edgeVector.x} * (ring.interiorSide / ring.edgeLengths[edge]);
		}

		/// True when the inset from `onRing`, on `fromRing`, to `inset` stays in the footprint: it ends strictly
		/// inside and passes through no edge but the one or two it leaves from.
		bool insetStaysInside(
			const geometry::RegionRings& footprint,
			const geometry::Ring*		 fromRing,
			std::size_t					 fromEdge,
			std::size_t					 otherFromEdge,
			const geometry::Vec2d&		 onRing,
			const geometry::Vec2d&		 inset
		) {
			const geometry::Vec2i64 insetMm{
				geometry::roundHalfUp(inset.x), geometry::roundHalfUp(inset.y)
			};
			if (geometry::pointInRegion(insetMm, footprint) != geometry::PointInPolygon::Inside) {
				return false;
			}
			// Parameters along the probe within this of its start are an edge it leaves from (or the
			// neighbour sharing a vertex it sits on); within this of its end, the probe only touches.
			constexpr double	  kProbeTolerance = 1e-9;
			const geometry::Vec2d probe = inset - onRing;
			for (const geometry::Ring& ring : footprint) {
				const std::size_t vertexCount = ring.size();
				for (std::size_t edge = 0; edge < vertexCount; ++edge) {
					if (&ring == fromRing && (edge == fromEdge || edge == otherFromEdge)) {
						continue;
					}
					const geometry::Vec2d edgeStart = toDouble(ring[edge]);
					const geometry::Vec2d edgeVector = toDouble(ring[(edge + 1) % vertexCount]) - edgeStart;
					const double		  denominator = crossProduct(probe, edgeVector);
					if (denominator == 0.0) {
						continue;
					}
					const geometry::Vec2d startOffset = edgeStart - onRing;
					const double		  alongProbe = crossProduct(startOffset, edgeVector) / denominator;
					const double		  alongEdge = crossProduct(startOffset, probe) / denominator;
					if (alongProbe > kProbeTolerance && alongProbe < 1.0 - kProbeTolerance && alongEdge >= 0.0 && alongEdge <= 1.0) {
						return false;
					}
				}
			}
			return true;
		}

		// How far apart the places tried for a spot along its share of a ring are, of the least spacing.
		constexpr double kShareStep = 0.25;

		/// Where a spot `arc` along `ring` from its first vertex stands, in metres: `insetMm` in from it, or on it where
		/// that is not inside.
		glm::vec2 placeAlong(const geometry::RegionRings& footprint, const SpottedRing& ring, double arc, double insetMm) {
			const geometry::Ring&	   corners = *ring.corners;
			const std::vector<double>& edgeLengths = ring.edgeLengths;
			const std::size_t		   vertexCount = corners.size();
			std::size_t				   edge = 0;
			double					   edgeStartArc = 0.0;
			while (edge + 1 < vertexCount && (edgeLengths[edge] == 0.0 || arc >= edgeStartArc + edgeLengths[edge])) {
				edgeStartArc += edgeLengths[edge];
				++edge;
			}
			const geometry::Vec2d edgeStart = toDouble(corners[edge]);
			const geometry::Vec2d edgeVector = toDouble(corners[(edge + 1) % vertexCount]) - edgeStart;
			const double		  along = edgeLengths[edge] == 0.0 ? 0.0 : std::clamp((arc - edgeStartArc) / edgeLengths[edge], 0.0, 1.0);
			const geometry::Vec2d onRing = edgeStart + edgeVector * along;

			// A spot at a vertex leaves along the sum of its two edges' inward normals, which bisects the
			// interior angle whether the corner is convex or reflex, and is the shared normal at a vertex
			// the ring runs straight through.
			std::size_t fromEdge = edge;
			std::size_t otherFromEdge = edge;
			if (along * edgeLengths[edge] <= kVertexToleranceMm) {
				fromEdge = (edge + vertexCount - 1) % vertexCount;
			} else if ((1.0 - along) * edgeLengths[edge] <= kVertexToleranceMm) {
				otherFromEdge = (edge + 1) % vertexCount;
			}
			const geometry::Vec2d direction = inwardNormal(ring, fromEdge) + inwardNormal(ring, otherFromEdge);
			const double		  directionLength = geometry::length(direction);

			geometry::Vec2d standing = onRing;
			if (insetMm > 0.0 && directionLength > 0.0) {
				const geometry::Vec2d inset = onRing + direction * (insetMm / directionLength);
				if (insetStaysInside(footprint, ring.corners, fromEdge, otherFromEdge, onRing, inset)) {
					standing = inset;
				}
			}
			const double millimetersPerMeter = static_cast<double>(geometry::kMillimetersPerMeter);
			return {static_cast<float>(standing.x / millimetersPerMeter), static_cast<float>(standing.y / millimetersPerMeter)};
		}

		// Two spots nearer than this are in one place: neither has any ground of its own to stand on.
		constexpr double kOnePlaceMm = 10.0;

		double nearestMm(glm::vec2 place, std::span<const glm::vec2> others) {
			double nearest = std::numeric_limits<double>::max();
			for (const glm::vec2 other : others) {
				nearest = std::min(nearest, geometry::length(toDouble(geometry::quantize(place)) - toDouble(geometry::quantize(other))));
			}
			return nearest;
		}

		bool anyInOnePlace(std::span<const glm::vec2> spots) {
			for (std::size_t spot = 1; spot < spots.size(); ++spot) {
				if (nearestMm(spots[spot], spots.first(spot)) < kOnePlaceMm) {
					return true;
				}
			}
			return false;
		}

		/// `count` spots spaced evenly round their rings; with `keepApart`, one too near another moves or is left out.
		std::vector<glm::vec2>
		laySpots(const geometry::RegionRings& footprint, int count, double insetMm, double minSpacingMm, bool keepApart) {
			std::vector<glm::vec2> spots;
			const auto offTheOthersMm = [&spots](glm::vec2 place) {
				return nearestMm(place, spots);
			};

			spots.reserve(static_cast<std::size_t>(count));
			for (const SpottedRing& ring : spottedRings(footprint, count)) {
				if (ring.perimeterMm <= 0.0) {
					continue;
				}
				const double shareMm = ring.perimeterMm / static_cast<double>(ring.spots);
				for (int spot = 0; spot < ring.spots; ++spot) {
					const double	arc = (static_cast<double>(spot) + 0.5) * ring.perimeterMm / static_cast<double>(ring.spots);
					const glm::vec2 even = placeAlong(footprint, ring, arc, insetMm);
					if (!keepApart || offTheOthersMm(even) >= minSpacingMm) {
						spots.push_back(even);
						continue;
					}
					// Another ring's spots, or this one's round a corner, are too near: the clearest place on its own share of
					// the ring, if there is one.
					const int steps = static_cast<int>(std::ceil(shareMm / (minSpacingMm * kShareStep)));
					glm::vec2 clearest = even;
					double	  clearestOffMm = 0.0;
					for (int step = 0; step < steps; ++step) {
						const double	startOfShare = static_cast<double>(spot) * shareMm;
						const glm::vec2 place =
							placeAlong(footprint, ring, startOfShare + shareMm * static_cast<double>(step) / steps, insetMm);
						if (const double offMm = offTheOthersMm(place); offMm > clearestOffMm) {
							clearest = place;
							clearestOffMm = offMm;
						}
					}
					if (clearestOffMm >= minSpacingMm) {
						spots.push_back(clearest);
					}
				}
			}
			return spots;
		}

		std::vector<geometry::Ring> ringsIn(const world::Frame& frame, std::span<const world::PointRing> rings) {
			std::vector<geometry::Ring> moved;
			moved.reserve(rings.size());
			for (const world::PointRing& ring : rings) {
				moved.push_back(frame.millimeters(ring));
			}
			return moved;
		}

	} // namespace

	double ringPerimeterMeters(const geometry::RegionRings& footprint) {
		double perimeterMm = 0.0;
		for (const geometry::Ring& ring : footprint) {
			for (std::size_t index = 0; index < ring.size(); ++index) {
				perimeterMm += geometry::length(toDouble(ring[(index + 1) % ring.size()]) - toDouble(ring[index]));
			}
		}
		return perimeterMm / static_cast<double>(geometry::kMillimetersPerMeter);
	}

	int builderSpotCount(double areaSquareMeters, double perimeterMeters, int capBase, float capPerSquareMeter, float minSpacingMeters) {
		const double bySize = std::floor(std::abs(areaSquareMeters) * static_cast<double>(capPerSquareMeter) + kWholeSpotTolerance);
		const double bySpacing = std::floor(std::max(perimeterMeters, 0.0) / static_cast<double>(minSpacingMeters) + kWholeSpotTolerance);
		// fmin and fmax pass over a NaN (a zero perimeter over a zero spacing) instead of returning it.
		const double count =
			std::fmin(std::fmin(static_cast<double>(capBase) + std::max(bySize, 0.0), bySpacing), static_cast<double>(kMaxBuilderSpots));
		return static_cast<int>(std::fmax(count, 1.0));
	}

	std::vector<glm::vec2> builderSpots(const geometry::RegionRings& footprint, int count, float insetMeters, float minSpacingMeters) {
		if (footprint.outer().size() < 3 || count < 1) {
			return {};
		}
		const double insetMm = static_cast<double>(insetMeters) * static_cast<double>(geometry::kMillimetersPerMeter);
		const double minSpacingMm = static_cast<double>(minSpacingMeters) * static_cast<double>(geometry::kMillimetersPerMeter);

		if (footprint.holes().empty()) {
			std::vector<glm::vec2> even = laySpots(footprint, count, insetMm, minSpacingMm, false);
			if (!anyInOnePlace(even)) {
				return even;
			}
		}
		return laySpots(footprint, count, insetMm, minSpacingMm, true);
	}

	std::vector<world::WorldPoint> builderSpots(
		const world::PointRing&			  outline,
		int								  count,
		float							  insetMeters,
		float							  minSpacingMeters,
		std::span<const world::PointRing> holes
	) {
		const world::Frame				  frame = ringFrame(outline);
		const geometry::Ring			  outer = frame.millimeters(outline);
		const std::vector<geometry::Ring> holeRings = ringsIn(frame, holes);
		std::vector<world::WorldPoint>	  spots;
		for (const glm::vec2 spot : builderSpots(geometry::RegionRings{outer, holeRings}, count, insetMeters, minSpacingMeters)) {
			spots.push_back(frame.point(geometry::quantize(spot)));
		}
		return spots;
	}

	float builderSpotSlack(std::span<const world::WorldPoint> spots, std::size_t spot) {
		float nearest = std::numeric_limits<float>::max();
		for (std::size_t other = 0; other < spots.size(); ++other) {
			if (other != spot) {
				nearest = std::min(nearest, static_cast<float>(world::distanceMeters(spots[spot], spots[other])));
			}
		}
		return spots.size() < 2 ? nearest : 0.5F * nearest;
	}

	bool standServesBuilderSpot(
		std::span<const world::WorldPoint> spots,
		std::size_t						   spot,
		const world::WorldPoint&		   stand,
		const world::PointRing*			   outline,
		float							   minimumSpacingMeters,
		std::span<const world::PointRing>  holes
	) {
		if (spot >= spots.size()) {
			return false;
		}
		if (spots.size() > 1) {
			return static_cast<float>(world::distanceMeters(spots[spot], stand)) < builderSpotSlack(spots, spot);
		}
		if (outline == nullptr || outline->size() < 3) {
			return true;
		}
		const world::Frame frame = ringFrame(*outline);
		if (!frame.reaches(stand)) {
			return false;
		}
		const geometry::Vec2i64			  standMillimeters = frame.millimeters(stand);
		const geometry::Ring			  outer = frame.millimeters(*outline);
		const std::vector<geometry::Ring> holeRings = ringsIn(frame, holes);
		const geometry::RegionRings		  floor{outer, holeRings};
		if (geometry::pointInRegion(standMillimeters, floor) != geometry::PointInPolygon::Outside) {
			return true;
		}
		double offEdgeMillimeters = std::numeric_limits<double>::max();
		for (const geometry::Ring& ring : floor) {
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				const geometry::Vec2i64& next = ring[(corner + 1) % ring.size()];
				offEdgeMillimeters = std::min(offEdgeMillimeters, geometry::distanceToSegment(standMillimeters, ring[corner], next));
			}
		}
		return offEdgeMillimeters <= 0.5 * static_cast<double>(minimumSpacingMeters) * static_cast<double>(geometry::kMillimetersPerMeter);
	}

} // namespace construction
