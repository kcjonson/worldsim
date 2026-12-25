#include "GroundChunks.h"

#include <globe/PlacePredicates.h>

#include <algorithm>
#include <cassert>
#include <cmath>

namespace world::globe {

	using geometry::globe::Place;
	using geometry::globe::Side;

	namespace {

		constexpr std::int64_t kFewestChunks = 3;

	} // namespace

	GroundChunks::GroundChunks(const geometry::globe::Planet& planet)
		: groundMesh(planet),
		  southBand(bandOfRow(groundMesh.rows().southPole())),
		  northBand(bandOfRow(groundMesh.rows().northPole() - 1)) {
		counts.reserve(static_cast<std::size_t>(northBand - southBand + 1));
		for (std::int32_t band = southBand; band <= northBand; ++band) {
			const std::int64_t points = groundMesh.rows().pointsIn((firstRow(band) + lastRow(band)) / 2);
			counts.push_back(static_cast<std::int32_t>(std::max(kFewestChunks, (points + kBandRows / 2) / kBandRows)));
		}
	}

	std::int32_t GroundChunks::bandOfRow(std::int64_t row) const {
		return static_cast<std::int32_t>(geometry::floorDiv(row, kBandRows));
	}

	std::int64_t GroundChunks::firstRow(std::int32_t band) const {
		return std::max(band * kBandRows, groundMesh.rows().southPole());
	}

	std::int64_t GroundChunks::lastRow(std::int32_t band) const {
		return std::min((band + 1) * kBandRows, groundMesh.rows().northPole());
	}

	Meridian GroundChunks::westSide(ChunkName name) const {
		return {.part = name.number, .whole = chunksIn(name.band)};
	}

	Meridian GroundChunks::eastSide(ChunkName name) const {
		return {.part = name.number + std::int64_t{1}, .whole = chunksIn(name.band)};
	}

	ChunkName GroundChunks::chunkAt(const Place& place) const {
		if (place.x == 0 && place.y == 0) {
			return {.band = place.z > 0 ? northBand : southBand, .number = 0};
		}
		// The exact tests work out points of the mesh, which takes thirty times as long as all the rest. The rough spot settles
		// it for all but the few places within a metre or so of a border.
		const RoughSpot rough = roughSpot(groundMesh.rows().radiusMeters(), glm::dvec3(directionOf(place)));
		std::int32_t	band = bandOfRow(groundMesh.rows().rowsRound(rough.northMeters).row);
		if (!groundMesh.isNorthOf(firstRow(band), place, rough)) {
			--band;
		} else if (band < northBand && groundMesh.isNorthOf(lastRow(band), place, rough)) {
			++band;
		}

		const std::int64_t count = chunksIn(band);
		const double	   turn = rough.turn;
		const double	   chunksEast = turn * static_cast<double>(count);
		auto			   number = static_cast<std::int64_t>(chunksEast);
		// No row of the band has fewer points: from one row to the next they change by 2 pi at most, over half a band here, and
		// the count was rounded. A side is never more than half a step off its meridian.
		const auto	 fewestPoints = static_cast<double>((count - 4) * kBandRows);
		const double intoChunk = chunksEast - static_cast<double>(number);
		if (std::min(intoChunk, 1.0 - intoChunk) * fewestPoints > static_cast<double>(count)) {
			return {.band = band, .number = static_cast<std::int32_t>(number)};
		}

		const std::int64_t	  row = groundMesh.rowUnder(place);
		const GroundMesh::Row south = groundMesh.row(row);
		const GroundMesh::Row north = groundMesh.row(row + 1);
		// A side's points are half a step off its meridian at most, and one at a pole not at all. The rest is for the rough spot.
		const std::int64_t fewest = south.points() == 1	  ? north.points()
									: north.points() == 1 ? south.points()
														  : std::min(south.points(), north.points());
		const double	   mostAside = 0.6 / static_cast<double>(fewest) + 1.0e-8;
		const Place		   pole(0, 0, groundMesh.planet().radiusMillimeters());
		const auto		   isEastOf = [&](std::int64_t side) {
			const Meridian meridian{.part = side, .whole = count};
			const double   laps = turn - static_cast<double>(side) / static_cast<double>(count);
			const double   aside = laps - std::round(laps);
			if (std::abs(aside) > mostAside) {
				return aside > 0.0;
			}
			const Place from = placeToward(groundMesh.planet(), south.spot(meridian.nearestPoint(south.points())));
			const Place to = placeToward(groundMesh.planet(), north.spot(meridian.nearestPoint(north.points())));
			// The side goes no further round than between its two points. Its line goes on past them, and beside a pole soon has
			// ground on its other hand that the side doesn't.
			const Side ofFrom = sideOf(from, pole, place);
			if (ofFrom != Side::On && ofFrom == sideOf(to, pole, place)) {
				return ofFrom == Side::Right;
			}
			return sideOf(from, to, place) != Side::Left;
		};
		if (!isEastOf(number)) {
			do {
				--number;
			} while (!isEastOf(number));
		} else {
			while (isEastOf(number + 1)) {
				++number;
			}
		}
		return {.band = band, .number = static_cast<std::int32_t>((number + count) % count)};
	}

	std::vector<ChunkName> GroundChunks::neighbours(ChunkName name) const {
		std::vector<ChunkName> out;
		const auto			   add = [&](std::int32_t band, std::int64_t number) {
			const std::int64_t count = chunksIn(band);
			const ChunkName	   other{.band = band, .number = static_cast<std::int32_t>((number % count + count) % count)};
			if (other != name) {
				out.push_back(other);
			}
		};
		add(name.band, name.number - 1);
		add(name.band, name.number + 1);

		const Meridian west = westSide(name);
		const Meridian east = eastSide(name);
		const auto	   addAlong = [&](std::int64_t row, std::int32_t band) {
			const std::int64_t points = groundMesh.rows().pointsIn(row);
			const std::int64_t count = chunksIn(band);
			const std::int64_t from = west.nearestPoint(points);
			const std::int64_t to = east.nearestPoint(points);
			const auto		   side = [&](std::int64_t number) {
				return Meridian{.part = number, .whole = count}.nearestPoint(points);
			};
			std::int64_t number = geometry::floorDiv(name.number * count, west.whole);
			while (side(number) >= from) {
				--number;
			}
			for (; side(number) <= to; ++number) {
				if (side(number + 1) >= from) {
					add(band, number);
				}
			}
		};
		if (name.band > southBand) {
			addAlong(firstRow(name.band), name.band - 1);
		}
		if (name.band < northBand) {
			addAlong(lastRow(name.band), name.band + 1);
		}
		std::ranges::sort(out);
		out.erase(std::ranges::unique(out).begin(), out.end());
		return out;
	}

	std::set<ChunkName> GroundChunks::reachedFrom(std::set<ChunkName> chunks, const std::function<bool(ChunkName)>& goesOn) const {
		std::vector<ChunkName> waiting(chunks.begin(), chunks.end());
		while (!waiting.empty()) {
			const ChunkName name = waiting.back();
			waiting.pop_back();
			for (const ChunkName& beside : neighbours(name)) {
				if (!chunks.contains(beside) && goesOn(beside)) {
					chunks.insert(beside);
					waiting.push_back(beside);
				}
			}
		}
		return chunks;
	}

	std::vector<MeshPoint> GroundChunks::border(ChunkName name) const {
		const Meridian		   west = westSide(name);
		const Meridian		   east = eastSide(name);
		const std::int64_t	   south = firstRow(name.band);
		const std::int64_t	   north = lastRow(name.band);
		std::vector<MeshPoint> out;
		out.reserve(static_cast<std::size_t>(5 * kBandRows));
		const auto add = [&](std::int64_t row, std::int64_t index, std::int64_t points) {
			out.push_back({.row = row, .index = index % points});
		};

		std::int64_t points = groundMesh.rows().pointsIn(south);
		for (std::int64_t index = west.nearestPoint(points); index < east.nearestPoint(points); ++index) {
			add(south, index, points);
		}
		for (std::int64_t row = south; row < north; ++row) {
			points = groundMesh.rows().pointsIn(row);
			add(row, east.nearestPoint(points), points);
		}
		points = groundMesh.rows().pointsIn(north);
		for (std::int64_t index = east.nearestPoint(points); index > west.nearestPoint(points); --index) {
			add(north, index, points);
		}
		for (std::int64_t row = north; row > south; --row) {
			points = groundMesh.rows().pointsIn(row);
			add(row, west.nearestPoint(points), points);
		}
		return out;
	}

	MeshWindow GroundChunks::window(ChunkName name, std::int64_t margin) const {
		const RowLattice&  rows = groundMesh.rows();
		const Meridian	   west = westSide(name);
		const Meridian	   east = eastSide(name);
		const std::int64_t reach = margin == 0 ? 0 : margin + 2;
		const std::int64_t south = std::max(firstRow(name.band) - reach, rows.southPole());
		const std::int64_t north = std::min(lastRow(name.band) + reach, rows.northPole());

		std::vector<MeshWindow::Run> runs;
		runs.reserve(static_cast<std::size_t>(north - south + 1));
		for (std::int64_t row = south; row <= north; ++row) {
			const std::int64_t points = rows.pointsIn(row);
			std::int64_t	   first = west.nearestPoint(points);
			std::int64_t	   count = east.nearestPoint(points) - first + 1;
			if (margin > 0) {
				// This near a pole, across it is near too. Further off, the straight way is at most pi / 2 shorter.
				const bool		   overPole = rows.northPole() - row <= reach || row - rows.southPole() <= reach;
				const std::int64_t aside = overPole ? points : 2 * reach;
				first -= aside;
				count += 2 * aside;
			}
			runs.push_back({.first = first, .count = std::min(count, points), .points = points});
		}
		return {south, std::move(runs)};
	}

	geometry::globe::Frame GroundChunks::frame(ChunkName name) const {
		const std::int64_t row = (firstRow(name.band) + lastRow(name.band)) / 2;
		const Meridian	   middle{.part = 2 * std::int64_t{name.number} + 1, .whole = 2 * std::int64_t{chunksIn(name.band)}};
		const Place		   origin = groundMesh.place({.row = row, .index = middle.nearestPoint(groundMesh.rows().pointsIn(row))});
		return {groundMesh.planet(), origin};
	}

} // namespace world::globe
