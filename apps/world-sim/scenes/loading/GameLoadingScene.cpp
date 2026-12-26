// Game Loading Scene - Pre-loads world chunks and entities with progress bar
// Prevents asset "pop-in" by ensuring all initial content is ready before gameplay.
//
// Always plays on a generated planet: the pending GameStartConfig either carries
// a world from the creator flow, or (Quick Start / direct scene jump) the scene
// loads the prebuilt quickstart planet shipped with the game (built by the
// `quickstart-planet` CMake target). It is never generated at runtime.

#include "GameBootstrap.h"
#include "GameConfig.h"
#include "GameStartConfig.h"
#include "GameWorldState.h"
#include "SceneTypes.h"
#include "UserSettings.h"
#include "scenes/loading/PlanetReader.h"
#include "scenes/game/dev/DevJson.h"
#include "scenes/shared/LandingSiteSurvey.h"
#include "scenes/shared/LoadFailureView.h"
#include "scenes/shared/SalalUi.h"
#include "scenes/shared/Starfield.h"
#include <theme/Theme.h>

#include <application/App.h>
#include <assets/AssetRegistry.h>
#include <assets/placement/AsyncChunkProcessor.h>
#include <assets/placement/BiomeProvisions.h>
#include <assets/placement/CanopyCover.h>
#include <assets/placement/PlacementExecutor.h>
#include <ecs/ColonistRules.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/systems/NavigationSystem.h>
#include <cedar/graphics/Color.h>
#include <theme/Keys.h>
#include <cedar/utils/Log.h>
#include <cedar/utils/ResourcePath.h>
#include <world/camera/WorldCamera.h>
#include <cedar/primitives/Primitives.h>
#include <world/coordinates/WorldGrid.h>
#include <world/rendering/EntityRenderer.h>
#include <world/rendering/GroundTileBank.h>
#include <world/rendering/VisibilityCoverRenderer.h>

#include <worldgen/data/Biome.h>
#include <worldgen/orbit/PlanetClock.h>
#include <worldgen/globe/PlaceLatLon.h>
#include <worldgen/globe/PlanetLanding.h>

#include <sitka/components/ProgressBar.h>
#include <sitka/shapes/Text.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <vector>

namespace {

	constexpr const char* kSceneName = "gameloading";
	// Ground that can't be made is tried this many updates before the load gives up: past the keeper's own last try.
	constexpr int kUpdatesToGiveUp = 200;
	// The bar's share for everything up to a planet to land on; the ground has the rest.
	constexpr float kPlanetProgress = 0.3F;

	namespace tokens = world_sim::tokens;
	namespace family = sitka::tokens::font::family;

	/// Loading phases
	enum class LoadingPhase { BakingGround, PreparingPlanet, ReadingPlanet, ChoosingSite, Initializing, Failed, LoadingGround, Complete, Cancelling };

	class GameLoadingScene : public app::Scene {
	  public:
		void onEnter(app::App& app) override {
			owner = &app;
			LOG_INFO(Game, "GameLoadingScene - Entering");
			theme::apply(ui());
			build();

			phase = LoadingPhase::BakingGround;
			progress = 0.0F;
			updatesFailing = 0;
			failureMessages.clear();
			asyncProcessor.reset();

			// Direct scene jumps (debug API, --scene=game) have no pending
			// config; treat them as Quick Start.
			startConfig = world_sim::GameStartConfig::Take();
			if (!startConfig) {
				startConfig = std::make_unique<world_sim::GameStartConfig>();
				startConfig->source = world_sim::GameStartConfig::Source::QuickStart;
			}

			// Create the world state that will be transferred to GameScene
			worldState = std::make_unique<world_sim::GameWorldState>();
			statusMessage = "Initializing...";
		}

		void update(const app::FrameContext& frame) override {
			// Check for ESC to cancel loading or return from error
			if (theme::key(frame.input, sitka::Key::Escape).pressed()) {
				if (phase == LoadingPhase::Failed) {
					LOG_INFO(Game, "GameLoadingScene - Returning to menu from a failed load");
					owner->scenes().switchTo(world_sim::scenes::MainMenu.name);
					return;
				}
				if (phase != LoadingPhase::Cancelling && phase != LoadingPhase::Complete) {
					LOG_INFO(Game, "GameLoadingScene - Cancel requested");
					phase = LoadingPhase::Cancelling;
					updateStatusText("Cancelling...");
				}
			}

			switch (phase) {
				case LoadingPhase::BakingGround:
					bakeGround();
					break;

				case LoadingPhase::PreparingPlanet:
					preparePlanet();
					break;

				case LoadingPhase::ReadingPlanet:
					readPlanet();
					break;

				case LoadingPhase::ChoosingSite:
					chooseSite();
					break;

				case LoadingPhase::Initializing:
					initializeWorldSystems();
					break;

				case LoadingPhase::Failed:
					break;

				case LoadingPhase::LoadingGround:
					loadGround();
					break;

				case LoadingPhase::Complete:
					transitionToGame();
					break;

				case LoadingPhase::Cancelling:
					cancelLoading();
					break;
			}
			showProgress();
		}

		void render(float /*alpha*/) override {
			const sitka::Theme& theme = ui().getTheme();
			cedar::Primitives::clear(theme.get(tokens::color::bgVoid));
			const float screenW = cedar::Primitives::PercentWidth(100.0F);
			const float screenH = cedar::Primitives::PercentHeight(100.0F);
			world_sim::renderStarfield(theme, static_cast<int>(screenW), static_cast<int>(screenH), 5U, true);
		}

		void onExit() override {
			LOG_INFO(Game, "GameLoadingScene - Exiting");
			planetReader.cancel();
			siteSurvey.cancel();
			asyncProcessor.reset();
			// Note: worldState is moved to GameWorldState::SetPending() before exit
		}

		std::string exportState() const override {
			std::ostringstream oss;
			oss << R"({"scene":"gameloading","progress":)" << progress << R"(,"failed":)"
				<< (phase == LoadingPhase::Failed ? "true" : "false") << R"(,"errors":)" << world_sim::jsonStrings(failureMessages) << "}";
			return oss.str();
		}

		const char* name() const override { return kSceneName; }

	  private:
		app::App* owner = nullptr;

		// In the splash's idiom, centred: a mono kicker over a display title, then the status line and
		// its percentage over the bar, which a failed load replaces with the failure view.
		void build() {
			const sitka::Theme& theme = ui().getTheme();
			const sitka::Style	 mono = world_sim::text(
				 theme,
				 {.family = family::mono,
				  .size = tokens::fontSize::fsXs,
				  .color = tokens::color::text,
				  .tracking = tokens::letterSpacing::lsWide,
				  .transform = cedar::TextTransform::Uppercase}
			 );
			column = root().addChild<sitka::Component>({
				.id = "loading",
				.size = {sitka::percent(100.0F), sitka::percent(100.0F)},
				.layout = {
					.display = sitka::Display::Flex,
					.flexDirection = sitka::FlexDirection::Column,
					.gap = theme.get(tokens::spacing::space3),
					.alignItems = sitka::AlignItems::Center,
					.justifyContent = sitka::JustifyContent::Center
				},
			});
			column.addChild<sitka::Text>({
				.id = "loading_kicker",
				.style = world_sim::text(
					theme,
					{.family = family::mono,
					 .size = tokens::fontSize::fs2xs,
					 .color = tokens::color::accent,
					 .tracking = tokens::letterSpacing::lsWider}
				),
				.text = "// EXPEDITION    DESCENT",
			});
			column.addChild<sitka::Text>({
				.id = "loading_title",
				.margin = {0.0F, 0.0F, theme.get(tokens::spacing::space6), 0.0F},
				.style = world_sim::text(
					theme,
					{.family = family::display,
					 .size = tokens::fontSize::fs3xl,
					 .color = tokens::color::textBright,
					 .tracking = tokens::letterSpacing::lsWide}
				),
				.text = "Making Planetfall",
			});
			status = column.addChild<sitka::Component>({
				.id = "loading_status",
				.size = {420.0F, sitka::kAuto},
				.layout = {.display = sitka::Display::Flex, .justifyContent = sitka::JustifyContent::SpaceBetween},
			});
			statusText = status.addChild<sitka::Text>({.id = "loading_message", .style = mono, .text = statusMessage});
			sitka::Style percent = mono;
			percent.color = theme.get(tokens::color::accentBright);
			percentText = status.addChild<sitka::Text>({.id = "loading_percent", .style = percent, .text = "0%"});
			bar = column.addChild<sitka::ProgressBar>(
				{.id = "loading_bar", .size = {420.0F, sitka::kAuto}, .value = 0.0F, .tone = sitka::Tone::Accent}
			);
		}

		// The status line, its percentage and the bar from the phase's progress.
		void showProgress() {
			if (sitka::Text* line = statusText.get()) {
				if (line->getText() != statusMessage) {
					line->setText(statusMessage);
				}
			}
			if (sitka::Text* shown = percentText.get()) {
				shown->setText(std::to_string(static_cast<int>(progress * 100.0F)) + "%");
			}
			if (sitka::ProgressBar* meter = bar.get()) {
				meter->setValue(std::clamp(progress, 0.0F, 1.0F));
			}
		}

		// Every way a load fails ends here: the messages are logged, kept for the state view, and shown in place
		// of the status line and the bar until Esc returns to the menu.
		void fail(std::vector<std::string> messages) {
			world_sim::logLoadFailure("GameLoadingScene", messages);
			failureMessages = std::move(messages);
			phase = LoadingPhase::Failed;
			if (sitka::Component* row = status.get()) {
				row->setVisible(false);
			}
			if (sitka::ProgressBar* meter = bar.get()) {
				meter->setVisible(false);
			}
			column.addChild<world_sim::LoadFailureView>(
				{.id = "loading_failure", .messages = failureMessages, .instruction = "Press Esc to return to the menu"}
			);
		}

		/// Before phase 0: the ground tiles, which the splash bakes; a --scene jump or a dev switch skips it, so
		/// they're baked here, after the asset library's load and behind the same validation gate, a variant a frame
		/// so the bar moves.
		void bakeGround() {
			const world_sim::GroundBakeStep step = world_sim::stepGroundBake();
			if (step.waitingForAssets) {
				updateStatusText("Loading assets...");
				return;
			}
			if (!step.done) {
				const worldview::GroundTileBank& bank = world_sim::groundTiles();
				progress = 0.25F * static_cast<float>(bank.bakedVariants()) / static_cast<float>(std::max(1, bank.totalVariants()));
				updateStatusText("Baking ground tiles...");
				return;
			}
			if (!step.errors.empty()) {
				fail(step.errors);
				return;
			}
			phase = LoadingPhase::PreparingPlanet;
		}

		/// Phase 0: ensure we have a planet to land on.
		/// Creator flow already provides one; Quick Start loads the prebuilt
		/// planet shipped with the game. It is never generated at runtime — the
		/// main menu disables Quick Start when the file is absent, so a missing
		/// file here is a packaging error, not a recoverable player state.
		void preparePlanet() {
			if (startConfig->world) {
				phase = LoadingPhase::Initializing;
				progress = kPlanetProgress;
				return;
			}

			auto resolved = cedar::findResource(world_sim::kQuickstartPlanetResource);
			if (!resolved) {
				// Best-effort: show the primary expected path (exe-relative) so the user
				// knows exactly what's missing, even though findResource searched several roots.
				const std::string expectedPath = (cedar::getExecutableDir() / world_sim::kQuickstartPlanetResource).string();
				fail(
					{"No pre-generated planet found at '" + expectedPath +
					 "'. Bake it (target quickstart-planet) or junction planets/ from the main checkout."}
				);
				return;
			}

			updateStatusText("Loading planet...");
			progressBeforeRead = progress;
			planetReader.start(*resolved);
			phase = LoadingPhase::ReadingPlanet;
		}

		void readPlanet() {
			progress = std::lerp(progressBeforeRead, kPlanetProgress, planetReader.progress());
			std::optional<worldgen::PlanetRead> read = planetReader.take();
			if (!read) {
				return;
			}
			if (!read->world) {
				fail({read->problem});
				return;
			}
			LOG_INFO(Game, "GameLoadingScene - Loaded quickstart planet (n=%u)", read->world->params.gridSubdivision);
			adoptQuickstartPlanet(std::move(read->world));
		}

		// Quick Start lands on the first suggested site with its biome preference, found on the survey's worker.
		void adoptQuickstartPlanet(std::shared_ptr<const worldgen::GeneratedWorld> planet) {
			startConfig->world = std::move(planet);
			siteSurvey.start(
				startConfig->world, assets::biomeProvisionsFromDefinitions(assets::AssetRegistry::Get()), worldgen::quickStartSiteQuery()
			);
			phase = LoadingPhase::ChoosingSite;
			updateStatusText("Choosing a landing site...");
		}

		void chooseSite() {
			std::optional<std::vector<worldgen::globe::Landing>> sites = siteSurvey.takeSites();
			if (!sites) {
				return;
			}
			siteSurvey.cancel();
			if (sites->empty()) {
				fail({"The quickstart planet has no landing site with fresh water, food, wood, and a livable climate."});
				return;
			}
			startConfig->landing = sites->front();
			const worldgen::LatLon origin = worldgen::globe::latLonOf(startConfig->landing->origin);
			LOG_DEBUG(Game, "GameLoadingScene - Quickstart landing site lat=%.2f lon=%.2f", origin.latDeg, origin.lonDeg);
			phase = LoadingPhase::Initializing;
		}

		/// Phase 1: Initialize world systems
		void initializeWorldSystems() {
			LOG_INFO(Game, "GameLoadingScene - Initializing world systems");

			// Load work configuration first. Goals are process-wide too; a new game starts with none.
			updateStatusText("Loading configuration...");
			ecs::GoalTaskRegistry::Get().clear();
			world_sim::GameConfigLoad config = world_sim::loadGameConfig(
				cedar::findResourceString("assets/config"), cedar::findResourceString("assets/world/creatures")
			);
			worldState->colonistRules = std::move(config.rules);
			worldState->entries = std::move(config.entries);
			worldState->actionEntries = std::move(config.actions);
			worldState->chainEntries = std::move(config.chains);
			worldState->rowConditions = std::move(config.rowConditions);
			worldState->clothingConditions = std::move(config.clothingConditions);
			worldState->outfitWeights = config.outfitWeights;
			worldState->needLevels = config.needLevels;
			worldState->wildAnimals = config.wildAnimals;
			if (!config.errors.empty()) {
				fail(std::move(config.errors));
				return;
			}
			LOG_INFO(Game, "Configuration loaded successfully");
			// The drawing settings' defaults are the construction config's, loaded just now.
			world_sim::UserSettings::Get().load(owner->settings());

			// The planet's grid is installed before any worker starts.
			const double					radius = startConfig->world->derived.planetRadiusMeters;
			const std::optional<world::WorldGrid> grid = world::WorldGrid::planet(radius);
			if (!grid) {
				fail({"The planet's radius is outside what a world can be laid on."});
				return;
			}
			worldState->grid = std::make_unique<world::WorldGrid::Scope>(*grid);

			const worldgen::LatLon origin = worldgen::globe::latLonOf(startConfig->landing->origin);
			worldState->planet = startConfig->world;
			worldState->landing = startConfig->landing;
			// Until the landing screen has its orbital position slider, a landing comes down a fifth of a year before the
			// site's longest day.
			const double landingFraction = worldgen::landingOrbitFraction(startConfig->world->orbit, origin);
			worldState->clockStart = worldgen::startClock(startConfig->world->orbit, landingFraction, origin);
			LOG_INFO(
				Game,
				"GameLoadingScene - Landing at orbit fraction %.4f (sunrise snap %.4f), the site's longest day at %.4f",
				landingFraction,
				worldState->clockStart.planetTimeOrigin.startOrbitFraction,
				worldgen::longestDayOrbitFraction(startConfig->world->orbit, origin.latDeg).value_or(0.0));
			worldState->party = std::move(startConfig->party);

			// The drop the landing resolution chose, beside its water when it found one.
			const worldgen::globe::WatersideDrop& drop = worldState->landing->drop;
			worldState->ground = std::make_unique<world_sim::WorldGround>(
				startConfig->world,
				assets::canopyCoverFromDefinitions(assets::AssetRegistry::Get()),
				world_sim::groundTiles(),
				world_sim::WorldGround::Landing{.drop = drop.place, .meters = ecs::NavigationSystem::landingGroundMeters()}
			);
			LOG_DEBUG(
				Game, "GameLoadingScene - Drop water=%d at %.1f m", static_cast<int>(drop.water), static_cast<double>(drop.waterDistanceMeters)
			);

			// Create camera centered on the drop
			worldState->camera = std::make_unique<world::WorldCamera>();
			worldState->camera->setPanSpeed(200.0F);
			worldState->camera->setCenter(drop.place);

			// Initialize placement executor
			auto& assetRegistry = assets::AssetRegistry::Get();
			worldState->placementExecutor = std::make_unique<assets::PlacementExecutor>(assetRegistry);
			worldState->placementExecutor->initialize();

			worldState->entityRenderer = std::make_unique<worldview::EntityRenderer>(worldState->ground->keeper(), *worldState->placementExecutor);
			asyncProcessor = std::make_unique<assets::AsyncChunkProcessor>(worldState->ground->placingWith(*worldState->placementExecutor));

			LOG_INFO(Game, "PlacementExecutor initialized with %zu entity types", worldState->placementExecutor->getSpawnOrder().size());

			// Move to next phase
			phase = LoadingPhase::LoadingGround;
			updateStatusText("Generating terrain...");
		}

		/// Phase 2: the ground the camera will show first, with its things placed and all of it ready to draw, and the landing's,
		/// which the crew knows from the start.
		void loadGround() {
			int width = 0;
			int height = 0;
			cedar::Primitives::getLogicalViewport(width, height);
			world_sim::WorldGround& ground = *worldState->ground;
			const float pixelsPerMeter = world::kBasePixelsPerMeter * worldState->camera->zoom();
			ground.update(
				{.camera = *worldState->camera,
				 .viewport = {width, height},
				 .canShow = worldview::groundThatCanShow(
					 worldState->landing->drop.place, ecs::NavigationSystem::kLandingSightMeters, pixelsPerMeter
				 )}
			);
			asyncProcessor->update(assets::AsyncChunkProcessor::kAll);
			const std::vector<world::ChunkCoordinate>& inView = ground.inView();
			const bool								   viewBaked = worldState->entityRenderer->bakeView(inView);

			const std::map<world::ChunkCoordinate, std::string> failures = ground.failures();
			updatesFailing = failures.empty() ? 0 : updatesFailing + 1;
			if (updatesFailing > kUpdatesToGiveUp) {
				std::vector<std::string> messages;
				for (const auto& [chunk, why] : failures) {
					messages.push_back("The ground of chunk " + world::chunkText(chunk) + " can't be made: " + why);
				}
				fail(std::move(messages));
				return;
			}

			const world_sim::WorldGround::Readiness readiness = ground.readiness();
			progress = kPlanetProgress + (1.0F - kPlanetProgress) * static_cast<float>(readiness.ready) / static_cast<float>(readiness.wanted);
			if (readiness.isAll() && viewBaked) {
				LOG_INFO(Game, "GameLoadingScene - %zu chunks in view ready", inView.size());
				phase = LoadingPhase::Complete;
				progress = 1.0F;
				updateStatusText("Ready!");
			}
		}

		/// Transition to GameScene with fully loaded state
		void transitionToGame() {
			LOG_INFO(Game, "GameLoadingScene - Complete");

			// The processor runs on the ground keeper's workers, which the game takes with the state
			asyncProcessor.reset();
			world_sim::GameWorldState::SetPending(std::move(worldState));

			// Switch to game scene
			owner->scenes().switchTo(world_sim::scenes::Game.name);
		}

		/// Cancel loading - waits for async tasks to complete with UI feedback
		void cancelLoading() {
			planetReader.requestStop();
			if (planetReader.reading()) {
				return;
			}
			siteSurvey.cancel();
			// Waits for the placements that are running, and no more
			asyncProcessor.reset();
			LOG_INFO(Game, "GameLoadingScene - Cancelled, returning to main menu");
			owner->scenes().switchTo(world_sim::scenes::MainMenu.name);
		}

		void updateStatusText(const std::string& text) { statusMessage = text; }

		// Loading state
		LoadingPhase			 phase = LoadingPhase::Initializing;
		float					 progress = 0.0F;
		float					 progressBeforeRead = 0.0F; // the ground bake's, when this scene had one to do
		int						 updatesFailing = 0; // on end, with ground that can't be made
		std::vector<std::string> failureMessages; // why the load failed, once phase is Failed

		// World state being built (transferred to GameScene when complete). Before the workers, so its grid outlives them.
		std::unique_ptr<world_sim::GameWorldState> worldState;

		// Reads Quick Start's planet off the main thread
		world_sim::PlanetReader planetReader;

		// Finds Quick Start's landing site off the main thread
		world_sim::LandingSiteSurvey siteSurvey;

		// Async chunk processor (shared implementation)
		std::unique_ptr<assets::AsyncChunkProcessor> asyncProcessor;

		// How this game starts (planet + landing site)
		std::unique_ptr<world_sim::GameStartConfig> startConfig;

		// Loader status line, shown by the status text
		std::string				 statusMessage;
		sitka::Ref<sitka::Component>	 column;
		sitka::Ref<sitka::Component>	 status;
		sitka::Ref<sitka::Text>		 statusText;
		sitka::Ref<sitka::Text>		 percentText;
		sitka::Ref<sitka::ProgressBar> bar;
	};

} // namespace

// Export scene info for registry
namespace world_sim::scenes {
	extern const world_sim::SceneInfo GameLoading = {kSceneName, []() { return std::make_unique<GameLoadingScene>(); }};
} // namespace world_sim::scenes
