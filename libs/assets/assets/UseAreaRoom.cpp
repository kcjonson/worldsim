#include "assets/UseAreaRoom.h"

#include <glm/common.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace assets {

	namespace {

		constexpr double	   kMicrometresPerMeter = 1.0e6;
		constexpr std::int64_t kMicrometresPerMillimetre = 1000;

		/// The disc that sweeps an edge: a polygon round the colonist's circle, so the erosion never leaves more room than
		/// a true disc would (it takes up to 0.5% of the radius more at its corners), with flat sides facing the item's
		/// own axes, so a strip along the item exactly two radii wide erodes to nothing and one a millimetre wider keeps a
		/// millimetre, at any turn.
		constexpr int kDiscSides = 32;

		/// Swept edges are subtracted in groups of this many: one group a swept edge makes the boolean allocate edges times
		/// groups, one group for them all makes it test every edge against all of them; consecutive edges lie together,
		/// so a group's box stays small.
		constexpr std::size_t kSweptEdgesPerGroup = 16;

		/// How far in pointInside takes a point off a piece's edge.
		constexpr double kInsideInsetMeters = 0.0005;

		geometry::Vec2i64 micrometres(glm::dvec2 meters) {
			return {std::llround(meters.x * kMicrometresPerMeter), std::llround(meters.y * kMicrometresPerMeter)};
		}

		glm::dvec2 metersOf(const geometry::Vec2i64& point) {
			return {static_cast<double>(point.x) / kMicrometresPerMeter, static_cast<double>(point.y) / kMicrometresPerMeter};
		}

		geometry::Ring micrometreRing(const std::vector<glm::vec2>& ring) {
			geometry::Ring out;
			out.reserve(ring.size());
			for (const glm::vec2 point : ring) {
				out.push_back(micrometres(glm::dvec2(point)));
			}
			return out;
		}

		geometry::Ring scaledRing(const geometry::Ring& millimetres) {
			geometry::Ring out;
			out.reserve(millimetres.size());
			for (const geometry::Vec2i64& point : millimetres) {
				out.push_back(point * kMicrometresPerMillimetre);
			}
			return out;
		}

		struct Box {
			geometry::Vec2i64 low{std::numeric_limits<std::int64_t>::max(), std::numeric_limits<std::int64_t>::max()};
			geometry::Vec2i64 high{std::numeric_limits<std::int64_t>::min(), std::numeric_limits<std::int64_t>::min()};

			void add(const geometry::Vec2i64& point) {
				low = {std::min(low.x, point.x), std::min(low.y, point.y)};
				high = {std::max(high.x, point.x), std::max(high.y, point.y)};
			}
			[[nodiscard]] bool meets(const Box& other, std::int64_t reach) const {
				return other.high.x >= low.x - reach && other.low.x <= high.x + reach && other.high.y >= low.y - reach && other.low.y <= high.y + reach;
			}
			[[nodiscard]] static Box of(const geometry::Ring& ring) {
				Box box;
				for (const geometry::Vec2i64& point : ring) {
					box.add(point);
				}
				return box;
			}
			[[nodiscard]] static Box of(const geometry::Vec2i64& from, const geometry::Vec2i64& to) {
				Box box;
				box.add(from);
				box.add(to);
				return box;
			}
		};

		/// The edge from `from` to `to` swept by the disc: the hull of the disc at both ends, counter-clockwise.
		geometry::Ring capsule(const geometry::Vec2i64& from, const geometry::Vec2i64& to, const std::vector<geometry::Vec2i64>& disc) {
			std::vector<glm::vec2> points;
			points.reserve(disc.size() * 2);
			// Hulled in metres relative to the edge's start, where a float holds a micrometre.
			for (const geometry::Vec2i64& end : {from, to}) {
				for (const geometry::Vec2i64& offset : disc) {
					const geometry::Vec2i64 point = end + offset - from;
					points.push_back(glm::vec2(metersOf(point)));
				}
			}
			geometry::Ring ring;
			for (const glm::vec2 point : convexHull(std::move(points))) {
				ring.push_back(from + micrometres(glm::dvec2(point)));
			}
			return ring;
		}

		bool insideRing(const glm::dvec2& point, const geometry::Ring& ring) {
			bool inside = false;
			for (size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++) {
				const glm::dvec2 from = metersOf(ring[i]);
				const glm::dvec2 to = metersOf(ring[j]);
				if ((from.y > point.y) != (to.y > point.y) && point.x < (to.x - from.x) * (point.y - from.y) / (to.y - from.y) + from.x) {
					inside = !inside;
				}
			}
			return inside;
		}

		bool holds(const geometry::RegionPolygon& piece, const glm::dvec2& point) {
			if (!insideRing(point, piece.outer)) {
				return false;
			}
			for (const geometry::Ring& hole : piece.holes) {
				if (insideRing(point, hole)) {
					return false;
				}
			}
			return true;
		}

		/// Calls `visit(from, to)` for every edge of the piece, outer and holes, each wound with the piece on its left.
		template <typename Visit> void eachEdge(const geometry::RegionPolygon& piece, const Visit& visit) {
			const auto ringEdges = [&](const geometry::Ring& ring) {
				for (size_t i = 0; i < ring.size(); ++i) {
					visit(metersOf(ring[i]), metersOf(ring[(i + 1) % ring.size()]));
				}
			};
			ringEdges(piece.outer);
			for (const geometry::Ring& hole : piece.holes) {
				ringEdges(hole);
			}
		}

		/// The boundary point nearest `from` taken `inset` in along its edge's inward normal (at a corner, the two edges'
		/// together), or left on the edge where the piece is too narrow for that.
		glm::dvec2 nearestInside(const geometry::RegionPolygon& piece, const glm::dvec2& from, double inset) {
			const auto closestOn = [](const glm::dvec2& point, const glm::dvec2& start, const glm::dvec2& along, double lengthSquared) {
				return start + along * std::clamp(((point.x - start.x) * along.x + (point.y - start.y) * along.y) / lengthSquared, 0.0, 1.0);
			};
			double	   best = std::numeric_limits<double>::max();
			glm::dvec2 nearest = metersOf(piece.outer.front());
			eachEdge(piece, [&](const glm::dvec2& start, const glm::dvec2& end) {
				const glm::dvec2 along = end - start;
				const double	 lengthSquared = along.x * along.x + along.y * along.y;
				if (lengthSquared <= 0.0) {
					return;
				}
				const glm::dvec2 point = closestOn(from, start, along, lengthSquared);
				const double	 distance = (point.x - from.x) * (point.x - from.x) + (point.y - from.y) * (point.y - from.y);
				if (distance < best) {
					best = distance;
					nearest = point;
				}
			});
			glm::dvec2 inward{0.0, 0.0};
			eachEdge(piece, [&](const glm::dvec2& start, const glm::dvec2& end) {
				const glm::dvec2 along = end - start;
				const double	 lengthSquared = along.x * along.x + along.y * along.y;
				if (lengthSquared > 0.0) {
					const glm::dvec2 point = closestOn(nearest, start, along, lengthSquared);
					if ((point.x - nearest.x) * (point.x - nearest.x) + (point.y - nearest.y) * (point.y - nearest.y) < 1.0e-14) {
						inward += glm::dvec2{-along.y, along.x} / std::sqrt(lengthSquared);
					}
				}
			});
			const double length = std::sqrt(inward.x * inward.x + inward.y * inward.y);
			if (length <= 0.0) {
				return nearest;
			}
			const glm::dvec2 inside = nearest + inward * (inset / length);
			return holds(piece, inside) ? inside : nearest;
		}

	} // namespace

	StandingRegion standingRegion(
		const std::vector<AreaPolygon>& area, const std::vector<std::vector<glm::vec2>>& obstacles, const OpenGround* ground, GroundReading reading,
		float radiusMeters, float turnRadians
	) {
		std::vector<geometry::Ring> areaRings;
		Box							box;
		for (const AreaPolygon& polygon : area) {
			areaRings.push_back(micrometreRing(polygon.outer));
			for (const geometry::Vec2i64& point : areaRings.back()) {
				box.add(point);
			}
			for (const std::vector<glm::vec2>& hole : polygon.holes) {
				areaRings.push_back(micrometreRing(hole));
			}
		}
		if (areaRings.empty()) {
			return {};
		}

		const double				   circumradius = static_cast<double>(radiusMeters) / std::cos(std::numbers::pi / kDiscSides);
		std::vector<geometry::Vec2i64> disc;
		disc.reserve(kDiscSides);
		for (int i = 0; i < kDiscSides; ++i) {
			const double angle = (static_cast<double>(i) + 0.5) * 2.0 * std::numbers::pi / kDiscSides + static_cast<double>(turnRadians);
			disc.push_back(micrometres(glm::dvec2{circumradius * std::cos(angle), circumradius * std::sin(angle)}));
		}
		const std::int64_t reach = std::llround(circumradius * kMicrometresPerMeter) + 1;

		std::vector<std::vector<geometry::Ring>> cut;
		std::vector<geometry::Ring>				 swept;
		const auto								 flushSwept = [&] {
			  if (!swept.empty()) {
				  cut.push_back(std::move(swept));
				  swept.clear();
			  }
		};
		const auto sweep = [&](const geometry::Vec2i64& from, const geometry::Vec2i64& to) {
			if (from != to && box.meets(Box::of(from, to), reach)) {
				swept.push_back(capsule(from, to, disc));
				if (swept.size() == kSweptEdgesPerGroup) {
					flushSwept();
				}
			}
		};
		const auto sweepRing = [&](const geometry::Ring& ring) {
			for (size_t i = 0; i < ring.size(); ++i) {
				sweep(ring[i], ring[(i + 1) % ring.size()]);
			}
			flushSwept();
		};
		// An obstacle is near when its box is: one that holds the whole area has no edge near it, and takes it all.
		const auto subtract = [&](const geometry::Ring& ring) {
			if (ring.size() >= 3 && box.meets(Box::of(ring), reach)) {
				cut.push_back({ring});
				sweepRing(ring);
			}
		};
		const auto sweepEdges = [&](const std::vector<GroundEdge>& edges) {
			for (const auto& [from, to] : edges) {
				sweep(from * kMicrometresPerMillimetre, to * kMicrometresPerMillimetre);
			}
			flushSwept();
		};

		for (const geometry::Ring& ring : areaRings) {
			sweepRing(ring);
		}
		for (const std::vector<glm::vec2>& obstacle : obstacles) {
			subtract(micrometreRing(obstacle));
		}

		std::vector<std::vector<geometry::Ring>> within{areaRings};
		if (ground != nullptr) {
			sweepEdges(ground->edges);
			if (reading == GroundReading::Explored) {
				std::vector<geometry::Ring>& faces = within.emplace_back();
				for (const geometry::Ring& face : ground->faces) {
					faces.push_back(scaledRing(face));
				}
				sweepEdges(ground->meshEdges);
				sweepEdges(ground->seenEdges);
			} else {
				for (const geometry::Ring& face : ground->blocked) {
					const geometry::Ring scaled = scaledRing(face);
					if (box.meets(Box::of(scaled), reach)) {
						cut.push_back({scaled});
					}
				}
			}
		}
		return {.pieces = geometry::regionOfFills(within, cut)};
	}

	glm::vec2 nearestPointIn(const geometry::RegionPolygon& piece, glm::vec2 from, float insetMeters) {
		const glm::dvec2 point(from);
		return glm::vec2(holds(piece, point) ? point : nearestInside(piece, point, static_cast<double>(insetMeters)));
	}

	glm::vec2 pointInside(const geometry::RegionPolygon& piece) {
		const glm::dvec2 first = metersOf(piece.outer[0]);
		const glm::dvec2 second = metersOf(piece.outer[1 % piece.outer.size()]);
		return glm::vec2(nearestInside(piece, (first + second) * 0.5, kInsideInsetMeters));
	}

	bool pieceHolds(const geometry::RegionPolygon& piece, glm::vec2 meters) {
		return holds(piece, glm::dvec2(meters));
	}

} // namespace assets
