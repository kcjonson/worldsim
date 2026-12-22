#include "scenes/game/dev/DevCoordinate.h"

#include "scenes/game/dev/DevJson.h"

#include <ecs/World.h>
#include <ecs/components/Location.h>
#include <world/coordinates/WorldGrid.h>
#include <world/planet/PlanetLocator.h>

#include <algorithm>
#include <cassert>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <limits>

namespace world_sim {

	namespace {

		constexpr std::string_view kChunkPrefix = "chunk:";
		constexpr std::string_view kLatLonPrefix = "latlon:";
		constexpr std::string_view kEntityPrefix = "entity:";
		constexpr std::string_view kLanding = "landing";

		std::string notACoordinate(std::string_view text) {
			return "'" + std::string(text) +
				   "' is not a coordinate: give <east>,<south> in metres, optionally followed by @ and an anchor (landing, "
				   "chunk:<sheet>,<column>,<row>, latlon:<latitude>,<longitude>, entity:<id>)";
		}

		// A finite number and nothing else: strtod alone skips leading space and stops at trailing junk.
		std::optional<double> parseNumber(std::string_view text) {
			if (text.empty() || std::isspace(static_cast<unsigned char>(text.front())) != 0) {
				return std::nullopt;
			}
			const std::string owned(text);
			char*			  end = nullptr;
			const double	  value = std::strtod(owned.c_str(), &end);
			if (end != owned.c_str() + owned.size() || !std::isfinite(value)) {
				return std::nullopt;
			}
			return value;
		}

		std::optional<std::int64_t> parseInteger(std::string_view text) {
			if (text.empty() || (std::isdigit(static_cast<unsigned char>(text.front())) == 0 && text.front() != '-')) {
				return std::nullopt;
			}
			const std::string owned(text);
			char*			  end = nullptr;
			errno = 0;
			const long long value = std::strtoll(owned.c_str(), &end, 10);
			if (end != owned.c_str() + owned.size() || errno == ERANGE) {
				return std::nullopt;
			}
			return value;
		}

		std::vector<std::string_view> splitCommas(std::string_view text) {
			std::vector<std::string_view> parts;
			std::size_t					  start = 0;
			while (true) {
				const std::size_t comma = text.find(',', start);
				parts.push_back(text.substr(start, comma == std::string_view::npos ? std::string_view::npos : comma - start));
				if (comma == std::string_view::npos) {
					return parts;
				}
				start = comma + 1;
			}
		}

		std::optional<glm::dvec2> parseOffset(std::string_view text) {
			const std::vector<std::string_view> parts = splitCommas(text);
			if (parts.size() != 2) {
				return std::nullopt;
			}
			const std::optional<double> east = parseNumber(parts[0]);
			const std::optional<double> south = parseNumber(parts[1]);
			if (!east || !south) {
				return std::nullopt;
			}
			return glm::dvec2(*east, *south);
		}

		const char* sheetName(world::Sheet sheet) {
			switch (sheet) {
				case world::Sheet::Main:
					return "main";
				case world::Sheet::North:
					return "north";
				case world::Sheet::South:
					return "south";
			}
			return "main";
		}

		std::optional<world::Sheet> parseSheet(std::string_view text) {
			for (const world::Sheet sheet : {world::Sheet::Main, world::Sheet::North, world::Sheet::South}) {
				if (text == sheetName(sheet)) {
					return sheet;
				}
			}
			return std::nullopt;
		}

		// An anchor, or the reason it is not one.
		std::optional<DevAnchor> parseAnchor(std::string_view text, std::string& error) {
			DevAnchor anchor;
			if (text == kLanding) {
				return anchor;
			}
			if (text.starts_with(kChunkPrefix)) {
				const std::vector<std::string_view> parts = splitCommas(text.substr(kChunkPrefix.size()));
				const std::optional<world::Sheet>	sheet = parts.size() == 3 ? parseSheet(parts[0]) : std::nullopt;
				const std::optional<std::int64_t>	column = parts.size() == 3 ? parseInteger(parts[1]) : std::nullopt;
				const std::optional<std::int64_t>	row = parts.size() == 3 ? parseInteger(parts[2]) : std::nullopt;
				constexpr std::int64_t				kLeast = std::numeric_limits<std::int32_t>::min();
				constexpr std::int64_t				kMost = std::numeric_limits<std::int32_t>::max();
				if (!sheet || !column || !row || *column < kLeast || *column > kMost || *row < kLeast || *row > kMost) {
					error = "'" + std::string(text) + "' is not a chunk: give chunk:<main|north|south>,<column>,<row> in whole numbers";
					return std::nullopt;
				}
				anchor.kind = DevAnchor::Kind::Chunk;
				anchor.chunk = world::ChunkCoordinate(*sheet, static_cast<std::int32_t>(*column), static_cast<std::int32_t>(*row));
				return anchor;
			}
			if (text.starts_with(kLatLonPrefix)) {
				const std::optional<glm::dvec2> degrees = parseOffset(text.substr(kLatLonPrefix.size()));
				if (!degrees || std::abs(degrees->x) > 90.0 || std::abs(degrees->y) > 180.0) {
					error = "'" + std::string(text) + "' is not a latitude and longitude: give latlon:<-90 to 90>,<-180 to 180> in degrees";
					return std::nullopt;
				}
				anchor.kind = DevAnchor::Kind::LatLon;
				anchor.latitude = degrees->x;
				anchor.longitude = degrees->y;
				return anchor;
			}
			if (text.starts_with(kEntityPrefix)) {
				const std::optional<std::int64_t> id = parseInteger(text.substr(kEntityPrefix.size()));
				if (!id || *id <= 0) {
					error = "'" + std::string(text) + "' is not an entity: give entity:<id>";
					return std::nullopt;
				}
				anchor.kind = DevAnchor::Kind::Entity;
				anchor.entity = static_cast<ecs::EntityID>(*id);
				return anchor;
			}
			error = notACoordinate(text);
			return std::nullopt;
		}

		// Fixed to the nanometre, a point's resolution, without trailing zeros; -0 as 0.
		std::string doubleText(double value) {
			std::string text = std::format("{:.9f}", value);
			text.erase(text.find_last_not_of('0') + 1);
			if (text.back() == '.') {
				text.pop_back();
			}
			return text == "-0" ? "0" : text;
		}

	} // namespace

	DevCoordinateParse parseDevCoordinate(std::string_view text) {
		const std::size_t at = text.find('@');
		const bool		  anchorOnly = at == std::string_view::npos && !text.empty() && std::isalpha(static_cast<unsigned char>(text.front())) != 0;
		DevCoordinate	  coordinate;
		if (at != std::string_view::npos || anchorOnly) {
			std::string						error;
			const std::optional<DevAnchor> anchor = parseAnchor(anchorOnly ? text : text.substr(at + 1), error);
			if (!anchor) {
				return {.error = error};
			}
			coordinate.anchor = *anchor;
			if (anchorOnly) {
				return {.coordinate = coordinate};
			}
		}
		const std::optional<glm::dvec2> offset = parseOffset(text.substr(0, at));
		if (!offset) {
			return {.error = notACoordinate(text)};
		}
		coordinate.offsetMeters = *offset;
		return {.coordinate = coordinate};
	}

	std::string devChunkText(world::ChunkCoordinate chunk) {
		return std::string(kChunkPrefix) + sheetName(chunk.sheet()) + "," + std::to_string(chunk.column()) + "," + std::to_string(chunk.row());
	}

	std::string devCoordinateText(const DevCoordinate& coordinate) {
		std::string anchor;
		switch (coordinate.anchor.kind) {
			case DevAnchor::Kind::Landing:
				break;
			case DevAnchor::Kind::Chunk:
				anchor = devChunkText(coordinate.anchor.chunk);
				break;
			case DevAnchor::Kind::LatLon:
				anchor = std::string(kLatLonPrefix) + doubleText(coordinate.anchor.latitude) + "," + doubleText(coordinate.anchor.longitude);
				break;
			case DevAnchor::Kind::Entity:
				anchor = std::string(kEntityPrefix) + std::to_string(coordinate.anchor.entity);
				break;
		}
		const bool		  noOffset = coordinate.offsetMeters == glm::dvec2(0.0);
		const std::string offset = doubleText(coordinate.offsetMeters.x) + "," + doubleText(coordinate.offsetMeters.y);
		if (anchor.empty()) {
			return offset;
		}
		return noOffset ? anchor : offset + "@" + anchor;
	}

	EntityPlace entityLocations(const ecs::World& world) {
		return [&world](ecs::EntityID entity) -> std::optional<world::WorldPoint> {
			const auto* location = world.isAlive(entity) ? world.getComponent<ecs::Location>(entity) : nullptr;
			return location != nullptr ? std::optional(location->point) : std::nullopt;
		};
	}

	DevPoint resolveDevCoordinate(const DevCoordinate& coordinate, const EntityPlace& entityPlace) {
		const world::WorldGrid& grid = world::WorldGrid::active();
		world::WorldPoint		anchor = devLandingPoint();
		switch (coordinate.anchor.kind) {
			case DevAnchor::Kind::Landing:
				break;
			case DevAnchor::Kind::Chunk:
				if (!grid.contains(coordinate.anchor.chunk)) {
					return {.error = devCoordinateText({.anchor = coordinate.anchor}) + " is not a chunk of the world's grid"};
				}
				anchor = world::WorldPoint(coordinate.anchor.chunk, glm::dvec2(0.0));
				break;
			case DevAnchor::Kind::LatLon:
				// The sheets are laid by their width, so where a place is on them is the same whatever radius it is read at.
				anchor = world::pointAt(grid, 1.0, {.latDeg = coordinate.anchor.latitude, .lonDeg = coordinate.anchor.longitude});
				break;
			case DevAnchor::Kind::Entity: {
				const std::optional<world::WorldPoint> place =
					entityPlace ? entityPlace(coordinate.anchor.entity) : std::optional<world::WorldPoint>{};
				if (!place) {
					return {.error = "entity #" + std::to_string(coordinate.anchor.entity) + " does not exist or has no place"};
				}
				anchor = *place;
				break;
			}
		}
		const glm::dvec2 offset = grid.northUpTurn(anchor).applied(coordinate.offsetMeters);
		const double	 reachMeters = static_cast<double>(grid.homeReachNanometers()) * 1e-9;
		if (grid.leaves(anchor, offset) && std::max(std::abs(offset.x), std::abs(offset.y)) > reachMeters) {
			return {.error = devCoordinateText(coordinate) + " crosses a join line too far from its anchor to be measured"};
		}
		const world::WorldPoint point = grid.step(anchor, offset).point;
		if (point.sheet() != world::Sheet::Main) {
			return {
				.error = devCoordinateText(coordinate) + " is past the edge of the main sheet, on a polar cap, where nothing can stand yet"
			};
		}
		return {.point = point};
	}

	DevPoint parseDevPoint(std::string_view text, const EntityPlace& entityPlace) {
		const DevCoordinateParse parsed = parseDevCoordinate(text);
		if (!parsed.coordinate) {
			return {.error = parsed.error};
		}
		return resolveDevCoordinate(*parsed.coordinate, entityPlace);
	}

	DevPoints parseDevPoints(std::string_view text, const EntityPlace& entityPlace) {
		DevPoints	answer;
		std::size_t start = 0;
		while (start <= text.size()) {
			const std::size_t	   semicolon = text.find(';', start);
			const std::string_view item = text.substr(start, semicolon == std::string_view::npos ? std::string_view::npos : semicolon - start);
			if (!item.empty()) {
				DevPoint point = parseDevPoint(item, entityPlace);
				if (!point.point) {
					return {.error = std::move(point.error)};
				}
				answer.points.push_back(*point.point);
			}
			if (semicolon == std::string_view::npos) {
				break;
			}
			start = semicolon + 1;
		}
		return answer;
	}

	namespace {
		const DevLanding* activeLanding = nullptr;
	} // namespace

	DevLanding::DevLanding(world::WorldPoint landing)
		: landing(landing),
		  previous(activeLanding) {
		activeLanding = this;
	}

	DevLanding::~DevLanding() {
		assert(activeLanding == this && "dev landings end in the reverse order they began");
		activeLanding = previous;
	}

	world::WorldPoint devLandingPoint() {
		return activeLanding != nullptr ? activeLanding->landing : world::WorldPoint{};
	}

	world::WorldPoint devPointFromLanding(glm::dvec2 eastSouthMeters) {
		return devLandingPoint() + eastSouthMeters;
	}

	glm::dvec2 devMetersFromLanding(world::WorldPoint point) {
		return world::offsetExact(devLandingPoint(), point);
	}

	std::string devPointJson(world::WorldPoint point) {
		const world::ChunkCoordinate chunk = point.chunk();
		const glm::dvec2			 inChunk = point.metersInChunk();
		const glm::dvec2			 fromLanding = devMetersFromLanding(point);
		return std::string("{\"sheet\":\"") + sheetName(point.sheet()) + "\",\"chunk\":[" + std::to_string(chunk.column()) + "," +
			   std::to_string(chunk.row()) + "],\"inChunk\":[" + jsonNumber(inChunk.x) + "," + jsonNumber(inChunk.y) + "],\"fromLanding\":[" +
			   doubleText(fromLanding.x) + "," + doubleText(fromLanding.y) + "]}";
	}

	std::string pointCountRefusal(const std::string& verb, std::size_t least, std::size_t got) {
		if (got >= least) {
			return {};
		}
		return verb + ": pts needs at least " + std::to_string(least) + " 'x,y' pairs (got " + std::to_string(got) + ")";
	}

} // namespace world_sim
