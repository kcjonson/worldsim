#include "KnownSolids.h"

#include <nav/NavInputBuilder.h>
#include <nav/globe/NavOutlines.h>

#include <algorithm>

namespace prototype {

	using geometry::globe::groundDistanceMeters;
	using geometry::globe::NavOutline;
	using geometry::globe::Place;
	using nav::globe::Obstacle;
	using nav::globe::ObstacleKey;

	void eachObstacleOn(const CountryMap& map, const GroundAsk& ask, const std::function<void(const Obstacle&)>& visit) {
		const Country& country = map.country();
		const double   reach = nav::globe::reachOfGroundRound(kGroundMeters);
		map.eachObstacleNear(map.frame().toMeters(ask.centre), reach + country.obstacleReachMeters, [&](const Obstacle& each) {
			double extent = 0.0;
			for (const Place& corner : each.outline.ring) {
				extent = std::max(extent, groundDistanceMeters(country.planet, each.key.place, corner));
			}
			if (groundDistanceMeters(country.planet, ask.centre, each.key.place) <= reach + extent) {
				visit(each);
			}
		});
	}

	KnownSolids::KnownSolids(const CountryMap& map, const Play& play)
		: map(map),
		  play(play),
		  stageAsked(map.country().buildings.size(), -1),
		  walls(map.country().buildings.size()) {}

	std::optional<std::int32_t> KnownSolids::add(const NavOutline& outline, std::uint64_t version) {
		if (!outline.blocked || outline.coverOnly || outline.provenanceId == nav::kProvenanceWater) {
			return std::nullopt;
		}
		const auto id = static_cast<std::int32_t>(solids.size());
		solids.push_back({.outline = &outline, .from = version});
		grid.insert(id, boxRound(map.country().planet, outline.ring));
		return id;
	}

	void KnownSolids::groundsLanded(const std::vector<std::uint32_t>& allIn, std::uint64_t version) {
		for (; groundsSeen < allIn.size(); ++groundsSeen) {
			eachObstacleOn(map, play.grounds[allIn[groundsSeen]], [&](const Obstacle& tree) {
				if (felled.contains(tree.key) || trees.contains(tree.key)) {
					return;
				}
				if (const auto id = add(tree.outline, version)) {
					trees.emplace(tree.key, *id);
				}
			});
		}
	}

	void KnownSolids::structureAsked(std::uint32_t structure, std::uint64_t version) {
		const StructureAsk& ask = play.structures[structure];
		const auto			hut = static_cast<std::size_t>(ask.building);
		stageAsked[hut] = std::max(stageAsked[hut], ask.stage);
		const auto end = [&](std::int32_t id) {
			Solid& solid = solids[static_cast<std::size_t>(id)];
			solid.until = std::min(solid.until, version + 1);
		};
		std::ranges::for_each(walls[hut], end);
		walls[hut].clear();
		for (const ObstacleKey& key : map.country().buildings[hut].cleared) {
			felled.insert(key);
			if (const auto tree = trees.find(key); tree != trees.end()) {
				end(tree->second);
			}
		}
	}

	void KnownSolids::structureLanded(std::uint32_t structure, std::uint64_t version) {
		const StructureAsk& ask = play.structures[structure];
		const auto			hut = static_cast<std::size_t>(ask.building);
		if (ask.stage < stageAsked[hut] || !walls[hut].empty()) {
			return;
		}
		for (const NavOutline& wall : map.country().buildings[hut].stages[static_cast<std::size_t>(ask.stage)].walls) {
			if (const auto id = add(wall, version)) {
				walls[hut].push_back(*id);
			}
		}
	}

	KnownSolids::Outlines KnownSolids::nearWay(const std::vector<Place>& way, std::uint64_t version) const {
		Outlines found;
		if (way.empty()) {
			return found;
		}
		for (const std::int32_t id : grid.idsIn(boxRound(map.country().planet, way).grown(2 * kMoverRadiusMillimeters))) {
			const Solid& solid = solids[static_cast<std::size_t>(id)];
			if (solid.from <= version && version < solid.until) {
				found.push_back(solid.outline);
			}
		}
		return found;
	}

	KnownSolids::Outlines KnownSolids::all() const {
		Outlines found;
		for (const Solid& solid : solids) {
			if (solid.until == std::numeric_limits<std::uint64_t>::max()) {
				found.push_back(solid.outline);
			}
		}
		return found;
	}

} // namespace prototype
