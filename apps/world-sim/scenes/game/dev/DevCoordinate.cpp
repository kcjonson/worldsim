#include "scenes/game/dev/DevCoordinate.h"

#include "scenes/game/dev/DevJson.h"

#include <ecs/World.h>
#include <ecs/components/Location.h>
#include <world/coordinates/WorldGrid.h>

#include <algorithm>
#include <array>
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
				   "chunk:<band>,<number>, latlon:<latitude>,<longitude>, entity:<id>)";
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

		std::string chunkAnchorText(std::int32_t band, std::int32_t number) {
			return std::string(kChunkPrefix) + std::to_string(band) + "," + std::to_string(number);
		}

		// An anchor, or the reason it is not one.
		std::optional<DevAnchor> parseAnchor(std::string_view text, std::string& error) {
			DevAnchor anchor;
			if (text == kLanding) {
				return anchor;
			}
			if (text.starts_with(kChunkPrefix)) {
				const std::vector<std::string_view> parts = splitCommas(text.substr(kChunkPrefix.size()));
				const std::optional<std::int64_t>	band = parts.size() == 2 ? parseInteger(parts[0]) : std::nullopt;
				const std::optional<std::int64_t>	number = parts.size() == 2 ? parseInteger(parts[1]) : std::nullopt;
				constexpr std::int64_t				kLeast = std::numeric_limits<std::int32_t>::min();
				constexpr std::int64_t				kMost = std::numeric_limits<std::int32_t>::max();
				if (!band || !number || *band < kLeast || *band > kMost || *number < kLeast || *number > kMost) {
					error = "'" + std::string(text) + "' is not a chunk: give chunk:<band>,<number> in whole numbers";
					return std::nullopt;
				}
				anchor.kind = DevAnchor::Kind::Chunk;
				anchor.band = static_cast<std::int32_t>(*band);
				anchor.number = static_cast<std::int32_t>(*number);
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
		return chunkAnchorText(chunk.band, chunk.number);
	}

	std::string devCoordinateText(const DevCoordinate& coordinate) {
		std::string anchor;
		switch (coordinate.anchor.kind) {
			case DevAnchor::Kind::Landing:
				break;
			case DevAnchor::Kind::Chunk:
				anchor = chunkAnchorText(coordinate.anchor.band, coordinate.anchor.number);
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
			case DevAnchor::Kind::Chunk: {
				const std::optional<world::ChunkCoordinate> chunk = grid.chunkNamed(coordinate.anchor.band, coordinate.anchor.number);
				if (!chunk) {
					return {.error = devCoordinateText({.anchor = coordinate.anchor}) + " is not a chunk of the world's grid"};
				}
				anchor = world::WorldPoint::fromMiddle(*chunk);
				break;
			}
			case DevAnchor::Kind::LatLon:
				anchor = geometry::globe::placeAtLatitudeLongitude(grid.planet(), coordinate.anchor.latitude, coordinate.anchor.longitude);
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
		if (glm::length(coordinate.offsetMeters) >= grid.widestSearchMeters()) {
			return {.error = devCoordinateText(coordinate) + " is too far from its anchor"};
		}
		return {.point = anchor + coordinate.offsetMeters};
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

	DevRect parseDevRect(std::string_view text, const EntityPlace& entityPlace) {
		const std::size_t					at = text.find('@');
		const std::vector<std::string_view> parts = splitCommas(text.substr(0, at));
		std::array<double, 4>				sides{};
		bool								wellFormed = parts.size() == sides.size();
		for (std::size_t side = 0; wellFormed && side < sides.size(); ++side) {
			const std::optional<double> value = parseNumber(parts[side]);
			wellFormed = value.has_value();
			sides[side] = value.value_or(0.0);
		}
		if (!wellFormed) {
			return {.error = "'" + std::string(text) + "' is not a rectangle: give x0,y0,x1,y1 in metres, optionally followed by @ and an anchor"};
		}
		DevCoordinate corner;
		if (at != std::string_view::npos) {
			std::string						error;
			const std::optional<DevAnchor> anchor = parseAnchor(text.substr(at + 1), error);
			if (!anchor) {
				return {.error = error};
			}
			corner.anchor = *anchor;
		}
		DevRect rect{.low = {std::min(sides[0], sides[2]), std::min(sides[1], sides[3])}, .high = {std::max(sides[0], sides[2]), std::max(sides[1], sides[3])}};
		for (const glm::dvec2 offset : {rect.low, {rect.high.x, rect.low.y}, rect.high, {rect.low.x, rect.high.y}}) {
			corner.offsetMeters = offset;
			const DevPoint point = resolveDevCoordinate(corner, entityPlace);
			if (!point.point) {
				return {.error = point.error};
			}
			rect.corners.push_back(*point.point);
		}
		return rect;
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
		const world::WorldPoint landing = devLandingPoint();
		const glm::dvec2		meters = world::offsetExact(landing, point);
		// No offset reaches the planet's far half: the way there and how far it is.
		return std::isfinite(meters.x) && std::isfinite(meters.y) ? meters : world::directionTo(landing, point) * world::distanceMeters(landing, point);
	}

	std::string devMetersJson(world::WorldPoint point) {
		if (!point.isSomewhere()) {
			return "null";
		}
		const glm::vec2 meters(devMetersFromLanding(point));
		return std::format("[{:g},{:g}]", meters.x, meters.y);
	}

	std::string devPointJson(world::WorldPoint point) {
		const world::ChunkCoordinate chunk = point.chunk();
		const glm::dvec2			 inChunk = point.metersFromMiddle();
		const glm::dvec2			 fromLanding = devMetersFromLanding(point);
		return "{\"chunk\":[" + std::to_string(chunk.band) + "," + std::to_string(chunk.number) + "],\"fromChunkMiddle\":[" + jsonNumber(inChunk.x) + "," + jsonNumber(inChunk.y) + "],\"fromLanding\":[" +
			   doubleText(fromLanding.x) + "," + doubleText(fromLanding.y) + "]}";
	}

	std::string pointCountRefusal(const std::string& verb, std::size_t least, std::size_t got) {
		if (got >= least) {
			return {};
		}
		return verb + ": pts needs at least " + std::to_string(least) + " 'x,y' pairs (got " + std::to_string(got) + ")";
	}

} // namespace world_sim
