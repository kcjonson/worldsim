#include "Cutting.h"

#include "../arrangement/SnapRounding.h"
#include "../core/NearestWhole.h"
#include "PlaceNumbers.h"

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
			std::vector<SnapSegment>   segments;
			std::vector<std::uint32_t> lines; // which of the lines given each segment is part of
			std::vector<Vec2i64>	   hot;
		};

		using Sheets = std::array<Sheet, kFaceCount>;

		// Puts a piece that lies in one face on that face's sheet. One along an edge lies in two, and either will do, because
		// the sheets share the hot points on their edges.
		bool
		addToSheet(const std::array<Face, kFaceCount>& faces, Sheets& sheets, const Numbers& from, const Numbers& to, std::uint32_t line) {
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

		Sheets sheetsOf(const Planet& planet, const std::array<Face, kFaceCount>& faces, std::span<const GroundLine> lines) {
			Sheets sheets;
			for (std::uint32_t line = 0; line < lines.size(); ++line) {
				const Numbers from = numbersOf(lines[line].from);
				const Numbers to = numbersOf(lines[line].to);
				if (!onPlanet(planet, from) || !onPlanet(planet, to)) {
					throw std::invalid_argument("cutLines: a line ends at a place that isn't on this planet");
				}
				if ((Int128::product(from[0], to[0]) + Int128::product(from[1], to[1]) + Int128::product(from[2], to[2])).sign() <= 0) {
					throw std::invalid_argument("cutLines: a line's ends are a quarter of the way round apart or more");
				}
				if (addToSheet(faces, sheets, from, to, line)) {
					continue;
				}
				Numbers				  last = from;
				[[maybe_unused]] bool placed = true;
				for (const EdgeCrossing& crossing : EdgeCrossings(planet, from, to)) {
					placed = addToSheet(faces, sheets, last, crossing.spot, line) && placed;
					last = crossing.spot;
				}
				placed = addToSheet(faces, sheets, last, to, line) && placed;
				assert(placed);
			}
			return sheets;
		}

		void findHotPoints(const std::array<Face, kFaceCount>& faces, Sheets& sheets, const Sheets& standing) {
			std::vector<Numbers> onEdges;
			for (std::size_t index = 0; index < kFaceCount; ++index) {
				sheets[index].hot = hotPoints(sheets[index].segments, standing[index].segments);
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
				if (hot.empty() && standing[index].segments.empty()) {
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

		// The hot points of all the sheets as places, sorted, each once.
		struct HotPlaces {
			std::vector<Place>								   places;
			std::array<std::vector<std::uint32_t>, kFaceCount> ofSheet; // for each of a sheet's hot points, which place it is
		};

		HotPlaces placesOf(const std::array<Face, kFaceCount>& faces, const Sheets& sheets) {
			struct Found {
				Place		  place;
				std::uint32_t sheet;
				std::uint32_t hot;
			};
			std::vector<Found> found;
			HotPlaces		   out;
			for (std::uint32_t index = 0; index < kFaceCount; ++index) {
				const std::vector<Vec2i64>& hot = sheets[index].hot;
				out.ofSheet[index].resize(hot.size());
				found.reserve(found.size() + hot.size());
				for (std::uint32_t at = 0; at < hot.size(); ++at) {
					const Numbers numbers = faces[index].numbers(hot[at]); // on the face, so a place as they are
					found.push_back({{numbers[0], numbers[1], numbers[2]}, index, at});
				}
			}
			// One sheet's are often in order already.
			if (!std::ranges::is_sorted(found, {}, &Found::place)) {
				std::ranges::sort(found, {}, &Found::place);
			}
			out.places.reserve(found.size());
			for (const Found& at : found) {
				if (out.places.empty() || out.places.back() != at.place) {
					out.places.push_back(at.place);
				}
				out.ofSheet[at.sheet][at.hot] = static_cast<std::uint32_t>(out.places.size() - 1);
			}
			return out;
		}

		struct SourcedLink {
			std::uint32_t from;
			std::uint32_t to;
			LinkSource	  source;

			auto operator<=>(const SourcedLink&) const = default;
		};

		// Sorted. Few links leave any one place, so they are dealt out by that first.
		std::vector<SourcedLink> sortedLinks(const std::vector<SourcedLink>& found, std::size_t placeCount) {
			std::vector<std::size_t> starts(placeCount + 1, 0);
			for (const SourcedLink& link : found) {
				++starts[link.from + 1];
			}
			for (std::size_t place = 0; place < placeCount; ++place) {
				starts[place + 1] += starts[place];
			}
			std::vector<std::size_t> ends(starts.begin(), starts.end() - 1);
			std::vector<SourcedLink> out(found.size());
			for (const SourcedLink& link : found) {
				out[ends[link.from]++] = link;
			}
			for (std::size_t place = 0; place < placeCount; ++place) {
				std::ranges::sort(std::span(out).subspan(starts[place], ends[place] - starts[place]));
			}
			return out;
		}

	} // namespace

	IndexedCutLines cutLinesIndexed(const Planet& planet, std::span<const GroundLine> lines) {
		const std::array<Face, kFaceCount> faces = facesOf(planet);
		Sheets							   sheets = sheetsOf(planet, faces, lines);
		findHotPoints(faces, sheets, {});

		HotPlaces				 hot = placesOf(faces, sheets);
		std::vector<SourcedLink> found;
		for (std::size_t index = 0; index < kFaceCount; ++index) {
			const Sheet& sheet = sheets[index];
			if (sheet.segments.empty()) {
				continue;
			}
			const SnappedChains				  chains = snapToHotPoints(sheet.segments, sheet.hot);
			const std::vector<std::uint32_t>& placeOf = hot.ofSheet[index];
			found.reserve(found.size() + chains.points.size());
			for (std::size_t segment = 0; segment < sheet.segments.size(); ++segment) {
				const std::span<const std::uint32_t> chain = chains.chain(segment);
				for (std::size_t at = 0; at + 1 < chain.size(); ++at) {
					const std::uint32_t start = placeOf[chain[at]];
					const std::uint32_t end = placeOf[chain[at + 1]];
					found.push_back({std::min(start, end), std::max(start, end), {lines[sheet.lines[segment]].line, start < end}});
				}
			}
		}

		IndexedCutLines out{.places = std::move(hot.places), .links = {}, .sources = {}};
		out.links.reserve(found.size());
		out.sources.reserve(found.size());
		for (const SourcedLink& link : sortedLinks(found, out.places.size())) {
			if (out.links.empty() || out.links.back().from != link.from || out.links.back().to != link.to) {
				out.links.push_back({.from = link.from, .to = link.to, .firstSource = out.sources.size(), .sourceCount = 0});
			}
			++out.links.back().sourceCount;
			out.sources.push_back(link.source);
		}
		return out;
	}

	CutLines cutLines(const Planet& planet, std::span<const GroundLine> lines) {
		IndexedCutLines cut = cutLinesIndexed(planet, lines);
		CutLines		out{.links = {}, .sources = std::move(cut.sources)};
		out.links.reserve(cut.links.size());
		for (const IndexedLink& link : cut.links) {
			out.links.push_back({cut.places[link.from], cut.places[link.to], link.firstSource, link.sourceCount});
		}
		return out;
	}

	AddedLines
	addLines(const Planet& planet, std::span<const GroundLine> fresh, std::span<const GroundLine> standing, std::span<const Place> cutAt) {
		const std::array<Face, kFaceCount> faces = facesOf(planet);
		Sheets							   sheets = sheetsOf(planet, faces, fresh);
		const Sheets					   standingSheets = sheetsOf(planet, faces, standing);
		findHotPoints(faces, sheets, standingSheets);

		struct Run {
			std::uint32_t line;
			std::uint32_t sheet;
			std::uint32_t segment;
		};
		using Chains = std::array<SnappedChains, kFaceCount>;
		const auto snapped = [&](const Sheets& on, Chains& chains) {
			std::vector<Run> runs;
			for (std::uint32_t index = 0; index < kFaceCount; ++index) {
				if (!on[index].segments.empty()) {
					chains[index] = snapToHotPoints(on[index].segments, sheets[index].hot);
				}
				for (std::uint32_t segment = 0; segment < on[index].segments.size(); ++segment) {
					runs.push_back({on[index].lines[segment], index, segment});
				}
			}
			std::ranges::stable_sort(runs, {}, &Run::line);
			return runs;
		};
		const auto placeAt = [&](const Run& run, std::uint32_t hot) {
			const Numbers numbers = faces[run.sheet].numbers(sheets[run.sheet].hot[hot]);
			return Place{numbers[0], numbers[1], numbers[2]};
		};

		AddedLines out;
		Chains	   chains;
		for (const Run& run : snapped(standingSheets, chains)) {
			out.standing.starts.resize(run.line + 1, out.standing.places.size());
			for (const std::uint32_t hot : chains[run.sheet].chain(run.segment)) {
				out.standing.places.push_back(placeAt(run, hot));
			}
		}
		out.standing.starts.resize(standing.size() + 1, out.standing.places.size());

		for (std::size_t index = 0; index < kFaceCount; ++index) {
			std::vector<Vec2i64>& hot = sheets[index].hot;
			if (sheets[index].segments.empty()) {
				continue;
			}
			for (const Place& place : cutAt) {
				if (const Numbers numbers = numbersOf(place); faces[index].holds(numbers)) {
					hot.push_back(faces[index].flat(numbers));
				}
			}
			std::ranges::sort(hot);
			hot.erase(std::ranges::unique(hot).begin(), hot.end());
		}
		std::vector<Run> runs = snapped(sheets, chains);
		for (auto next = runs.begin(); next != runs.end();) {
			const std::uint32_t line = next->line;
			out.fresh.starts.resize(line + 1, out.fresh.places.size());
			out.fresh.places.push_back(fresh[line].from);
			// A line in several pieces lies on several sheets, each piece starting where one of the others ends.
			const auto end = std::find_if(next, runs.end(), [&](const Run& run) { return run.line != line; });
			for (; next != end; ++next) {
				const auto from = std::find_if(next, end, [&](const Run& run) {
					return placeAt(run, chains[run.sheet].chain(run.segment).front()) == out.fresh.places.back();
				});
				assert(from != end);
				std::iter_swap(next, from);
				for (const std::uint32_t hot : chains[next->sheet].chain(next->segment).subspan(1)) {
					out.fresh.places.push_back(placeAt(*next, hot));
				}
			}
			assert(out.fresh.places.back() == fresh[line].to);
		}
		out.fresh.starts.resize(fresh.size() + 1, out.fresh.places.size());
		return out;
	}

} // namespace geometry::globe
