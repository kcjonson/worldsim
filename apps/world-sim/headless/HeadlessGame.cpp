#include "HeadlessGame.h"

#include <assets/AssetBootstrap.h>
#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <assets/placement/BiomeProvisions.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/systems/NavigationSystem.h>
#include <test-support/RepoRoot.h>
#include <world/coordinates/WorldGrid.h>
#include <world/globe/GroundChunks.h>
#include <world/planet/LandingSearch.h>
#include <worldgen/globe/PlaceLatLon.h>
#include <worldgen/io/PlanetIO.h>
#include <worldgen/orbit/PlanetClock.h>

#include <cstdlib>
#include <filesystem>
#include <utility>

namespace world_sim {

	namespace {

		constexpr std::uint64_t kQuickStartSession = 20'261'226;

	} // namespace

	GameData::GameData() {
		const std::filesystem::path assetsRoot = test_support::repoRoot() / "assets";
		assets::loadAssetSystem(
			{.definitions = (assetsRoot / "world").string(),
			 .sharedScripts = (assetsRoot / "shared" / "scripts").string(),
			 .recipes = (assetsRoot / "recipes").string(),
			 .config = (assetsRoot / "config").string()},
			/*async=*/false,
			assets::AssetChecks::Game
		);
		config = loadGameConfig(assetsRoot / "config", assetsRoot / "world" / "creatures");
	}

	GameData::~GameData() {
		assets::AssetRegistry::Get().clear();
		assets::RecipeRegistry::Get().clear();
	}

	std::shared_ptr<const worldgen::GeneratedWorld> readPlanet() {
		const char*					named = std::getenv("WORLDSIM_PLANET");
		const std::filesystem::path file =
			named != nullptr ? std::filesystem::path(named) : test_support::repoRoot() / "planets" / "quickstart.wsplanet";
		return std::filesystem::exists(file) ? worldgen::loadPlanet(file) : nullptr;
	}

	std::optional<RecordedStart> quickStartOn(const std::shared_ptr<const worldgen::GeneratedWorld>& planet) {
		const world::PlanetGround ground(planet, std::make_shared<const world::globe::GroundChunks>(world::WorldGrid::active().planet()));
		const std::vector<worldgen::globe::Landing> landings = world::findSuggestedLandings(
			ground, assets::biomeProvisionsFromDefinitions(assets::AssetRegistry::Get()), worldgen::quickStartSiteQuery()
		);
		if (landings.empty()) {
			return std::nullopt;
		}
		const worldgen::LatLon origin = worldgen::globe::latLonOf(landings.front().origin);
		return RecordedStart{
			.sessionSeed = kQuickStartSession,
			.worldSeed = planet->params.seed,
			.drop = landings.front().drop.place,
			.clockStart = worldgen::startClock(planet->orbit, worldgen::landingOrbitFraction(planet->orbit, origin), origin),
			.party = {},
		};
	}

	HeadlessGame::HeadlessGame(Args given)
		: args(std::move(given)),
		  planetGround(std::make_shared<const world::PlanetGround>(
			  args.planet,
			  std::make_shared<const world::globe::GroundChunks>(world::WorldGrid::active().planet())
		  )),
		  keeper(std::make_unique<world::globe::GroundKeeper>(world::globe::GroundKeeperArgs{
			  .chunks = planetGround->chunks(),
			  .make = [ground = planetGround](world::globe::ChunkName name) { return ground->make(name); },
			  .field = world::defaultSurfaceFieldParams()
		  })),
		  placement(std::make_unique<assets::PlacementExecutor>(assets::AssetRegistry::Get())) {
		ecs::GoalTaskRegistry::Get().clear();
		placement->initialize();
		const RecordedStart& start = args.game.start;
		const double		 meters = ecs::NavigationSystem::landingGroundMeters();
		landingHold =
			keeper->hold({.kind = world::HoldKind::Landing, .outline = {start.drop.place()}, .takeMeters = meters, .keepMeters = meters});
		camera.setCenter(start.drop);

		// The loading scene places the ground, and the game scene again for itself.
		plantPlacing = std::make_unique<assets::AsyncChunkProcessor>(placingArgs());
		keeper->finish();
		plantPlacing->update();
		plantPlacing->waitAll();
		plantPlacing.reset();
		plantPlacing = std::make_unique<assets::AsyncChunkProcessor>(placingArgs());

		const GameConfigLoad& rules = args.data.rules();
		simulation = std::make_unique<GameSimulation>(GameSimulation::Args{
			.rules =
				{.colonists = rules.rules,
				 .actions = rules.actions,
				 .entries = rules.entries,
				 .chains = rules.chains,
				 .rowConditions = rules.rowConditions,
				 .clothingConditions = rules.clothingConditions,
				 .outfitWeights = rules.outfitWeights,
				 .fields = rules.fields,
				 .needLevels = rules.needLevels},
			.ground = *keeper,
			.placement = *placement,
			.orbit = std::make_shared<const worldgen::PlanetOrbit>(args.planet->orbit),
			.clockStart = start.clockStart,
			.sessionSeed = start.sessionSeed,
		});
		landed = simulation->land(start.drop, start.party);
		camera.setCenter(landed);
		placing = std::make_unique<PlacementSystem>(simulation->placementArgs(camera, args.planet->params.seed, {}));
		drawing = std::make_unique<DrawingSystem>(DrawingSystem::Args{
			.world = &simulation->entities(),
			.camera = &camera,
			.navigation = &simulation->entities().getSystem<ecs::NavigationSystem>(),
			.callbacks = {},
		});
		simulation->connect(*drawing, *placing);
		replay = std::make_unique<OrderReplay>(OrderReplay::Args{
			.orders = std::move(args.game.orders),
			.simulation = *simulation,
			.drawing = *drawing,
			.placement = *placing,
			.entries = rules.entries,
		});
		ticks.emplace(GameTicks::Args{
			.simulation = *simulation,
			.drawing = *drawing,
			.giveHeldOrders =
				[this] {
					replay->giveDue();
					if (this->args.workers == Workers::WaitedFor) {
						takeInGround(); // at every update, or how long a frame is would change the game
					}
				},
			.letGoOfLanding =
				[this] {
					if (landingHold) {
						keeper->release(*std::exchange(landingHold, std::nullopt));
					}
				},
		});
	}

	HeadlessGame::~HeadlessGame() {
		plantPlacing.reset();
		ticks.reset();
		replay.reset();
		placing.reset();
		drawing.reset();
		simulation.reset();
	}

	assets::AsyncChunkProcessor::Args HeadlessGame::placingArgs() {
		return {
			.ground = *keeper,
			.planet = planetGround,
			.placement = *placement,
			.worldSeed = args.planet->params.seed,
			.field = world::defaultSurfaceFieldParams(),
		};
	}

	void HeadlessGame::takeInGround() {
		keeper->update();
		plantPlacing->update();
		if (args.workers == Workers::WaitedFor) {
			keeper->finish();
			plantPlacing->update(assets::AsyncChunkProcessor::kAll);
			plantPlacing->waitAll();
			simulation->entities().getSystem<ecs::NavigationSystem>().finishPendingBuilds();
		}
	}

	void HeadlessGame::step() {
		if (args.workers == Workers::LandWhenDone || simulation->entities().getSystem<ecs::TimeSystem>().isPaused()) {
			takeInGround();
		}
		ticks->tick();
	}

	int HeadlessGame::frame(double realSeconds) {
		if (args.workers == Workers::LandWhenDone || simulation->entities().getSystem<ecs::TimeSystem>().isPaused()) {
			takeInGround();
		}
		return ticks->frame(realSeconds);
	}

	Playthrough playThrough(HeadlessGame::Args args, std::size_t steps, const std::function<void(HeadlessGame&)>& prepare) {
		Playthrough	 played;
		HeadlessGame game(std::move(args));
		prepare(game);
		played.sums.reserve(steps);
		for (std::size_t step = 0; step < steps; ++step) {
			game.step();
			played.sums.push_back(game.checksum());
		}
		played.refusals = game.orders().refusals();
		return played;
	}

} // namespace world_sim
