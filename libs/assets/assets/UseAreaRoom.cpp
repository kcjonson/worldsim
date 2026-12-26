#include "assets/UseAreaRoom.h"

#include <predicates/Predicates.h>

#include <glm/common.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace assets {

	namespace {

		constexpr double	   kMicrometresPerMeter = 1.0e6;
		constexpr std::int64_t kMicrometresPerMillimetre = 1000;

		/// The disc that sweeps an edge: a polygon round the colonist's circle, so the erosion is conservative, not exact:
		/// never more room than a true disc, up to 6 mm less (2% of the radius, at its corners), or 11 mm on chorded runs
		/// (kChordToleranceMeters), with flat sides facing the item's own axes and its diagonals, so a strip along the item
		/// exactly two radii wide erodes to nothing and one a millimetre wider keeps a millimetre, at any turn. Each side
		/// more makes every swept edge's capsule two vertices longer, and the boolean's work grows with how those capsules
		/// cross.
		constexpr int kDiscSides = 16;

		/// A run of edges that strays no further than this from the chord across it (a rounded corner of a drawn area,
		/// flattened to the curve tolerance) is swept as that one chord, by a disc grown by as much.
		constexpr double kChordToleranceMeters = 0.005;

		/// Swept edges are subtracted in groups of this many: one group a swept edge makes the boolean allocate edges times
		/// groups, one group for them all makes it test every edge against all of them; consecutive edges lie together,
		/// so a group's box stays small.
		constexpr std::size_t kSweptEdgesPerGroup = 16;

		/// How far in pointInside takes a point off a piece's edge.
		constexpr double kInsideInsetMeters = 0.0005;

		struct Chord {
			std::size_t from = 0;
			std::size_t to = 0;
			bool		spansRun = false; ///< it stands for more than one edge
		};

		/// The ring's edges, each run that strays no further than kChordToleranceMeters from the chord across it taken as
		/// that chord. A ring of straight sides keeps every one.
		std::vector<Chord> chordsOf(const geometry::Ring& ring) {
			const std::size_t count = ring.size();
			const double	  tolerance = kChordToleranceMeters * 1.0e6;
			const auto		  strays = [&](std::size_t from, std::size_t to) {
				 const double startX = static_cast<double>(ring[from % count].x);
				 const double startY = static_cast<double>(ring[from % count].y);
				 const double alongX = static_cast<double>(ring[to % count].x) - startX;
				 const double alongY = static_cast<double>(ring[to % count].y) - startY;
				 const double length = std::hypot(alongX, alongY);
				 for (std::size_t k = from + 1; k < to; ++k) {
					 const double offX = static_cast<double>(ring[k % count].x) - startX;
					 const double offY = static_cast<double>(ring[k % count].y) - startY;
					 const double away = length > 0.0 ? std::abs(alongX * offY - alongY * offX) / length : std::hypot(offX, offY);
					 if (away > tolerance) {
						 return true;
					 }
				 }
				 return false;
			};
			std::vector<Chord> chords;
			for (std::size_t from = 0; from < count;) {
				std::size_t to = from + 1;
				while (to + 1 <= count && !strays(from, to + 1)) {
					++to;
				}
				chords.push_back({.from = from, .to = to % count, .spansRun = to > from + 1});
				from = to;
			}
			return chords;
		}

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

	namespace {

		/// The region `areaRings` fill (outers and holes, micrometres) less what no one may stand on, eroded: with
		/// `sweepArea` its own edges are swept as well, and without, the rings are an area already eroded on its own.
		StandingRegion regionOf(
			const std::vector<geometry::Ring>& areaRings, bool sweepArea, const std::vector<std::vector<glm::vec2>>& obstacles, const OpenGround* ground,
			GroundReading reading, float radiusMeters, float turnRadians
		) {
			if (areaRings.empty()) {
				return {};
			}
			Box box;
			for (const geometry::Ring& ring : areaRings) {
				for (const geometry::Vec2i64& point : ring) {
					box.add(point);
				}
			}

			const auto discOf = [&](double radius) {
				const double				   circumradius = radius / std::cos(std::numbers::pi / kDiscSides);
				std::vector<geometry::Vec2i64> disc;
				disc.reserve(kDiscSides);
				for (int i = 0; i < kDiscSides; ++i) {
					const double angle = (static_cast<double>(i) + 0.5) * 2.0 * std::numbers::pi / kDiscSides + static_cast<double>(turnRadians);
					disc.push_back(micrometres(glm::dvec2{circumradius * std::cos(angle), circumradius * std::sin(angle)}));
				}
				return disc;
			};
			const std::vector<geometry::Vec2i64> disc = discOf(static_cast<double>(radiusMeters));
			// A chord standing for a run of short edges (a rounded corner) is swept by a disc grown by how far the run strays
			// from it, so the erosion never leaves more room than the run's own edges would.
			const std::vector<geometry::Vec2i64> grownDisc = discOf(static_cast<double>(radiusMeters) + kChordToleranceMeters);
			const std::int64_t reach = std::llround((static_cast<double>(radiusMeters) + kChordToleranceMeters) / std::cos(std::numbers::pi / kDiscSides) * kMicrometresPerMeter) + 1;

			std::vector<std::vector<geometry::Ring>> cut;
			std::vector<geometry::Ring>				 swept;
			const auto								 flushSwept = [&] {
				  if (!swept.empty()) {
					  cut.push_back(std::move(swept));
					  swept.clear();
				  }
			};
			const auto sweep = [&](const geometry::Vec2i64& from, const geometry::Vec2i64& to, const std::vector<geometry::Vec2i64>& by) {
				if (from != to && box.meets(Box::of(from, to), reach)) {
					swept.push_back(capsule(from, to, by));
					if (swept.size() == kSweptEdgesPerGroup) {
						flushSwept();
					}
				}
			};
			const auto sweepRing = [&](const geometry::Ring& ring) {
				for (const Chord& chord : chordsOf(ring)) {
					sweep(ring[chord.from], ring[chord.to], chord.spansRun ? grownDisc : disc);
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
					sweep(from * kMicrometresPerMillimetre, to * kMicrometresPerMillimetre, disc);
				}
				flushSwept();
			};

			if (sweepArea) {
				for (const geometry::Ring& ring : areaRings) {
					sweepRing(ring);
				}
			}
			for (const std::vector<glm::vec2>& obstacle : obstacles) {
				subtract(micrometreRing(obstacle));
			}
			if (ground == nullptr) {
				return {.pieces = geometry::regionOfFills({areaRings}, cut)};
			}
			sweepEdges(ground->edges);
			if (reading == GroundReading::Whole) {
				for (const geometry::Ring& face : ground->blocked) {
					const geometry::Ring scaled = scaledRing(face);
					if (box.meets(Box::of(scaled), reach)) {
						cut.push_back({scaled});
					}
				}
				return {.pieces = geometry::regionOfFills({areaRings}, cut)};
			}
			// Every edge between open ground and anything else is swept, so each piece left lies wholly on one side of each:
			// a piece is kept when a point inside it is on an open face.
			sweepEdges(ground->meshEdges);
			sweepEdges(ground->seenEdges);
			std::vector<geometry::RegionPolygon> pieces = geometry::regionOfFills({areaRings}, cut);
			std::erase_if(pieces, [&](const geometry::RegionPolygon& piece) {
				const glm::dvec2		inside(pointInside(piece));
				const geometry::Vec2i64 millimetres{std::llround(inside.x * 1000.0), std::llround(inside.y * 1000.0)};
				return std::ranges::none_of(ground->faces, [&](const geometry::Ring& face) {
					return geometry::pointInPolygon(millimetres, face) != geometry::PointInPolygon::Outside;
				});
			});
			return {.pieces = std::move(pieces)};
		}

		std::vector<geometry::Ring> ringsOf(const std::vector<geometry::RegionPolygon>& pieces) {
			std::vector<geometry::Ring> rings;
			for (const geometry::RegionPolygon& piece : pieces) {
				rings.push_back(piece.outer);
				rings.insert(rings.end(), piece.holes.begin(), piece.holes.end());
			}
			return rings;
		}

	} // namespace

	StandingRegion standingRegion(
		const std::vector<AreaPolygon>& area, const std::vector<std::vector<glm::vec2>>& obstacles, const OpenGround* ground, GroundReading reading,
		float radiusMeters, float turnRadians
	) {
		std::vector<geometry::Ring> areaRings;
		for (const AreaPolygon& polygon : area) {
			areaRings.push_back(micrometreRing(polygon.outer));
			for (const std::vector<glm::vec2>& hole : polygon.holes) {
				areaRings.push_back(micrometreRing(hole));
			}
		}
		return regionOf(areaRings, true, obstacles, ground, reading, radiusMeters, turnRadians);
	}

	std::size_t sweptEdges(const std::vector<AreaPolygon>& area, const std::vector<std::vector<glm::vec2>>& obstacles) {
		std::size_t edges = 0;
		const auto	add = [&edges](const std::vector<glm::vec2>& ring) { edges += chordsOf(micrometreRing(ring)).size(); };
		for (const AreaPolygon& polygon : area) {
			add(polygon.outer);
			std::ranges::for_each(polygon.holes, add);
		}
		std::ranges::for_each(obstacles, add);
		return edges;
	}

	StandingRegion erodedArea(const std::vector<AreaPolygon>& area, float radiusMeters) {
		return standingRegion(area, {}, nullptr, GroundReading::Explored, radiusMeters, 0.0F);
	}

	StandingRegion standingRegion(
		const StandingRegion& eroded, const std::vector<std::vector<glm::vec2>>& obstacles, const OpenGround* ground, GroundReading reading, float radiusMeters,
		float turnRadians
	) {
		return regionOf(ringsOf(eroded.pieces), false, obstacles, ground, reading, radiusMeters, turnRadians);
	}

	StandingRegion placedRegion(const StandingRegion& region, glm::vec2 position, float turnRadians) {
		const double   cosine = std::cos(static_cast<double>(turnRadians));
		const double   sine = std::sin(static_cast<double>(turnRadians));
		const auto	   place = [&](const geometry::Ring& ring) {
			geometry::Ring out;
			out.reserve(ring.size());
			for (const geometry::Vec2i64& point : ring) {
				const glm::dvec2 local = metersOf(point);
				out.push_back(micrometres(glm::dvec2{local.x * cosine - local.y * sine + static_cast<double>(position.x),
													 local.x * sine + local.y * cosine + static_cast<double>(position.y)}));
			}
			return out;
		};
		StandingRegion placed;
		for (const geometry::RegionPolygon& piece : region.pieces) {
			geometry::RegionPolygon& moved = placed.pieces.emplace_back();
			moved.outer = place(piece.outer);
			for (const geometry::Ring& hole : piece.holes) {
				moved.holes.push_back(place(hole));
			}
		}
		return placed;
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
