#pragma once

// The game without its window: the world's systems, wired to each other and to the ground, the drops and removals they
// ask for, and the crew's landing. The game scene draws it, hears its notices, and gives it the player's orders; the
// tests and benches of whole games run the same one headless (headless/HeadlessGame.h).

#include "Arrival.h"
#include "NewGameSetup.h"
#include "placement/PendingSpawns.h"
#include "placement/PlacementSystem.h"

#include <assets/Entries.h>
#include <assets/MoodConfig.h>
#include <conditions/RowConditions.h>
#include <construction/DrawnAreas.h>
#include <ecs/ActionEntries.h>
#include <ecs/ChainEntries.h>
#include <ecs/ColonistRules.h>
#include <ecs/EntityID.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/Goods.h>
#include <ecs/NeedLevels.h>
#include <ecs/World.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/NavigationSystem.h>
#include <fields/FieldConfig.h>
#include <fields/FieldStore.h>
#include <fields/WorkedGround.h>
#include <outfits/ClothingConditions.h>
#include <outfits/OutfitWeights.h>
#include <queries/QueryEvaluator.h>
#include <sitka/components/Toast.h>
#include <world/coordinates/WorldPoint.h>
#include <worldgen/data/GeneratedWorld.h>
#include <worldgen/orbit/PlanetClock.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace assets {
	class PlacementExecutor;
}

namespace ecs {
	struct Mark;
}

namespace world {
	class WorldCamera;
}

namespace world::globe {
	class GroundKeeper;
}

namespace world_sim {

	class DrawingSystem;

	/// What loadGameConfig loads that a simulation reads for as long as it runs.
	struct SimulationRules {
		const ecs::ColonistRules&		   colonists;
		const ecs::ActionEntries&		   actions;
		const assets::EntryLibrary&		   entries;
		const ecs::ChainEntries&		   chains;
		const conditions::RowConditions&   rowConditions;
		const outfits::ClothingConditions& clothingConditions;
		const outfits::OutfitWeights&	   outfitWeights;
		const fields::FieldConfig&		   fields;
		const ecs::NeedLevels&			   needLevels;
	};

	/// What the simulation tells whoever shows it. None of them may change it.
	struct SimulationNotices {
		std::function<void(const std::string& title, const std::string& message, sitka::ToastSeverity severity)> toast =
			[](const std::string&, const std::string&, sitka::ToastSeverity) {};
		std::function<void(const std::string& defName)> nowhereToStand = [](const std::string&) {};
		/// An episode took a colonist from the player's direct control.
		std::function<void(ecs::EntityID colonist)> controlTaken = [](ecs::EntityID) {};
		std::function<void(ecs::EntityID colonist, const std::string& message, assets::ToastLevel level)> colonist =
			[](ecs::EntityID, const std::string&, assets::ToastLevel) {};
		/// Just before an entity is destroyed, so an id reused later is never taken for it.
		std::function<void(ecs::EntityID entity)> destroying = [](ecs::EntityID) {};
	};

	class GameSimulation {
	  public:
		struct Args {
			SimulationRules							   rules;
			world::globe::GroundKeeper&				   ground;
			assets::PlacementExecutor&				   placement;
			std::shared_ptr<const worldgen::GeneratedWorld> planet;
			worldgen::ClockStart					   clockStart;
			std::uint64_t							   sessionSeed = 0;
			SimulationNotices						   notices = {};
		};

		/// All that `args` refers to must outlive the simulation.
		explicit GameSimulation(Args args);
		~GameSimulation();
		GameSimulation(const GameSimulation&) = delete;
		GameSimulation& operator=(const GameSimulation&) = delete;

		[[nodiscard]] ecs::World&		entities() { return ecsWorld; }
		[[nodiscard]] const ecs::World& entities() const { return ecsWorld; }

		[[nodiscard]] fields::FieldStore&		fields() { return fieldStore; }
		[[nodiscard]] const fields::FieldStore& fields() const { return fieldStore; }
		[[nodiscard]] fields::WorkedGround&		  workedGround() { return worked; }
		[[nodiscard]] const fields::WorkedGround& workedGround() const { return worked; }
		/// Once connected: the foundations drawn, and the fields.
		[[nodiscard]] const construction::DrawnAreas& drawnAreas() const { return *areas; }

		/// Clears the ground by `drop` and brings the crew down on it, `party`'s members or one colonist for none. The
		/// middle of the clearing.
		world::WorldPoint land(world::WorldPoint drop, std::span<const PartyMember> party);

		std::vector<ecs::EntityID> spawnColonists(std::span<const Arrival> arrivals);

		/// What a PlacementSystem of this simulation is made with.
		[[nodiscard]] PlacementSystem::Args
		placementArgs(world::WorldCamera& camera, std::uint64_t worldSeed, PlacementSystem::Callbacks callbacks);

		/// Called once, before the first update: what is drawn is built, and drops land, through these. The caller owns
		/// both and ends them before the simulation.
		void connect(DrawingSystem& drawingSystem, PlacementSystem& placementSystem);

		/// Destroyed inside the next update, with what the systems ask to have removed.
		void removeLater(ecs::EntityID entity) { pendingRemovals.push_back(entity); }

		/// The player's order to take a placed item or its crate apart (ecs/TakeApart.h). One made of nothing goes at once, in a
		/// pause too, with what it held put down; anything else waits for a colonist. False when it can't be given.
		bool takeApart(ecs::EntityID item);
		/// Takes that order back before its first work; false when there is none, or work has begun.
		bool cancelTakeApart(ecs::EntityID item);

		/// The unique items on their way to the ground, which are in no place yet.
		[[nodiscard]] std::vector<ecs::EntityID> queuedItems() const { return pendingSpawns.uniqueItems(); }

	  private:
		void registerSystems(const Args& args);
		void wireSystems();

		[[nodiscard]] ecs::NavigationSystem::GroupSpawn
			 prepareLandingClearing(world::WorldPoint rawSpawn, std::size_t crewSize, ecs::NavigationSystem& navSystem);
		void clearLandingArea(world::WorldPoint center, float radius);

		ecs::EntityID spawnColonist(world::WorldPoint newPosition, const std::string& newName, ecs::WornLooks& clothes);

		void structureCompleted(ecs::EntityID blueprintEntity);
		void structureDeconstructed(ecs::EntityID blueprintEntity);
		void putDownContentsOf(ecs::EntityID item);
		void dropOffStructure(ecs::Goods goods, world::WorldPoint at, world::WorldPoint fallback);
		/// The thing there has been worked down and is about to go: what it becomes takes its place.
		void queueWhatItBecomes(ecs::EntityID worked);
		/// The player has taken its order back, and a site is nothing without one.
		void removeSite(const ecs::Mark& order);
		void drainDeferredEdits();

		SimulationRules				rules;
		world::globe::GroundKeeper& ground;
		assets::PlacementExecutor&	placement;
		SimulationNotices			notices;

		DrawingSystem*	 drawing = nullptr;
		PlacementSystem* placing = nullptr;

		fields::FieldStore						fieldStore;
		fields::WorkedGround					worked;
		std::optional<construction::DrawnAreas> areas; // reads the drawing system's foundations

		// Queued so nothing is destroyed or made while a view of the pools is being walked; drainDeferredEdits lands both.
		std::vector<ecs::EntityID> pendingRemovals;
		PendingSpawns			   pendingSpawns;

		// Before the world, whose destroy observers read it.
		queries::QueryEvaluator evaluator;
		ecs::World				ecsWorld;
	};

} // namespace world_sim
