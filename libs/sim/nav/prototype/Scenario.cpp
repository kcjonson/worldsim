#include "Scenario.h"

namespace prototype {

	namespace {

		std::string sizesOf(const Scenario& scenario) {
			return scenario.country + "/c" + std::to_string(scenario.colonists) + "/a" + std::to_string(scenario.animals) + "/x" +
				   std::to_string(scenario.speed);
		}

		void add(std::vector<Scenario>& all, const std::string& kind, Scenario scenario) {
			scenario.name = (scenario.isSmoke ? "smoke-" : "") + kind + "/" + sizesOf(scenario);
			if (scenario.oldPathKilometers > 0.0) {
				scenario.name += "/km" + std::to_string(static_cast<int>(scenario.oldPathKilometers));
			}
			all.push_back(std::move(scenario));
		}

	} // namespace

	std::vector<Scenario> allScenarios() {
		std::vector<Scenario> all;
		// One of each kind, small enough to run them all in about a minute.
		add(all, "spread", {.country = "river", .colonists = 4, .animals = 20, .speed = 10, .ticks = 600, .isSmoke = true});
		add(all, "spread", {.country = "shore", .colonists = 4, .animals = 20, .speed = 1, .ticks = 400, .isSmoke = true});
		add(all, "spread", {.country = "dry", .colonists = 4, .animals = 20, .speed = 10, .ticks = 600, .isSmoke = true});
		add(all, "forest", {.kind = Kind::Forest, .country = "forest", .colonists = 4, .animals = 20, .speed = 10, .ticks = 400, .isSmoke = true});
		add(all, "wave", {.kind = Kind::Wave, .country = "river", .colonists = 2, .animals = 20, .speed = 10, .ticks = 300, .waveChunks = 6, .isSmoke = true});
		add(all, "build", {.kind = Kind::Build, .country = "river", .colonists = 4, .animals = 20, .speed = 10, .ticks = 400, .huts = 2, .isSmoke = true});
		add(all, "old", {.kind = Kind::OldPaths, .country = "forest", .colonists = 2, .animals = 20, .speed = 10, .ticks = 300, .oldPathKilometers = 1.0, .isSmoke = true});
		add(all, "churn", {.kind = Kind::Churn, .country = "river", .colonists = 1, .animals = 20, .speed = 10, .ticks = 300, .churnedChunks = 150, .isSmoke = true});

		for (const char* country : {"dry", "river", "shore", "forest"}) {
			for (const int colonists : {1, 10, 30, 100}) {
				for (const int animals : {0, 100, 300}) {
					for (const int speed : {1, 10}) {
						add(all, "spread", {.country = country, .colonists = colonists, .animals = animals, .speed = speed});
					}
				}
			}
		}
		for (const int colonists : {1, 10, 30, 100}) {
			for (const int animals : {0, 100}) {
				for (const int speed : {1, 10}) {
					add(all, "forest", {.kind = Kind::Forest, .country = "forest", .colonists = colonists, .animals = animals, .speed = speed});
				}
			}
		}
		for (const char* country : {"river", "shore"}) {
			for (const int speed : {1, 10}) {
				add(all, "wave", {.kind = Kind::Wave, .country = country, .colonists = 10, .animals = 100, .speed = speed, .waveChunks = 12});
			}
		}
		for (const int speed : {1, 10}) {
			add(all, "build", {.kind = Kind::Build, .country = "river", .colonists = 10, .animals = 100, .speed = speed, .huts = 12});
		}
		for (const double kilometers : {1.0, 10.0, 50.0}) {
			for (const int speed : {1, 10}) {
				add(all, "old", {.kind = Kind::OldPaths, .country = "forest", .colonists = 10, .animals = 100, .speed = speed, .oldPathKilometers = kilometers});
			}
		}
		for (const int speed : {1, 10}) {
			add(all, "churn", {.kind = Kind::Churn, .country = "river", .colonists = 10, .animals = 100, .speed = speed, .ticks = 7200, .churnedChunks = 3000});
		}
		return all;
	}

} // namespace prototype
