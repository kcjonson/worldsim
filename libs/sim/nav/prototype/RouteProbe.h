#pragma once

#include "CountryMap.h"
#include "Play.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

// Why one route came out as it did (WOR-1844). None of it is a check, and none of it reads a width to judge a way by.

namespace prototype {

	// Plays a case with everything finished at every tick, on one of InPlaceMesh's modes, and measures every answer against the
	// outlines as they were asked for, by plain distances. A line for each route goes to `<name>-clearance.csv`. With `focus`, it
	// stops at that route and writes all there is round it to `<name>-route.json`.
	void probeRoutes(
		const CountryMap& map, const Play& play, const std::string& variant, std::optional<std::uint32_t> focus, const std::filesystem::path& out,
		const std::string& name
	);

} // namespace prototype
