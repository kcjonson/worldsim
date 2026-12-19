#pragma once

// GameStartConfig - scene-to-scene handoff for starting a game on a planet.
// MainMenu (Quick Start) or WorldCreator (New Game: Land button) set a pending
// config; GameLoadingScene takes it and builds the gameplay world from it.
// Mirrors the GameWorldState SetPending()/Take() pattern.

#include "NewGameSetup.h"

#include <world/coordinates/WorldPoint.h>
#include <worldgen/data/GeneratedWorld.h>
#include <worldgen/sampling/LandingSite.h>

#include <glm/vec2.hpp>

#include <memory>
#include <vector>

namespace world_sim {

// The prebuilt Quick Start planet, resolved next to the executable via
// cedar::findResource. Generated at build time by the `quickstart-planet`
// CMake target (n=2048, seed 424242) and shipped in the package — players never
// generate it. The main menu disables Quick Start when this file is absent;
// GameLoadingScene loads it (no in-game generation fallback).
inline constexpr const char* kQuickstartPlanetResource =
	"assets/planets/quickstart.wsplanet";

// The drop the landing resolution chose, as a point: the spawn site is an offset from the landing origin, which is
// the landing-laid sheet's zero until step 17 (world-coordinates.md section 13).
[[nodiscard]] inline world::WorldPoint landingDropPoint(const worldgen::SpawnSite& spawn) {
	return world::WorldPoint{} + glm::dvec2(spawn.xMeters, spawn.yMeters);
}

struct GameStartConfig {
	// QuickStart: GameLoadingScene loads the prebuilt shipped planet and picks
	// the default landing site itself.
	// NewGame: world and landing site are filled in by the creator flow.
	enum class Source { QuickStart, NewGame };

	Source source{Source::QuickStart};
	std::shared_ptr<const worldgen::GeneratedWorld> world;
	worldgen::LandingSite landing;

	// Crew to spawn at landing, assembled in PartySelect. Empty (Quick Start,
	// direct scene jumps) spawns the single default colonist.
	std::vector<PartyMember> party;

	static void SetPending(std::unique_ptr<GameStartConfig> config);
	static std::unique_ptr<GameStartConfig> Take();
	static bool HasPending();

  private:
	static std::unique_ptr<GameStartConfig> s_pending;
};

} // namespace world_sim
