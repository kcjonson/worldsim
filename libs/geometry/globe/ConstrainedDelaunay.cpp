#include "ConstrainedDelaunay.h"

#include "../triangulation/CdtBuilder.h"
#include "Frame.h"
#include "PlaceNumbers.h"
#include "PlacePredicates.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <stdexcept>
#include <utility>

namespace geometry {

	CdtWorkspace::CdtWorkspace()
		: store(std::make_unique<Storage>()) {}
	CdtWorkspace::~CdtWorkspace() = default;
	CdtWorkspace::CdtWorkspace(CdtWorkspace&& other) noexcept = default;
	CdtWorkspace& CdtWorkspace::operator=(CdtWorkspace&& other) noexcept = default;

} // namespace geometry

namespace geometry::globe {

	namespace {

		using Corners = std::array<Place, 4>;

		// Counter-clockwise round the places.
		Corners frameRound(const Planet& planet, const std::vector<Place>& places) {
			// Far enough round, the ground a frame lays flat runs away to infinity.
			const double widest = static_cast<double>(planet.radiusMillimeters()) / 1000.0;
			const Frame	 frame(planet, places.front());
			glm::dvec2	 low{0.0};
			glm::dvec2	 high{0.0};
			for (const Place& place : places) {
				const glm::dvec2 meters = frame.toMeters(place);
				if (!(glm::dot(meters, meters) < widest * widest)) {
					throw std::invalid_argument("buildConstrainedDelaunay: the places are too far apart");
				}
				low = glm::min(low, meters);
				high = glm::max(high, meters);
			}
			const double margin = std::max({high.x - low.x, high.y - low.y, 1.0});
			low -= margin;
			high += margin;
			return {
				frame.toPlace(low), frame.toPlace(glm::dvec2{low.x, high.y}), frame.toPlace(high), frame.toPlace(glm::dvec2{high.x, low.y})
			};
		}

		// For places anywhere.
		class GlobeKind {
		  public:
			using Point = Place;

			// Recovering a constraint picks its triangles by the same test, so there is nothing left to flip.
			static constexpr bool kRestoresAtEnd = false;

			GlobeKind(const std::vector<Place>& places, const Corners& frame)
				: corners(frame) {
				sizes.reserve(places.size() + corners.size());
				for (const Place& place : places) {
					sizes.push_back(size(place));
				}
				for (const Place& place : corners) {
					sizes.push_back(size(place));
				}
			}

			static Orientation orientation(const std::vector<Place>& vertices, std::uint32_t from, std::uint32_t to, std::uint32_t place) {
				const Side side = sideOf(vertices[from], vertices[to], vertices[place]);
				return side == Side::Left ? Orientation::CounterClockwise
										  : (side == Side::Right ? Orientation::Clockwise : Orientation::Collinear);
			}

			InCircle inCircle(
				const std::vector<Place>& vertices,
				std::uint32_t			  first,
				std::uint32_t			  second,
				std::uint32_t			  third,
				std::uint32_t			  place
			) const {
				const auto sized = [&](std::uint32_t at) {
					return SizedPlace{vertices[at], sizes[at]};
				};
				return globe::inCircle(sized(first), sized(second), sized(third), sized(place));
			}

			// The turns from `from` to the place and to `to`, as cross products, point the same way.
			static bool sameWay(const std::vector<Place>& vertices, std::uint32_t from, std::uint32_t to, std::uint32_t place) {
				using Wide = WideInteger<4>;
				const auto dot = [&vertices](std::uint32_t first, std::uint32_t second) {
					const Place& one = vertices[first];
					const Place& other = vertices[second];
					return Wide(Int128::product(one.x, other.x) + Int128::product(one.y, other.y) + Int128::product(one.z, other.z));
				};
				return (dot(from, from) * dot(to, place) - dot(from, place) * dot(to, from)).sign() > 0;
			}

			void addFrame(std::vector<Place>& vertices) const { vertices.insert(vertices.end(), corners.begin(), corners.end()); }

		  private:
			Corners				corners;
			std::vector<Int128> sizes; // of the vertices, the frame's corners last
		};

		// For places that all lie on one face of the cube, near enough that its numbers fit. It gives GlobeKind's
		// answers, as exactly, for far less work.
		//
		// On a face every place has one number the same, the radius or less than zero by as much. So a gap between two has a
		// zero there, and sideOf's volume is that number times the flat cross product of the gaps' other two. In inCircle's
		// sum the last volume, of three gaps, is nothing, and the rest is that number times
		//
		//   (size(a) - size(d)) * (B x C) + (size(b) - size(d)) * (C x A) + (size(c) - size(d)) * (A x B)
		//
		// with flat cross products. That is nothing for any four places if each size is swapped for a sum of the place's
		// numbers, each times a constant. So such a sum can be taken off the sizes first and changes no answer. Taking off
		// the slope of the sizes at the first place leaves how far the globe falls away from flat, which is small: for places
		// 400 m apart on Earth, 2^44 where the sizes are 2^73.
		class FaceKind {
		  public:
			using Point = Place;

			static constexpr bool kRestoresAtEnd = false;

			// Nothing when the places aren't all on one face, or are too far apart.
			static std::optional<FaceKind> of(const Planet& planet, const std::vector<Place>& places, const Corners& frame) {
				const Numbers first = numbersOf(places.front());
				for (std::size_t axis = 0; axis < first.size(); ++axis) {
					const auto isOnFace = [&](const Place& place) {
						return numbersOf(place)[axis] == first[axis];
					};
					if (std::abs(first[axis]) == planet.radiusMillimeters() && std::ranges::all_of(frame, isOnFace) &&
						std::ranges::all_of(places, isOnFace)) {
						FaceKind kind(frame);
						if (kind.lay(places, axis)) {
							return kind;
						}
					}
				}
				return std::nullopt;
			}

			Orientation orientation(const std::vector<Place>&, std::uint32_t from, std::uint32_t to, std::uint32_t place) const {
				const std::int64_t turn = cross(gap(from, to), gap(from, place));
				return turn > 0 ? Orientation::CounterClockwise : (turn < 0 ? Orientation::Clockwise : Orientation::Collinear);
			}

			InCircle
			inCircle(const std::vector<Place>&, std::uint32_t first, std::uint32_t second, std::uint32_t third, std::uint32_t place) const {
				const Spot toFirst = gap(place, first);
				const Spot toSecond = gap(place, second);
				const Spot toThird = gap(place, third);
				const int  sign =
					(Int128::product(toFirst.height, cross(toSecond, toThird)) + Int128::product(toSecond.height, cross(toThird, toFirst)) +
					 Int128::product(toThird.height, cross(toFirst, toSecond)))
						.sign();
				return sign > 0 ? InCircle::Inside : (sign < 0 ? InCircle::Outside : InCircle::OnCircle);
			}

			bool sameWay(const std::vector<Place>&, std::uint32_t from, std::uint32_t to, std::uint32_t place) const {
				const Spot line = gap(from, to);
				const Spot way = gap(from, place);
				return line.x * way.x + line.y * way.y > 0;
			}

			void addFrame(std::vector<Place>& vertices) const { vertices.insert(vertices.end(), corners.begin(), corners.end()); }

		  private:
			// A gap's x and y are under kWidest and its height under twice kHighest. So a cross product is under 2^61, and
			// inCircle's sum under 3 * 2^123.
			static constexpr std::int64_t kWidest = std::int64_t{1} << 30;
			static constexpr std::int64_t kHighest = std::int64_t{1} << 61;

			// Flat numbers on the face from the first place, counter-clockwise as on the ground, and what is left of the size.
			struct Spot {
				std::int64_t x;
				std::int64_t y;
				std::int64_t height;
			};

			explicit FaceKind(const Corners& frame)
				: corners(frame) {}

			// False when they are too far apart.
			bool lay(const std::vector<Place>& places, std::size_t axis) {
				const Numbers	  first = numbersOf(places.front());
				const bool		  isTurned = first[axis] < 0; // the far faces are seen from behind
				const std::size_t across = (axis + (isTurned ? 2 : 1)) % 3;
				const std::size_t up = (axis + (isTurned ? 1 : 2)) % 3;
				const Int128	  firstSize = size(places.front());
				const auto		  slope = [&](std::size_t along) {
					   constexpr double kTwoPow80 = 1208925819614629174706176.0;
					   return Int128(static_cast<std::int64_t>(static_cast<double>(first[along]) * kTwoPow80 / firstSize.toDouble()));
				};
				const Int128 slopeAcross = slope(across);
				const Int128 slopeUp = slope(up);

				Spot	   low{0, 0, 0};
				Spot	   high{0, 0, 0};
				const auto add = [&](const Place& place) {
					const Numbers numbers = numbersOf(place);
					const Int128  x(numbers[across] - first[across]);
					const Int128  y(numbers[up] - first[up]);
					const Int128  height = size(place) - firstSize - x * slopeAcross - y * slopeUp;
					if (height.magnitude() >= Int128(kHighest)) {
						return false;
					}
					const Spot spot{numbers[across] - first[across], numbers[up] - first[up], static_cast<std::int64_t>(height.lowLimb())};
					low = {std::min(low.x, spot.x), std::min(low.y, spot.y), 0};
					high = {std::max(high.x, spot.x), std::max(high.y, spot.y), 0};
					spots.push_back(spot);
					return true;
				};
				spots.reserve(places.size() + corners.size());
				return std::ranges::all_of(places, add) && std::ranges::all_of(corners, add) && high.x - low.x < kWidest &&
					   high.y - low.y < kWidest;
			}

			Spot gap(std::uint32_t from, std::uint32_t to) const {
				const Spot& start = spots[from];
				const Spot& end = spots[to];
				return {end.x - start.x, end.y - start.y, end.height - start.height};
			}

			static std::int64_t cross(const Spot& a, const Spot& b) { return a.x * b.y - a.y * b.x; }

			Corners			  corners;
			std::vector<Spot> spots; // of the vertices, the frame's corners last
		};

	} // namespace

	void buildConstrainedDelaunay(
		const Planet&									 planet,
		const std::vector<Place>&						 places,
		const std::vector<std::array<std::uint32_t, 2>>& constraints,
		CdtWorkspace&									 workspace,
		PlaceTriangulation&								 out
	) {
		if (places.empty()) {
			out = {};
			return;
		}
		const Corners frame = frameRound(planet, places);
		if (std::optional<FaceKind> kind = FaceKind::of(planet, places, frame)) {
			cdt::triangulate(*std::move(kind), places, constraints, workspace, out);
		} else {
			cdt::triangulate(GlobeKind(places, frame), places, constraints, workspace, out);
		}
	}

} // namespace geometry::globe
