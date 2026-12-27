#include "Scenario.h"

#include <utility>

namespace prototype {

	namespace {

		const char* nameOf(Kind kind) {
			switch (kind) {
			case Kind::Spread:
				return "spread";
			case Kind::Forest:
				return "forest";
			case Kind::Stress:
				return "stress-7m";
			case Kind::Bridge:
				return "bridge";
			case Kind::Wave:
				return "wave";
			case Kind::Build:
				return "build";
			case Kind::OldPaths:
				return "old";
			case Kind::Churn:
				return "churn";
			case Kind::Walls:
				return "walls";
			}
			return "";
		}

		void add(std::vector<Scenario>& all, Scenario scenario) {
			scenario.name = std::string(scenario.isSmoke ? "smoke-" : "") + nameOf(scenario.kind) + "/" + scenario.country + "/c" +
							std::to_string(scenario.colonists) + "/a" + std::to_string(scenario.animals) + "/x" + std::to_string(scenario.speed);
			if (scenario.oldPathKilometers > 0.0) {
				scenario.name += "/km" + std::to_string(static_cast<int>(scenario.oldPathKilometers));
			}
			if (scenario.hopelessPercent == 0.0) {
				scenario.name += "/h0";
			}
			all.push_back(std::move(scenario));
		}

	} // namespace

	std::vector<Scenario> allScenarios() {
		std::vector<Scenario> all;
		// The 3% of hopeless goals makes nearly all the search work, and is a guess, so a case with animals comes with and without.
		const auto addBoth = [&all](Scenario scenario) {
			add(all, scenario);
			scenario.hopelessPercent = 0.0;
			add(all, scenario);
		};
		// One of each kind, small enough to run them all in about a minute.
		add(all, {.country = "river", .colonists = 4, .animals = 20, .speed = 10, .ticks = 600, .isSmoke = true, .seeds = {1}});
		add(all, {.country = "shore", .colonists = 4, .animals = 20, .speed = 1, .ticks = 400, .isSmoke = true, .seeds = {1}});
		add(all, {.country = "dry", .colonists = 4, .animals = 20, .speed = 10, .ticks = 600, .isSmoke = true, .seeds = {1}});
		add(all, {.kind = Kind::Forest, .country = "forest", .colonists = 4, .animals = 20, .speed = 10, .ticks = 400, .isSmoke = true, .seeds = {1}});
		add(all, {.kind = Kind::Wave, .country = "river", .colonists = 2, .animals = 20, .speed = 10, .ticks = 300, .waveChunks = 6, .isSmoke = true, .seeds = {1}});
		add(all, {.kind = Kind::Build, .country = "river", .colonists = 4, .animals = 20, .speed = 10, .ticks = 400, .huts = 2, .isSmoke = true, .seeds = {1}});
		add(all, {.kind = Kind::OldPaths, .country = "forest", .colonists = 2, .animals = 20, .speed = 10, .ticks = 300, .oldPathKilometers = 1.0, .isSmoke = true, .seeds = {1}});
		add(all, {.kind = Kind::Churn, .country = "river", .colonists = 1, .animals = 20, .speed = 10, .ticks = 300, .churnedChunks = 150, .isSmoke = true, .seeds = {1}});
		add(all, {.kind = Kind::Walls, .country = "dry", .colonists = 1, .animals = 0, .speed = 10, .ticks = 500, .isSmoke = true, .slowSearchPart = 2000, .seeds = {1}});

		// In place against versions: does the caller wait, and does ground start searches again?
		add(all, {.country = "river", .colonists = 30, .animals = 0, .speed = 1});
		add(all, {.country = "river", .colonists = 30, .animals = 0, .speed = 10});
		addBoth({.country = "river", .colonists = 30, .animals = 300, .speed = 1});
		addBoth({.country = "river", .colonists = 30, .animals = 300, .speed = 10});
		addBoth({.country = "shore", .colonists = 30, .animals = 300, .speed = 10});
		addBoth({.country = "forest", .colonists = 30, .animals = 100, .speed = 10});
		add(all, {.country = "forest", .colonists = 100, .animals = 0, .speed = 10});
		addBoth({.kind = Kind::Build, .country = "river", .colonists = 10, .animals = 100, .speed = 10, .huts = 12});
		addBoth({.kind = Kind::Wave, .country = "river", .colonists = 10, .animals = 100, .speed = 10, .waveChunks = 12});
		addBoth({.kind = Kind::Wave, .country = "shore", .colonists = 10, .animals = 100, .speed = 10, .waveChunks = 12});

		// One mesh against a sparse one apart: what the edge, sparse landings, and memory cost.
		add(all, {.country = "shore", .colonists = 30, .animals = 0, .speed = 10});
		addBoth({.country = "dry", .colonists = 30, .animals = 300, .speed = 10});
		add(all, {.country = "forest", .colonists = 30, .animals = 0, .speed = 10});
		addBoth({.kind = Kind::Churn, .country = "river", .colonists = 10, .animals = 100, .speed = 10, .ticks = 7200, .churnedChunks = 3000});
		for (const double kilometers : {50.0, 1.0}) {
			addBoth({.kind = Kind::OldPaths, .country = "forest", .colonists = 10, .animals = 100, .speed = 10, .oldPathKilometers = kilometers, .seeds = {1}});
		}

		// Areas side by side: the threading spec's 100 movers entering dense forest, and everyone in one area, where they can't
		// help.
		add(all, {.kind = Kind::Forest, .country = "forest", .colonists = 100, .animals = 0, .speed = 10});
		add(all, {.kind = Kind::Stress, .country = "forest", .colonists = 30, .animals = 0, .speed = 10, .seeds = {1}});

		// Guards: the least each costs, routes that showed a fault in the game's search, the older bench's
		// layout, and 100 colonists at 1x, where the first budgets starved everyone.
		add(all, {.country = "dry", .colonists = 1, .animals = 0, .speed = 10, .seeds = {1}});
		add(all, {.country = "shore", .colonists = 100, .animals = 0, .speed = 10, .seeds = {1, 2}});
		add(all, {.kind = Kind::Bridge, .country = "forest", .colonists = 50, .animals = 0, .speed = 10, .ticks = 700, .seeds = {1}});
		add(all, {.country = "forest", .colonists = 100, .animals = 0, .speed = 1, .ticks = 1200, .seeds = {1}});
		return all;
	}

} // namespace prototype
