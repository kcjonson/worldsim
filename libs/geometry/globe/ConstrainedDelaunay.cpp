#include "ConstrainedDelaunay.h"

#include "../triangulation/CdtBuilder.h"
#include "Frame.h"
#include "PlacePredicates.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <stdexcept>

namespace geometry::globe {

	namespace {

		struct PlaceKind {
			using Point = Place;

			// Recovering a constraint picks its triangles by the same test, so there is nothing left to flip.
			static constexpr bool kRestoresAtEnd = false;

			const Planet&		planet;
			std::vector<Int128> sizes{}; // of the vertices and the frame's corners

			static Orientation orientation(const Place& from, const Place& to, const Place& place) {
				const Side side = sideOf(from, to, place);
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
			static bool sameWay(const Place& from, const Place& to, const Place& place) {
				using Wide = WideInteger<4>;
				const auto dot = [](const Place& first, const Place& second) {
					return Wide(
						Int128::product(first.x, second.x) + Int128::product(first.y, second.y) + Int128::product(first.z, second.z)
					);
				};
				return (dot(from, from) * dot(to, place) - dot(from, place) * dot(to, from)).sign() > 0;
			}

			void addFrame(std::vector<Place>& vertices) {
				// Far enough round, the ground a frame lays flat runs away to infinity.
				const double widest = static_cast<double>(planet.radiusMillimeters()) / 1000.0;
				const Frame	 frame(planet, vertices.front());
				glm::dvec2	 low{0.0};
				glm::dvec2	 high{0.0};
				for (const Place& place : vertices) {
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
				for (const glm::dvec2 corner : {low, glm::dvec2{low.x, high.y}, high, glm::dvec2{high.x, low.y}}) {
					vertices.push_back(frame.toPlace(corner));
				}
				sizes.reserve(vertices.size());
				for (const Place& place : vertices) {
					sizes.push_back(size(place));
				}
			}
		};

	} // namespace

	void buildConstrainedDelaunay(
		const Planet&									 planet,
		const std::vector<Place>&						 places,
		const std::vector<std::array<std::uint32_t, 2>>& constraints,
		CdtWorkspace&									 workspace,
		PlaceTriangulation&								 out
	) {
		cdt::triangulate(PlaceKind{planet}, places, constraints, workspace, out);
	}

} // namespace geometry::globe
