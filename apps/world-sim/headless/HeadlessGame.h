#pragma once

// A whole game with no window: the planet's own ground, the shipped assets and rules, and the simulation the game scene
// runs, stepped by a fixed time and given a recording's orders. Tests, the benches of whole games, and world-sim-replay
// use it. Only what the game draws is left out, and the ground the camera would hold.

#include "scenes/game/world/GameSimulation.h"
#include "scenes/game/world/GameTicks.h"
#include "scenes/game/world/construction/DrawingSystem.h"
#include "scenes/game/world/placement/PlacementSystem.h"
#include "scenes/game/world/recording/OrderReplay.h"
#include "scenes/game/world/recording/RecordedGame.h"
#include "scenes/loading/GameConfig.h"

#include <assets/placement/AsyncChunkProcessor.h>
#include <assets/placement/PlacementExecutor.h>
#include <ecs/SimulationChecksum.h>
#include <world/camera/WorldCamera.h>
#include <world/globe/GroundKeeper.h>
#include <world/planet/PlanetGround.h>
#include <worldgen/data/GeneratedWorld.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace world_sim {

	/// The assets and rules of the checkout, loaded as the game loads them. The registries are the process's, so one at a time.
	class GameData {
	  public:
		GameData();
		~GameData();
		GameData(const GameData&) = delete;
		GameData& operator=(const GameData&) = delete;

		/// Empty when all is loaded.
		[[nodiscard]] const std::vector<std::string>& errors() const { return config.errors; }
		[[nodiscard]] const GameConfigLoad&			  rules() const { return config; }

	  private:
		GameConfigLoad config;
	};

	/// The Quick Start planet (WORLDSIM_PLANET names another file); null when it isn't there or can't be read.
	[[nodiscard]] std::shared_ptr<const worldgen::GeneratedWorld> readPlanet();

	/// What Quick Start begins from on `planet`, always with the same session seed. None when the planet has nowhere to land.
	[[nodiscard]] std::optional<RecordedStart> quickStartOn(const std::shared_ptr<const worldgen::GeneratedWorld>& planet);

	/// Whether a step waits for the ground, the plants, and the nav mesh being made on other threads. With it, how fast the
	/// machine is can't change the game, so whatever still differs between two runs has another cause.
	enum class Workers : std::uint8_t { LandWhenDone, WaitedFor };

	class HeadlessGame {
	  public:
		struct Args {
			const GameData&									data;
			std::shared_ptr<const worldgen::GeneratedWorld> planet;
			RecordedGame									game;
			Workers											workers = Workers::LandWhenDone;
		};
		/// Lands the crew. The planet's grid has to be installed first and to outlast this, and only one game may live at a
		/// time: its goals are the process's.
		explicit HeadlessGame(Args args);
		~HeadlessGame();
		HeadlessGame(const HeadlessGame&) = delete;
		HeadlessGame& operator=(const HeadlessGame&) = delete;

		/// The ground, and one update with the recorded orders due before it; only the ground while the game is paused.
		void step();
		/// The same in a frame of the game scene so long: as many updates as are due at the game's speed, however long they take.
		/// How many there were.
		int frame(double realSeconds);

		[[nodiscard]] ecs::SimulationChecksum checksum() const {
			return ecs::checksumOf(simulation->entities(), &drawing->world(), &simulation->fields(), &simulation->workedGround());
		}

		[[nodiscard]] GameSimulation&			 running() { return *simulation; }
		[[nodiscard]] ecs::World&				 entities() { return simulation->entities(); }
		[[nodiscard]] DrawingSystem&			 plans() { return *drawing; }
		[[nodiscard]] PlacementSystem&			 items() { return *placing; }
		[[nodiscard]] assets::PlacementExecutor& plants() { return *placement; }
		[[nodiscard]] const GameData&			 data() const { return args.data; }
		[[nodiscard]] world::WorldPoint			 home() const { return landed; }
		[[nodiscard]] const OrderReplay&		 orders() const { return *replay; }

	  private:
		[[nodiscard]] assets::AsyncChunkProcessor::Args placingArgs();
		void											takeInGround();

		Args											  args;
		std::shared_ptr<const world::PlanetGround>		  planetGround;
		std::unique_ptr<world::globe::GroundKeeper>		  keeper;
		std::optional<world::globe::GroundKeeper::HoldId> landingHold;
		std::unique_ptr<assets::PlacementExecutor>		  placement;
		world::WorldCamera								  camera;
		std::unique_ptr<GameSimulation>					  simulation;
		std::unique_ptr<DrawingSystem>					  drawing;
		std::unique_ptr<PlacementSystem>				  placing;
		std::unique_ptr<OrderReplay>					  replay;
		std::optional<GameTicks>						  ticks;
		std::unique_ptr<assets::AsyncChunkProcessor>	  plantPlacing; // last: its jobs read the rest
		world::WorldPoint								  landed;
	};

	/// The checksum after each of `steps` steps of a new game, which `prepare` sees first.
	struct Playthrough {
		std::vector<ecs::SimulationChecksum> sums;
		std::vector<std::string>			 refusals;
	};
	[[nodiscard]] Playthrough
	playThrough(HeadlessGame::Args args, std::size_t steps, const std::function<void(HeadlessGame&)>& prepare = [](HeadlessGame&) {});

} // namespace world_sim
