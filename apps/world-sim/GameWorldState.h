#pragma once

// GameWorldState - Shared state for passing initialized world between scenes.
// Used by GameLoadingScene to pre-load chunks and entity placement,
// then transferred to GameScene for gameplay.

#include "NewGameSetup.h"
#include "WorldGround.h"

#include <assets/Entries.h>
#include <assets/placement/PlacementExecutor.h>
#include <conditions/RowConditions.h>
#include <ecs/ActionEntries.h>
#include <ecs/ChainEntries.h>
#include <ecs/ColonistRules.h>
#include <ecs/NeedLevels.h>
#include <ecs/WildAnimals.h>
#include <ecs/components/Colony.h>
#include <outfits/ClothingConditions.h>
#include <outfits/OutfitWeights.h>
#include <world/camera/WorldCamera.h>
#include <world/coordinates/WorldGrid.h>
#include <world/rendering/EntityRenderer.h>

#include <worldgen/data/GeneratedWorld.h>
#include <worldgen/orbit/PlanetClock.h>
#include <worldgen/globe/PlanetLanding.h>

#include <memory>
#include <optional>

namespace app {
	class App;
} // namespace app

namespace world_sim {

	/// Holds initialized world state for transfer between loading and game scenes.
	/// Uses static SetPending()/Take() pattern for scene-to-scene handoff.
	struct GameWorldState {
		/// The planet's grid, installed once the planet is known, before any worker starts.
		/// First, so it outlives everything else here; GameScene takes it.
		std::unique_ptr<world::WorldGrid::Scope> grid;

		std::unique_ptr<WorldGround>			   ground;
		std::unique_ptr<world::WorldCamera>		   camera;
		std::unique_ptr<worldview::EntityRenderer>	   entityRenderer;
		std::unique_ptr<assets::PlacementExecutor> placementExecutor;

		/// The generated planet for this session. Forwarded from GameStartConfig so
		/// GameScene can pass it to DevCommandHandler for /api/state?what=landing.
		std::shared_ptr<const worldgen::GeneratedWorld> planet;

		/// Where the crew lands: the landing point, which the dev coordinates are measured from, its tile, and the raw drop
		/// beside its water. GameScene moves the drop to cleared, walkable ground before spawning.
		std::optional<worldgen::globe::Landing> landing;

		/// Where planet time 0 is in the orbit and the clock then, set at the landing (startClock). Kept for the session
		/// like the colony; it belongs in the session save when there is one.
		worldgen::ClockStart clockStart;

		/// Crew to spawn at landing, forwarded from GameStartConfig. Empty ->
		/// GameScene spawns the single default colonist.
		std::vector<PartyMember> party;

		/// The colony: home anchor for the session. GameScene sets colony.originPosition
		/// to the cleared, on-mesh clearing center once at landing. Single source of truth
		/// for "where home is" -- the AI off-mesh recovery and any future home-relative
		/// mechanic read it from here. Not persisted yet: there is no gameplay-session save
		/// (only the planet itself round-trips via PlanetIO), so for now it is a durable
		/// in-session value. Wiring it into a session save is a follow-up.
		ecs::Colony colony;

		/// The condition vocabulary and thought types, loaded with the rest of the config.
		ecs::ColonistRules colonistRules;

		/// The behavior library and the creatures built from it, loaded with the rest of the config.
		assets::EntryLibrary entries;

		/// The action entries the sim's action factories read, resolved from `entries`.
		ecs::ActionEntries actionEntries;

		/// The chains of `entries` resolved for the chain runner.
		ecs::ChainEntries chainEntries;

		/// The `when` of every row of `entries`, compiled against `colonistRules`' vocabulary.
		conditions::RowConditions rowConditions;

		/// The conditions that can trigger an outfit.
		outfits::ClothingConditions clothingConditions;

		/// How much each thing counts as a colonist chooses clothes.
		outfits::OutfitWeights outfitWeights;

		/// The human's need levels, drains, and mood costs, resolved from `entries`.
		ecs::NeedLevels needLevels;

		/// The wild creatures, which herd placement and the dev spawn verb spawn.
		ecs::WildAnimals wildAnimals;

		/// Store pending state and queue the switch to the game scene, which takes it (call from GameLoadingScene when
		/// done). When that switch is dropped, for another scene asked for before it applies or for the app's exit, the
		/// state is released within two frames or at the app's shutdown, while its GL resources still can be.
		static void HandOver(app::App& app, std::unique_ptr<GameWorldState> state);

		/// Store pending state
		static void SetPending(std::unique_ptr<GameWorldState> state);

		/// Take pending state (call from GameScene::onEnter)
		/// Returns nullptr if no pending state
		static std::unique_ptr<GameWorldState> Take();

		/// Check if there's pending state without taking it
		static bool HasPending();

	  private:
		static std::unique_ptr<GameWorldState> s_pending;
	};

} // namespace world_sim
