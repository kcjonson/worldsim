#include "Cutting.h"

#include "../arrangement/SnapRounding.h"
#include "../core/NearestWhole.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <stdexcept>

namespace geometry::globe {

	namespace {

		static_assert(kLargestPlanetRadiusMillimeters <= kLargestSnapCoordinate);

		using Numbers = std::array<std::int64_t, 3>;

		Numbers numbersOf(const Place& place) {
			return {place.x, place.y, place.z};
		}

		// Whether the numbers are a place on this planet: none beyond the radius, and one of them at it.
		bool onPlanet(const Planet& planet, const Numbers& numbers) {
			const std::int64_t radius = planet.radiusMillimeters();
			const auto		   within = [radius](std::int64_t number) {
				  return number >= -radius && number <= radius;
			};
			const auto at = [radius](std::int64_t number) {
				return number == radius || number == -radius;
			};
			return std::ranges::all_of(numbers, within) && std::ranges::any_of(numbers, at);
		}

		// A face of the cube, as a flat sheet: the two axes other than its own. Two faces that share an edge measure along it
		// by the same axis, so they round the same way there.
		struct Face {
			std::size_t	 axis;
			std::int64_t height; // the radius, or less than zero by as much

			bool holds(const Numbers& numbers) const { return numbers[axis] == height; }

			Vec2i64 flat(const Numbers& numbers) const { return {numbers[(axis + 1) % 3], numbers[(axis + 2) % 3]}; }

			Numbers numbers(const Vec2i64& point) const {
				Numbers out{};
				out[axis] = height;
				out[(axis + 1) % 3] = point.x;
				out[(axis + 2) % 3] = point.y;
				return out;
			}
		};

		constexpr std::size_t kFaceCount = 6;

		std::array<Face, kFaceCount> facesOf(const Planet& planet) {
			const std::int64_t radius = planet.radiusMillimeters();
			return {{{0, radius}, {0, -radius}, {1, radius}, {1, -radius}, {2, radius}, {2, -radius}}};
		}

		// Where a line passes from one face to the next: `before` out of `before + after` of the way along the straight line
		// through the planet between its ends.
		struct EdgeCrossing {
			std::int64_t before;
			std::int64_t after;
			Numbers		 spot;
		};

		// The spots, in order, where a line whose ends share no face crosses the cube's edges. They depend on that line alone,
		// and not on which way it runs.
		class EdgeCrossings {
		  public:
			EdgeCrossings(const Planet& planet, const Numbers& from, const Numbers& to) {
				for (std::size_t first = 0; first < 3; ++first) {
					const std::size_t second = (first + 1) % 3;
					addAt(planet, from, to, {.first = first, .second = second, .sign = 1});
					addAt(planet, from, to, {.first = first, .second = second, .sign = -1});
				}
				std::sort(crossings.data(), crossings.data() + count, [](const EdgeCrossing& left, const EdgeCrossing& right) {
					return Int128::product(left.before, right.after) < Int128::product(right.before, left.after);
				});
			}

			const EdgeCrossing* begin() const { return crossings.data(); }
			const EdgeCrossing* end() const { return crossings.data() + count; }

		  private:
			// The plane through the planet's centre where the first number is the second times the sign. It holds two of the
			// cube's edges.
			struct EdgePlane {
				std::size_t	 first;
				std::size_t	 second;
				std::int64_t sign;
			};

			void addAt(const Planet& planet, const Numbers& from, const Numbers& to, const EdgePlane& plane) {
				const std::int64_t fromSide = from[plane.first] - plane.sign * from[plane.second];
				const std::int64_t toSide = to[plane.first] - plane.sign * to[plane.second];
				if (fromSide == 0 || toSide == 0 || (fromSide < 0) == (toSide < 0)) {
					return;
				}
				const std::int64_t before = std::abs(fromSide);
				const std::int64_t after = std::abs(toSide);
				const auto		   toward = [&](std::size_t axis) {
					return Int128::product(from[axis], after) + Int128::product(to[axis], before);
				};
				const std::size_t third = 3 - plane.first - plane.second;
				const Int128	  across = toward(plane.first);
				const Int128	  along = toward(third);
				const Int128	  size = across.sign() < 0 ? -across : across;
				if (along > size || -along > size) {
					return; // over the middle of a face, where the third number is the largest
				}
				assert(size.sign() > 0);
				const std::int64_t radius = planet.radiusMillimeters();
				Numbers			   spot{};
				spot[plane.first] = across.sign() * radius;
				spot[plane.second] = plane.sign * across.sign() * radius;
				spot[third] = nearestWhole(along * Int128(radius), size);
				crossings[count++] = {before, after, spot};
			}

			std::array<EdgeCrossing, kFaceCount> crossings{};
			std::size_t							 count = 0;
		};

		struct Sheet {
			std::vector<SnapSegment>  segments;
			std::vector<std::int64_t> lines; // which input line each segment is part of
			std::vector<Vec2i64>	  hot;
		};

		using Sheets = std::array<Sheet, kFaceCount>;

		// Puts a piece that lies in one face on that face's sheet. One along an edge lies in two, and either will do, because
		// the sheets share the hot points on their edges.
		bool
		addToSheet(const std::array<Face, kFaceCount>& faces, Sheets& sheets, const Numbers& from, const Numbers& to, std::int64_t line) {
			for (std::size_t index = 0; index < kFaceCount; ++index) {
				const Face& face = faces[index];
				if (face.holds(from) && face.holds(to)) {
					if (from != to) {
						sheets[index].segments.push_back({face.flat(from), face.flat(to)});
						sheets[index].lines.push_back(line);
					}
					return true;
				}
			}
			return false;
		}

		void findHotPoints(const std::array<Face, kFaceCount>& faces, Sheets& sheets) {
			std::vector<Numbers> onEdges;
			for (std::size_t index = 0; index < kFaceCount; ++index) {
				sheets[index].hot = hotPoints(sheets[index].segments);
				const std::int64_t radius = std::abs(faces[index].height);
				for (const Vec2i64& point : sheets[index].hot) {
					if (std::abs(point.x) == radius || std::abs(point.y) == radius) {
						onEdges.push_back(faces[index].numbers(point));
					}
				}
			}
			if (onEdges.empty()) {
				return;
			}
			for (std::size_t index = 0; index < kFaceCount; ++index) {
				std::vector<Vec2i64>& hot = sheets[index].hot;
				if (hot.empty()) {
					continue;
				}
				for (const Numbers& numbers : onEdges) {
					if (faces[index].holds(numbers)) {
						hot.push_back(faces[index].flat(numbers));
					}
				}
				std::sort(hot.begin(), hot.end());
				hot.erase(std::unique(hot.begin(), hot.end()), hot.end());
			}
		}

		struct SourcedLink {
			Place	   from;
			Place	   to;
			LinkSource source;

			auto operator<=>(const SourcedLink&) const = default;
		};

		CutLines merged(std::vector<SourcedLink>& found) {
			std::sort(found.begin(), found.end());
			CutLines out;
			out.sources.reserve(found.size());
			for (const SourcedLink& link : found) {
				if (out.links.empty() || out.links.back().from != link.from || out.links.back().to != link.to) {
					out.links.push_back({.from = link.from, .to = link.to, .firstSource = out.sources.size(), .sourceCount = 0});
				}
				++out.links.back().sourceCount;
				out.sources.push_back(link.source);
			}
			return out;
		}

	} // namespace

	CutLines cutLines(const Planet& planet, std::span<const GroundLine> lines) {
		const std::array<Face, kFaceCount> faces = facesOf(planet);
		Sheets							   sheets;
		for (const GroundLine& line : lines) {
			const Numbers from = numbersOf(line.from);
			const Numbers to = numbersOf(line.to);
			if (!onPlanet(planet, from) || !onPlanet(planet, to)) {
				throw std::invalid_argument("cutLines: a line ends at a place that isn't on this planet");
			}
			if ((Int128::product(from[0], to[0]) + Int128::product(from[1], to[1]) + Int128::product(from[2], to[2])).sign() <= 0) {
				throw std::invalid_argument("cutLines: a line's ends are a quarter of the way round apart or more");
			}
			if (addToSheet(faces, sheets, from, to, line.line)) {
				continue;
			}
			Numbers				  last = from;
			[[maybe_unused]] bool placed = true;
			for (const EdgeCrossing& crossing : EdgeCrossings(planet, from, to)) {
				placed = addToSheet(faces, sheets, last, crossing.spot, line.line) && placed;
				last = crossing.spot;
			}
			placed = addToSheet(faces, sheets, last, to, line.line) && placed;
			assert(placed);
		}
		findHotPoints(faces, sheets);

		std::vector<SourcedLink> found;
		for (std::size_t index = 0; index < kFaceCount; ++index) {
			const Sheet&		sheet = sheets[index];
			const SnappedChains chains = snapToHotPoints(sheet.segments, sheet.hot);
			const auto			placeAt = [&planet, &face = faces[index]](const Vec2i64& point) {
				 const Numbers numbers = face.numbers(point);
				 return placeToward(planet, glm::i64vec3{numbers[0], numbers[1], numbers[2]}); // which leaves it as it is
			};
			for (std::size_t segment = 0; segment < sheet.segments.size(); ++segment) {
				const std::span<const Vec2i64> chain = chains.chain(segment);
				for (std::size_t at = 0; at + 1 < chain.size(); ++at) {
					const Place start = placeAt(chain[at]);
					const Place end = placeAt(chain[at + 1]);
					const bool	forward = start < end;
					found.push_back({forward ? start : end, forward ? end : start, {sheet.lines[segment], forward}});
				}
			}
		}
		return merged(found);
	}

} // namespace geometry::globe
