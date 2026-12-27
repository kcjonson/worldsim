#pragma once

#include "CountryMap.h"
#include "Play.h"

#include <globe/PatchableMesh.h>
#include <globe/Place.h>
#include <globe/SpaceGrid.h>
#include <nav/globe/NavFeed.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <vector>

// What is solid on the detailed ground of a play, by the recorded country and what has landed, and never by the mesh that is
// checked: trees whole where they stick out past the ground, and huts' walls.

namespace prototype {

	// Each solid thing that a ground ask brings with it, felled ones too.
	void eachObstacleOn(const CountryMap& map, const GroundAsk& ask, const std::function<void(const nav::globe::Obstacle&)>& visit);

	// It may miss something for the few steps between a patch being made and landing, and never has what isn't there.
	class KnownSolids {
	  public:
		using Outlines = std::vector<const geometry::globe::NavOutline*>;

		KnownSolids(const CountryMap& map, const Play& play);

		// `version` is the newest that has landed, for all three.
		void groundsLanded(const std::vector<std::uint32_t>& allIn, std::uint64_t version); // MeshVariant::groundsIn
		// On any later version what it changes may be gone: the hut's walls as they were, and the trees it stands on.
		void structureAsked(std::uint32_t structure, std::uint64_t version);
		void structureLanded(std::uint32_t structure, std::uint64_t version);

		// Those of a version near a way, or near a place.
		Outlines nearWay(const std::vector<geometry::globe::Place>& way, std::uint64_t version) const;
		Outlines all() const; // of the newest

	  private:
		struct Solid {
			const geometry::globe::NavOutline* outline = nullptr;
			std::uint64_t					   from = 0;
			std::uint64_t					   until = std::numeric_limits<std::uint64_t>::max(); // and not on that one
		};

		std::optional<std::int32_t> add(const geometry::globe::NavOutline& outline, std::uint64_t version);

		const CountryMap&								map;
		const Play&										play;
		std::vector<Solid>								solids;
		geometry::globe::SpaceGrid						grid;
		std::size_t										groundsSeen = 0;
		std::map<nav::globe::ObstacleKey, std::int32_t> trees;
		std::set<nav::globe::ObstacleKey>				felled;
		std::vector<std::int32_t>						stageAsked; // by hut
		std::vector<std::vector<std::int32_t>>			walls;		// by hut, as last landed
	};

} // namespace prototype
