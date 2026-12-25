// World Creator Scene
// Three model states over a shared starfield -- Configuring (empty stage; the
// globe appears only once generated), Generating (progress strip), Reviewing
// (final globe) -- in a 360 | stage | 360 row. The parameter sidebar carries
// a full-width Generate/Cancel button at its bottom; the right column stacks
// the World Survey pane and, once a site is picked, the Landing Zone pane.
// Landing selection lives in Reviewing: pick on the globe, then Confirm
// Landing Site opens a Commit to Descent dialog gating the actual landing.

#include "GameContext.h"
#include "GameStartConfig.h"
#include "NewGameSetup.h"
#include "SceneTypes.h"
#include "UserSettings.h"
#include "WorldCreatorModel.h"
#include "WorldSaver.h"
#include "scenes/landing/LandingSiteDetailsModel.h"
#include "scenes/landing/LandingSiteDetailsPanel.h"
#include "scenes/shared/GlobeView.h"
#include "scenes/shared/LandingSiteSurvey.h"
#include "scenes/shared/SalalUi.h"
#include "scenes/shared/Starfield.h"
#include "ui/ParameterPanel.h"
#include "ui/WorldSurveyPanel.h"
#include <theme/Theme.h>

#include <worldgen/data/PlanetParams.h>
#include <worldgen/data/WorldData.h>
#include <worldgen/orbit/PlanetOrbit.h>
#include <worldgen/globe/LandingRules.h>
#include <worldgen/globe/PlaceLatLon.h>
#include <worldgen/globe/PlanetLanding.h>

#include <application/App.h>
#include <assets/AssetRegistry.h>
#include <assets/placement/BiomeProvisions.h>
#include <cedar/graphics/Color.h>
#include <cedar/primitives/Primitives.h>
#include <theme/Keys.h>
#include <theme/Panel.h>
#include <sitka/components/Button.h>
#include <sitka/components/Dialog.h>
#include <sitka/components/ProgressBar.h>
#include <sitka/components/SegmentedControl.h>
#include <sitka/shapes/Rectangle.h>
#include <sitka/shapes/Text.h>
#include <cedar/utils/Log.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

	constexpr const char* kSceneName = "world_creator";
	constexpr float		  kMarginX = 32.0F;
	constexpr float		  kContentTop = 92.0F;
	constexpr float		  kColumnGap = 16.0F;
	constexpr float		  kFooterHeight = 72.0F;
	// How much of the stage's shorter side the globe fills until the player zooms.
	constexpr float		  kGlobeFill = 0.9F;
	// Right column holds the World Survey pane and, once a site is picked, the
	// Landing Zone pane below it. Sized to the wider of the two panels.
	constexpr float kRightColW = 360.0F;
	// Keyboard orbit speed (radians/sec) for arrow keys and WASD.
	constexpr float kKeyPanRate = 1.2F;
	// Creator opens at preview resolution for fast iteration; must match the
	// resolution select's initial value in ParameterPanel (PlanetParams defaults
	// to 1024, which the panel would otherwise misreport).
	constexpr uint32_t kInitialSubdivision = 256;

	// Suggested site markers (landing-sites.md section 5), in ui px.
	constexpr float kSuggestedMarkerRadius = 6.0F;
	constexpr float kSuggestedMarkerHitRadius = 10.0F;
	constexpr float kSuggestedMarkerStroke = 1.5F;
	constexpr float kSuggestedMarkerDotRadius = 2.0F;

	// The ground round each pole where nobody can land.
	constexpr float kNoLandingStroke = 1.0F; // ui px
	constexpr float kNoLandingFillAlpha = 0.45F;

	// Viz switcher options and their color modes (right-click cycling can still
	// reach the other analyst modes; the dock then shows no active segment).
	constexpr std::array<planetview::ColorMode, 4> kVizModes{
		planetview::ColorMode::Terrain,
		planetview::ColorMode::Biome,
		planetview::ColorMode::Temperature,
		planetview::ColorMode::Precipitation
	};

	namespace tokens = world_sim::tokens;
	namespace family = sitka::tokens::font::family;

	// Shows or hides a component when that changes.
	void show(sitka::Component* component, bool visible) {
		if (component != nullptr && component->isVisible() != visible) {
			component->setVisible(visible);
		}
	}

	void enable(sitka::Component* component, bool enabled) {
		if (component != nullptr && component->isEnabled() != enabled) {
			component->setEnabled(enabled);
		}
	}

	const char* featureName(worldgen::FreshWaterFeature feature) {
		switch (feature) {
			case worldgen::FreshWaterFeature::River:
				return "river";
			case worldgen::FreshWaterFeature::Lake:
				return "lake";
			case worldgen::FreshWaterFeature::None:
				break;
		}
		return "none";
	}

	// The tile's biome as a JSON value: its name quoted, or null where the world holds none.
	std::string biomeJson(const worldgen::GeneratedWorld& world, worldgen::TileId tile) {
		if ((world.validFields & static_cast<uint32_t>(worldgen::WorldField::Biome)) == 0 || tile >= world.data.biome.size()) {
			return "null";
		}
		return std::format("\"{}\"", worldgen::biomeToString(static_cast<worldgen::Biome>(world.data.biome[tile])));
	}

	class WorldCreatorScene : public app::Scene {
	  public:
		const char* name() const override { return kSceneName; }
		std::string exportState() const override {
			return std::format(
				R"({{"scene":"world_creator","state":{},"globe":{},"site":{},"confirming":{}}})",
				static_cast<int>(model.getState()),
				globe.isReady() ? "true" : "false",
				selectedLanding ? "true" : "false",
				confirmDialog.get() != nullptr ? "true" : "false"
			);
		}

		void onEnter(app::App& app) override {
			owner = &app;
			LOG_INFO(Game, "WorldCreatorScene - Entering");
			theme::apply(ui());

			build();

			// Pre-fill a random seed so the field isn't blank on entry.
			// Uses the same mechanism as the Random button.
			model.randomizeSeed();
			syncPanelFromModel();
			refreshFooter();

			landingSitesView = owner->devServer().stateProvider("landingSites", [this] { return landingSitesJson(); });
		}

		void onExit() override {
			LOG_INFO(Game, "WorldCreatorScene - Exiting");
			landingSitesView.reset();
			survey.cancel();
		}

		void update(const app::FrameContext& frame) override {
			const auto dt = static_cast<float>(frame.dt);

			if (const worldgen::PlanetParams& params = model.getParams(); actualSpinShownFor != spinInputs(params)) {
				actualSpinShownFor = spinInputs(params);
				panel.showActualSpin(worldgen::settleSpin(params));
			}

			// A dialog closed by this frame's Escape mustn't also back the scene out.
			const bool dialogEscape = confirmDialog.get() != nullptr || dialogClosed;
			dialogClosed = false;
			if (theme::key(frame.input, sitka::Key::Escape).pressed() && !dialogEscape) {
				// ESC backs out: Configuring returns to the crew step of the New
				// Game flow; Generating/Reviewing keep bailing to the main menu.
				if (model.getState() == world_sim::WorldCreatorState::Configuring) {
					LOG_INFO(Game, "WorldCreatorScene: returning to party select");
					owner->scenes().switchTo(world_sim::scenes::PartySelect.name);
					return;
				}
				if (model.getState() == world_sim::WorldCreatorState::Generating) {
					model.cancelGeneration();
				}
				LOG_INFO(Game, "WorldCreatorScene: returning to main menu");
				owner->scenes().switchTo(world_sim::scenes::MainMenu.name);
				return;
			}

			globe.fitDisc(stageRect(), kGlobeFill);
			globe.update(dt);
			markerPulse += dt;

			auto state = model.getState();

			if (state == world_sim::WorldCreatorState::Generating) {
				auto prog = model.pollProgress();
				showProgress(prog.totalFraction, prog.stageName != nullptr ? prog.stageName : "");

				// Re-check after poll (state may have changed)
				auto newState = model.getState();
				if (newState != state) {
					// Anything other than a clean completion or a user cancel is an error
					if (newState == world_sim::WorldCreatorState::Configuring &&
						prog.state != worldgen::GenerationProgress::State::Cancelled) {
						setError("World generation failed. Adjust parameters and try again.");
						LOG_ERROR(Game, "WorldCreatorScene: generation ended without a result (state=%d)", static_cast<int>(prog.state));
					}
					onStateChanged(newState);
				}
			} else if (state == world_sim::WorldCreatorState::Reviewing) {
				takeSurveyResults();
				if (confirmDialog.get() == nullptr) {
					handleCameraKeys(frame.input, dt);
				}
			}

			enable(generateButton.get(), panel.seedIsValid() && assetLibraryLoaded());
			// Off while a pick resolves, and for a pick too close to the pole to land
			enable(acceptButton.get(), selectedLanding.has_value() && !selectedLanding->refused);

			const bool ready = model.getState() == world_sim::WorldCreatorState::Reviewing && globe.isReady();
			show(stageHint.get(), ready);
			show(vizDock.get(), ready);
			// Right-click cycling reaches modes the dock hasn't got; it then shows none.
			if (sitka::SegmentedControl* viz = vizControl.get(); viz != nullptr && viz->getSelected() != vizIndex()) {
				viz->setSelected(vizIndex());
			}
		}

		void render(float /*alpha*/) override {
			const sitka::Theme& theme = ui().getTheme();
			cedar::Primitives::clear(theme.get(tokens::color::bgVoid));

			int vpW = 0;
			int vpH = 0;
			cedar::Primitives::getLogicalViewport(vpW, vpH);

			world_sim::renderStarfield(theme, vpW, vpH, 5U, true);

			// No planet is shown until generation completes: the stage stays empty
			// while configuring, shows only the progress strip while generating, and
			// reveals the real globe once it is ready. Never a stand-in world.
			if (model.getState() != world_sim::WorldCreatorState::Reviewing || !globe.isReady()) {
				return;
			}

			// 3D pass first: Primitives batches flush after the scene, so the ui
			// composites on top of the blitted globe. The explicit flush paints
			// the starfield beneath the blit. The stage is laid out in ui px and
			// the scene draws in the window's logical px.
			const float			   scale = ui().getScale();
			const cedar::Rect rect = stageLogicalRect();
			cedar::Primitives::flush();
			globe.render(rect, owner->viewport());
			renderNoLandingGround(rect, scale, theme);
			renderSuggestedSites(rect, scale, theme);
			renderMarker(rect, scale, theme);
		}

	  private:
		app::App* owner = nullptr;

		world_sim::WorldCreatorModel model;
		// The bits of the parameters the spin is settled from, so a NaN compares equal to itself.
		using SpinInputs = std::array<uint64_t, 8>;
		static SpinInputs spinInputs(const worldgen::PlanetParams& params) {
			return {std::bit_cast<uint64_t>(params.starMass),	   std::bit_cast<uint64_t>(params.planetMass),
					std::bit_cast<uint64_t>(params.planetRadius),  std::bit_cast<uint64_t>(params.semiMajorAxis),
					std::bit_cast<uint64_t>(params.eccentricity),  std::bit_cast<uint64_t>(params.rotationRate),
					std::bit_cast<uint64_t>(params.axialTilt),	   std::bit_cast<uint64_t>(params.planetAge)};
		}
		std::optional<SpinInputs> actualSpinShownFor; // what the panel's actual-day readout is for

		world_sim::ParameterPanel		   panel{callbacks()};
		world_sim::WorldSurveyPanel		   surveyPanel;
		world_sim::LandingSiteDetailsPanel detailsPanel;

		sitka::Ref<sitka::Component>		  stage;
		sitka::Ref<sitka::Component>		  landingHost;
		sitka::Ref<sitka::Button>			  generateButton; // bottom of the sidebar
		sitka::Ref<sitka::Button>			  cancelButton;	  // bottom of the sidebar
		sitka::Ref<sitka::Text>			  statusText;
		sitka::Ref<sitka::Component>		  reviewActions; // Regenerate and Confirm, shown while reviewing
		sitka::Ref<sitka::Button>			  regenerateButton;
		sitka::Ref<sitka::Button>			  acceptButton;
		sitka::Ref<sitka::Text>			  escHint;
		sitka::Ref<sitka::Text>			  stageHint;
		sitka::Ref<sitka::Text>			  pickHintText;
		sitka::Ref<sitka::Text>			  errorText;
		sitka::Ref<sitka::Component>		  vizDock;
		sitka::Ref<sitka::SegmentedControl> vizControl;
		sitka::Ref<sitka::Component>		  progressStrip;
		sitka::Ref<sitka::Text>			  progressStage;
		sitka::Ref<sitka::Text>			  progressPercent;
		sitka::Ref<sitka::ProgressBar>	  progressBar;
		sitka::Ref<sitka::Dialog>			  confirmDialog;
		bool						  dialogClosed = false;

		world_sim::GlobeView globe;
		float				 markerPulse{0.0F};

		// Landing selection (Reviewing only). The survey's first site is selected when it finishes unless the
		// player has picked; each land-tile click resolves on the survey's worker. The crosshair stays at the
		// pick; the landing is where the crew really comes down, empty while its resolution is pending.
		worldgen::BiomeProvisionTable		 provisions{};
		world_sim::LandingSiteSurvey		 survey;
		std::vector<worldgen::globe::Landing>	 suggestedSites;
		bool								 pickMade{false};
		worldgen::LatLon					 selectedPick{};
		std::optional<worldgen::globe::Landing> selectedLanding;
		std::optional<std::size_t>			 selectedSuggestion;
		world_sim::LandingSiteDetails		 details;

		app::DevServer::Registration landingSitesView;

		// Stage (globe area) between the parameter sidebar and the right column, as the last layout put it.
		cedar::Rect stageRect() const {
			const sitka::Component* shown = stage.get();
			return shown != nullptr ? shown->screenBounds() : cedar::Rect{};
		}

		// The stage in the window's logical px, where the scene draws and /api/input points.
		cedar::Rect stageLogicalRect() {
			const float			   scale = ui().getScale();
			const cedar::Rect bounds = stageRect();
			return {bounds.x * scale, bounds.y * scale, bounds.width * scale, bounds.height * scale};
		}

		// Read each frame, so the markers follow the Settings switch.
		bool markersShown() const { return reviewing() && world_sim::UserSettings::Get().landing.showSuggestedSites; }

		world_sim::ParameterPanelCallbacks callbacks() {
			world_sim::ParameterPanelCallbacks cbs;
			cbs.onPresetChanged = [this](const std::string& val) {
				worldgen::Preset preset = worldgen::Preset::EarthLike;
				if (val == "desert_world")
					preset = worldgen::Preset::DesertWorld;
				else if (val == "ocean_world")
					preset = worldgen::Preset::OceanWorld;
				else if (val == "frozen_world")
					preset = worldgen::Preset::FrozenWorld;
				else if (val == "volcanic_world")
					preset = worldgen::Preset::VolcanicWorld;
				else if (val == "ancient_garden")
					preset = worldgen::Preset::AncientGarden;
				model.setPreset(preset);
				syncPanelFromModel();
			};
			cbs.onWaterAmount = [this](double v) {
				model.setWaterAmount(v);
			};
			cbs.onTectonicPlates = [this](double v) {
				model.setTectonicPlates(static_cast<int>(v));
			};
			cbs.onPlanetRadius = [this](double v) {
				model.setPlanetRadius(v);
			};
			cbs.onRotationRate = [this](double v) {
				model.setRotationRate(v);
			};
			cbs.onAxialTilt = [this](double degrees) {
				model.setAxialTilt(degrees);
			};
			cbs.onPlanetAge = [this](double v) {
				model.setPlanetAge(v);
			};
			cbs.onAtmosphere = [this](double v) {
				model.setAtmosphereStrength(v);
			};
			cbs.onStarTemperature = [this](double v) {
				model.setStarTemperature(v);
			};
			cbs.onSemiMajorAxis = [this](double v) {
				model.setSemiMajorAxis(v);
			};
			cbs.onEccentricity = [this](double v) {
				model.setEccentricity(v);
			};
			cbs.onResolutionChanged = [this](const std::string& val) {
				try {
					model.setGridSubdivision(static_cast<uint32_t>(std::stoul(val)));
				} catch (...) {}
			};
			cbs.onSeedChanged = [this](const std::string& s) {
				try {
					model.setSeed(std::stoull(s));
				} catch (...) {}
			};
			cbs.onRandomize = [this]() {
				model.randomizeSeed();
				syncPanelFromModel();
			};
			return cbs;
		}

		void build() {
			const sitka::Theme& theme = ui().getTheme();
			const float		 space3 = theme.get(tokens::spacing::space3);
			const float		 space4 = theme.get(tokens::spacing::space4);
			const sitka::Style	 mono = world_sim::text(
				 theme,
				 {.family = family::mono,
				  .size = tokens::fontSize::fsXs,
				  .color = tokens::color::textDim,
				  .tracking = tokens::letterSpacing::lsWide}
			 );

			sitka::Ref<sitka::Component> screen = root().addChild<sitka::Component>({
				.id = "world_creator",
				.size = {sitka::percent(100.0F), sitka::percent(100.0F)},
				.layout = {
					.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .padding = {0.0F, kMarginX, 0.0F, kMarginX}
				},
			});

			// Header: kicker over the title, the ESC hint at the right.
			sitka::Ref<sitka::Component> header = screen.addChild<sitka::Component>({
				.size = {sitka::percent(100.0F), kContentTop},
				.layout = {
					.display = sitka::Display::Flex,
					.padding = {20.0F, 0.0F, 0.0F, 0.0F},
					.alignItems = sitka::AlignItems::Start,
					.justifyContent = sitka::JustifyContent::SpaceBetween
				},
			});
			sitka::Ref<sitka::Component> titles = header.addChild<sitka::Component>({
				.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = 6.0F},
			});
			titles.addChild<sitka::Text>({
				.id = "wc_kicker",
				.style = world_sim::text(
					theme,
					{.family = family::mono,
					 .size = tokens::fontSize::fs2xs,
					 .color = tokens::color::textFaint,
					 .tracking = tokens::letterSpacing::lsWider}
				),
				.text = "// NEW GAME    STEP 03 / 03",
			});
			titles.addChild<sitka::Text>({
				.id = "wc_title",
				.style = world_sim::text(
					theme,
					{.family = family::display,
					 .size = tokens::fontSize::fs3xl,
					 .color = tokens::color::textBright,
					 .tracking = tokens::letterSpacing::lsWide}
				),
				.text = "Generate Planet",
			});
			escHint = header.addChild<sitka::Text>({
				.id = "wc_esc_hint",
				.style = world_sim::text(theme, {.size = tokens::fontSize::fsBase, .color = tokens::color::textDim}),
				.text = "ESC: Back to crew",
			});

			// The three columns.
			sitka::Ref<sitka::Component> columns = screen.addChild<sitka::Component>({
				.size = {sitka::percent(100.0F), 0.0F},
				.margin = {0.0F, 0.0F, kColumnGap, 0.0F},
				.layout = {.display = sitka::Display::Flex, .gap = kColumnGap, .flexGrow = 1.0F},
			});

			sitka::Ref<::theme::Panel> sidebar = columns.addChild<::theme::Panel>({
				.id = "wc_parameters",
				.size = {world_sim::ParameterPanel::kPanelWidth, sitka::kAuto},
				.title = "Parameters",
				.kicker = "Survey Config",
				.accent = ::theme::PanelAccent::Data,
			});
			if (const ::theme::Panel* shown = sidebar.get()) {
				sitka::Ref<sitka::Component> body = shown->body();
				model.setGridSubdivision(kInitialSubdivision);
				panel.build(body, theme);
				// Generate / Cancel pinned full-width to the bottom of the sidebar.
				generateButton = body.addChild<sitka::Button>({
					.id = "btn_wc_generate",
					.size = {sitka::percent(100.0F), 40.0F},
					.margin = {space3, 0.0F, 0.0F, 0.0F},
					.label = "Generate",
					.icon = "globe",
					.variant = sitka::ButtonVariant::Primary,
					.onPress = [this] { startGeneration(); },
				});
				cancelButton = body.addChild<sitka::Button>({
					.id = "btn_wc_cancel",
					.visible = false,
					.size = {sitka::percent(100.0F), 40.0F},
					.margin = {space3, 0.0F, 0.0F, 0.0F},
					.label = "Cancel",
					.onPress = [this] { model.cancelGeneration(); },
				});
			}

			stage = columns.addChild<sitka::Component>({
				.id = "wc_stage",
				.size = {0.0F, sitka::percent(100.0F)},
				.layout = {.flexGrow = 1.0F},
				.pointerEvents = sitka::PointerEvents::Auto,
				.onClick = [this](sitka::PointerEvent& event) { stageClick(event); },
				.onPointerDown = [this](sitka::PointerEvent& event) { stagePress(event); },
				.onPointerUp = [this](sitka::PointerEvent& event) { globe.handleInput(event, stageRect(), true); },
				.onPointerMove = [this](sitka::PointerEvent& event) { globe.handleInput(event, stageRect(), true); },
			});
			if (sitka::Component* shownStage = stage.get()) {
				shownStage->setOnPointer(sitka::PointerEvent::Type::Wheel, [this](sitka::PointerEvent& event) {
					if (reviewing()) {
						globe.handleInput(event, stageRect(), true);
					}
				});
				shownStage->setOnPointer(sitka::PointerEvent::Type::Cancel, [this](sitka::PointerEvent& event) {
					globe.handleInput(event, stageRect(), true);
				});
			}
			buildStage(theme, mono);

			sitka::Ref<sitka::Component> right = columns.addChild<sitka::Component>({
				.id = "wc_right",
				.size = {kRightColW, sitka::kAuto},
				.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = kColumnGap},
			});
			surveyPanel.mount(
				right.addChild<sitka::Component>(
					{.id = "wc_survey", .layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column}}
				),
				theme
			);
			landingHost = right.addChild<sitka::Component>({
				.id = "wc_landing",
				.visible = false,
				.size = {sitka::percent(100.0F), 0.0F},
				.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .flexGrow = 1.0F},
			});
			detailsPanel.mount(landingHost, theme);

			// Footer: a hairline, then Back | status | actions.
			sitka::Ref<sitka::Component> footer = screen.addChild<sitka::Component>({
				.size = {sitka::percent(100.0F), kFooterHeight},
				.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = 15.0F},
			});
			footer.addChild<sitka::Rectangle>(
				{.size = {sitka::percent(100.0F), 1.0F}, .style = {.backgroundColor = theme.get(tokens::color::lineHairline)}}
			);
			sitka::Ref<sitka::Component> bar = footer.addChild<sitka::Component>({
				.id = "wc_footer",
				.size = {sitka::percent(100.0F), 40.0F},
				.layout = {.display = sitka::Display::Flex, .gap = space4, .alignItems = sitka::AlignItems::Center},
			});
			bar.addChild<sitka::Button>({
				.id = "btn_wc_back",
				.size = {120.0F, 40.0F},
				.label = "Back",
				.icon = "chevronLeft",
				.onPress = [this] { goBackToParty(); },
			});
			sitka::Style status = mono;
			status.textAlign = cedar::HorizontalAlign::Center;
			statusText = bar.addChild<sitka::Text>({
				.id = "wc_status",
				.size = {0.0F, sitka::kAuto},
				.layout = {.flexGrow = 1.0F},
				.style = status,
				.text = "Awaiting generation",
			});
			reviewActions = bar.addChild<sitka::Component>({
				.id = "wc_footer_actions",
				.visible = false,
				.layout = {.display = sitka::Display::Flex, .gap = space3, .alignItems = sitka::AlignItems::Center},
			});
			regenerateButton = reviewActions.addChild<sitka::Button>({
				.id = "btn_wc_regenerate",
				.size = {150.0F, 40.0F},
				.label = "Regenerate",
				.icon = "refresh",
				.variant = sitka::ButtonVariant::Ghost,
				.onPress = [this] { startGeneration(); },
			});
			acceptButton = reviewActions.addChild<sitka::Button>({
				.id = "btn_wc_accept",
				.size = {230.0F, 40.0F},
				.label = "Confirm Landing Site",
				.icon = "rocket",
				.variant = sitka::ButtonVariant::Primary,
				.onPress = [this] { openConfirmDialog(); },
			});

			surveyPanel.setWorld(nullptr);
		}

		// What sits over the globe: the crosshair hint at the top, the viz dock, the pick hint and the
		// progress strip at the foot, and a failed generation's error.
		void buildStage(const sitka::Theme& theme, const sitka::Style& mono) {
			const float space4 = theme.get(tokens::spacing::space4);
			sitka::Style	hint = mono;
			hint.textAlign = cedar::HorizontalAlign::Center;
			stageHint = stage.addChild<sitka::Text>({
				.id = "wc_stage_hint",
				.visible = false,
				.layout = {.position = sitka::Position::Absolute, .inset = {.top = space4, .right = 0.0F, .left = 0.0F}},
				.style = hint,
				.text = "Click the surface to set your descent vector",
			});

			sitka::Style pick = world_sim::text(
				theme, {.size = tokens::fontSize::fsMd, .color = tokens::color::statusWarn, .align = cedar::HorizontalAlign::Center}
			);
			pickHintText = stage.addChild<sitka::Text>({
				.id = "wc_pick_hint",
				.visible = false,
				.layout = {.position = sitka::Position::Absolute, .inset = {.right = 0.0F, .bottom = 60.0F, .left = 0.0F}},
				.style = pick,
				.text = "Select a land tile to start the colony",
			});

			vizDock = stage.addChild<sitka::Component>({
				.id = "wc_viz_dock",
				.visible = false,
				.layout = {
					.display = sitka::Display::Flex,
					.justifyContent = sitka::JustifyContent::Center,
					.position = sitka::Position::Absolute,
					.inset = {.right = 0.0F, .bottom = space4, .left = 0.0F}
				},
			});
			vizControl = vizDock.addChild<sitka::SegmentedControl>({
				.id = "wc_viz",
				.options = {"Terrain", "Biomes", "Temp", "Rain"},
				.selected = 0,
				.tone = sitka::Tone::Info,
				.controlSize = sitka::ControlSize::Sm,
				.onChange = [this](int index) {
					if (index >= 0 && static_cast<size_t>(index) < kVizModes.size()) {
						globe.setColorMode(kVizModes[static_cast<size_t>(index)]);
					}
				},
			});

			// Centered progress strip: teal stage label left, amber percent right.
			progressStrip = stage.addChild<sitka::Component>({
				.id = "wc_progress",
				.visible = false,
				.layout = {
					.display = sitka::Display::Flex,
					.flexDirection = sitka::FlexDirection::Column,
					.gap = 6.0F,
					.alignItems = sitka::AlignItems::Center,
					.position = sitka::Position::Absolute,
					.inset = {.right = 0.0F, .bottom = theme.get(tokens::spacing::space12) - 3.0F, .left = 0.0F}
				},
			});
			sitka::Ref<sitka::Component> labels = progressStrip.addChild<sitka::Component>({
				.size = {420.0F, sitka::kAuto},
				.layout = {.display = sitka::Display::Flex, .justifyContent = sitka::JustifyContent::SpaceBetween},
			});
			sitka::Style			   stageStyle = mono;
			stageStyle.color = theme.get(tokens::color::dataBright);
			progressStage = labels.addChild<sitka::Text>({.id = "wc_progress_stage", .style = stageStyle, .text = "Starting..."});
			sitka::Style percent = mono;
			percent.color = theme.get(tokens::color::accentBright);
			progressPercent = labels.addChild<sitka::Text>({.id = "wc_progress_percent", .style = percent, .text = "0%"});
			progressBar = progressStrip.addChild<sitka::ProgressBar>(
				{.id = "wc_progress_bar",
				 .size = {420.0F, sitka::kAuto},
				 .value = 0.0F,
				 .tone = sitka::Tone::Info,
				 .controlSize = sitka::ControlSize::Sm}
			);

			errorText = stage.addChild<sitka::Text>({
				.id = "wc_error",
				.visible = false,
				.layout = {.position = sitka::Position::Absolute, .inset = {.bottom = 12.0F, .left = 0.0F}},
				.style = world_sim::text(theme, {.size = tokens::fontSize::fsMd, .color = tokens::color::statusCrit}),
			});
		}

		// A dev switch from the splash can reach this scene while the library still loads on its worker, and the
		// survey's provisions are read from it, so a planet is generated only once it has loaded.
		static bool assetLibraryLoaded() {
			const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			return !registry.loadProgress().started.load() || registry.isLoadComplete();
		}

		bool reviewing() const { return model.getState() == world_sim::WorldCreatorState::Reviewing && globe.isReady(); }

		int vizIndex() const {
			for (size_t i = 0; i < kVizModes.size(); ++i) {
				if (kVizModes[i] == globe.colorMode())
					return static_cast<int>(i);
			}
			return -1;
		}

		// A press on the globe holds it, the stage holding the pointer until the release; it picks nothing. A press
		// that bubbled up from an interactive child (the viz dock's segments) is that child's.
		void stagePress(sitka::PointerEvent& event) {
			if (!reviewing() || !pressedOnStage(event)) {
				return;
			}
			if (globe.handleInput(event, stageRect(), true) && globe.isPressed()) {
				if (sitka::Component* shown = stage.get()) {
					shown->capturePointer();
				}
			}
		}

		// The target of the press, or every component between it and the stage, answers no pointer of its own.
		bool pressedOnStage(const sitka::PointerEvent& event) const {
			const sitka::Component* shownStage = stage.get();
			for (const sitka::Component* component = event.target; component != nullptr && component != shownStage;
				 component = component->parent().get()) {
				if (component->handlesPointer()) {
					return false;
				}
			}
			return true;
		}

		// The ui's click: a left press released within sitka::kDragThreshold of where it went down, inside the stage,
		// with the globe unturned (GlobeView turns it only past the same threshold). Selects the shown marker under
		// the press, else the tile there.
		void stageClick(sitka::PointerEvent& event) {
			const cedar::Rect rect = stageRect();
			if (!reviewing() || globe.pressTurnedGlobe() || !rect.contains(event.screen) || !pressedOnStage(event)) {
				return;
			}
			const cedar::Vec2 pressPoint = globe.lastPressPoint();
			if (const std::optional<std::size_t> marker = markerAt(pressPoint, rect)) {
				selectSuggestion(*marker);
				setPickHint(false);
			} else if (auto picked = globe.pick(pressPoint, rect)) {
				trySelectSite(*picked);
			}
		}

		// The shown marker nearest `position` within the hit radius; `position` and `rect` in ui px.
		std::optional<std::size_t> markerAt(cedar::Vec2 position, const cedar::Rect& rect) const {
			if (!markersShown()) {
				return std::nullopt;
			}
			std::optional<std::size_t> nearest;
			float					   nearestSquared = kSuggestedMarkerHitRadius * kSuggestedMarkerHitRadius;
			for (std::size_t index = 0; index < suggestedSites.size(); ++index) {
				const MarkerPlacement marker = placeMarker(suggestedSites[index], rect);
				if (!marker.onScreen) {
					continue;
				}
				const float squared = (marker.x - position.x) * (marker.x - position.x) + (marker.y - position.y) * (marker.y - position.y);
				if (squared <= nearestSquared) {
					nearestSquared = squared;
					nearest = index;
				}
			}
			return nearest;
		}

		// A suggested site's marker in `rect`'s space: projected when the site is on the near side, on screen when it
		// is also inside the stage, the only markers drawn or hit.
		struct MarkerPlacement {
			bool  nearSide{};
			bool  onScreen{};
			float x{};
			float y{};
		};
		MarkerPlacement placeMarker(const worldgen::globe::Landing& site, const cedar::Rect& rect) const {
			MarkerPlacement placement;
			placement.nearSide = globe.projectLatLon(worldgen::globe::latLonOf(site.origin), rect, placement.x, placement.y);
			placement.onScreen = placement.nearSide && placement.x >= rect.x && placement.x <= rect.x + rect.width &&
								 placement.y >= rect.y && placement.y <= rect.y + rect.height;
			return placement;
		}

		void setError(const std::string& message) {
			if (sitka::Text* error = errorText.get()) {
				error->setText(message);
			}
		}

		void showProgress(float fraction, const std::string& stageName) {
			if (sitka::Text* label = progressStage.get(); label != nullptr && label->getText() != stageName) {
				label->setText(stageName);
			}
			if (sitka::Text* percent = progressPercent.get()) {
				percent->setText(std::format("{}%", static_cast<int>(fraction * 100.0F)));
			}
			if (sitka::ProgressBar* bar = progressBar.get()) {
				bar->setValue(std::clamp(fraction, 0.0F, 1.0F));
			}
		}

		void setPickHint(bool shown) { show(pickHintText.get(), shown); }

		// Show/hide footer actions for the current model state.
		void refreshFooter() {
			const auto state = model.getState();
			const bool configuring = state == world_sim::WorldCreatorState::Configuring;
			const bool generating = state == world_sim::WorldCreatorState::Generating;
			const bool review = state == world_sim::WorldCreatorState::Reviewing;
			show(generateButton.get(), configuring);
			show(cancelButton.get(), generating);
			show(reviewActions.get(), review);
			show(progressStrip.get(), generating);
			show(landingHost.get(), review && pickMade);
			if (sitka::Text* error = errorText.get()) {
				show(error, configuring && !error->getText().empty());
			}
			if (sitka::Text* hint = escHint.get()) {
				hint->setText(configuring ? "ESC: Back to crew" : "ESC: Back to menu");
			}

			if (sitka::Text* status = statusText.get()) {
				const sitka::Theme& theme = ui().getTheme();
				sitka::Style		 style = status->getDeclaredStyle();
				const bool surveyed = review && !survey.surveying();
				style.color = theme.get(
					!surveyed				 ? tokens::color::textDim
					: suggestedSites.empty() ? tokens::color::statusWarn
											 : tokens::color::statusOk
				);
				status->setStyle(style);
				switch (state) {
					case world_sim::WorldCreatorState::Configuring:
						status->setText("Awaiting generation");
						break;
					case world_sim::WorldCreatorState::Generating:
						status->setText("Generating world...");
						break;
					case world_sim::WorldCreatorState::Reviewing:
						status->setText(
							!surveyed				 ? "Surveying landing sites..."
							: suggestedSites.empty() ? "World ready - no recommended landing sites"
													 : "World ready - suitable for colonization"
						);
						break;
				}
			}
		}

		void syncPanelFromModel() {
			const auto& p = model.getParams();
			panel.syncValues(
				p.waterAmount * 100.0, // fraction -> percent for UI
				p.tectonicPlateCount,
				p.planetRadius,
				p.rotationRate,
				p.axialTilt,
				p.planetAge,
				p.atmosphereStrength,
				p.starTemperature,
				p.semiMajorAxis,
				p.eccentricity,
				p.seed
			);
		}

		void startGeneration() {
			if (!panel.seedIsValid() || !assetLibraryLoaded()) {
				return;
			}
			provisions = assets::biomeProvisionsFromDefinitions(assets::AssetRegistry::Get());

			// Blank seed means "surprise me": pick a fresh seed each run so regenerating
			// doesn't silently reproduce the identical world from the preset default.
			if (panel.seedIsEmpty()) {
				model.randomizeSeed();
				syncPanelFromModel();
			}

			setError("");
			survey.cancel();
			suggestedSites.clear();
			clearSelection();
			setPickHint(false);
			showProgress(0.0F, "Starting...");

			model.startGeneration();
			panel.setGenerating(true);
			surveyPanel.setWorld(nullptr);
			refreshFooter();
		}

		void onStateChanged(world_sim::WorldCreatorState newState) {
			if (newState == world_sim::WorldCreatorState::Reviewing) {
				panel.setGenerating(false);

				if (auto result = model.getResult()) {
					globe.setWorld(result);
					surveyPanel.setWorld(result);
					clearSelection();
					suggestedSites.clear();
					survey.start(result, provisions, worldgen::SuggestedSiteQuery{});
				}
				refreshFooter();
				return;
			}
			if (newState == world_sim::WorldCreatorState::Configuring) {
				panel.setGenerating(false);
				clearSelection();
			}
			refreshFooter();
		}

		void openConfirmDialog() {
			sitka::Component* opener = acceptButton.get();
			if (!selectedLanding || opener == nullptr || confirmDialog.get() != nullptr)
				return;
			confirmDialog = sitka::Dialog::open(
				*opener,
				{.title = "Commit to Descent", .kicker = "Confirm", .panelSize = {440.0F, sitka::kAuto}, .footer = true, .onClose = [this] {
					 dialogClosed = true;
				 }}
			);
			const sitka::Dialog* dialog = confirmDialog.get();
			if (dialog == nullptr) {
				return;
			}
			dialog->content().addChild<sitka::Text>({
				.id = "confirm_body",
				.size = {sitka::percent(100.0F), sitka::kAuto},
				.style = world_sim::text(ui().getTheme(), {.size = tokens::fontSize::fsMd}),
				.text = std::format(
					"Your colony will begin at {} - {}. Once you commit, there is no turning back.",
					details.coords,
					details.biomeName.empty() ? "unknown terrain" : details.biomeName
				),
				.wrap = true,
			});
			sitka::Ref<sitka::Component> actions = dialog->footer();
			actions.addChild<sitka::Button>({
				.id = "btn_descent_cancel",
				.label = "Cancel",
				.onPress = [this] {
					if (sitka::Dialog* shown = confirmDialog.get())
						shown->close();
				},
			});
			actions.addChild<sitka::Button>({
				.id = "btn_begin_descent",
				.label = "Begin Descent",
				.icon = "rocket",
				.variant = sitka::ButtonVariant::Primary,
				.onPress = [this] {
					if (sitka::Dialog* shown = confirmDialog.get())
						shown->close();
					land();
				},
			});
		}

		void handleCameraKeys(const sitka::InputSnapshot& input, float dt) {
			// While the seed field is focused, keys belong to it (text editing,
			// cursor arrows), not the camera.
			if (panel.isSeedFocused())
				return;

			const auto down = [&input](sitka::Key key) {
				return theme::key(input, key).down;
			};
			const float step = kKeyPanRate * dt;
			float		dYaw = 0.0F;
			float		dPitch = 0.0F;
			if (down(sitka::Key::Left) || down(sitka::Key::A))
				dYaw += step;
			if (down(sitka::Key::Right) || down(sitka::Key::D))
				dYaw -= step;
			if (down(sitka::Key::Up) || down(sitka::Key::W))
				dPitch += step;
			if (down(sitka::Key::Down) || down(sitka::Key::S))
				dPitch -= step;
			if (dYaw != 0.0F || dPitch != 0.0F)
				globe.panCamera(dYaw, dPitch);
		}

		void clearSelection() {
			pickMade = false;
			selectedLanding.reset();
			selectedSuggestion.reset();
		}

		// The survey's results as they arrive: the suggested sites once, and each pick's landing.
		void takeSurveyResults() {
			if (std::optional<std::vector<worldgen::globe::Landing>> sites = survey.takeSites()) {
				suggestedSites = std::move(*sites);
				LOG_INFO(Game, "WorldCreatorScene: %zu suggested landing sites", suggestedSites.size());
				if (!pickMade && !suggestedSites.empty()) {
					selectSuggestion(0);
				} else {
					matchSuggestion();
				}
				refreshFooter();
			}
			if (std::optional<world_sim::LandingSiteSurvey::ResolvedPick> resolved = survey.takeResolved()) {
				const bool current = pickMade && !selectedLanding && resolved->pick.latDeg == selectedPick.latDeg &&
									 resolved->pick.lonDeg == selectedPick.lonDeg;
				if (current) {
					showLanding(std::move(resolved->landing));
				}
			}
		}

		// A suggested site needs no resolution: its landing is already the survey's.
		void selectSuggestion(std::size_t index) {
			const worldgen::globe::Landing& site = suggestedSites[index];
			selectedPick = worldgen::globe::latLonOf(site.origin);
			pickMade = true;
			showLanding(site);
		}

		void showLanding(worldgen::globe::Landing landing) {
			selectedLanding = std::move(landing);
			matchSuggestion();
			refreshDetails();
			refreshFooter();
			LOG_INFO(
				Game,
				"WorldCreatorScene: pick lat=%.2f lon=%.2f lands on tile=%u feature=%d",
				selectedPick.latDeg,
				selectedPick.lonDeg,
				selectedLanding->tile,
				static_cast<int>(selectedLanding->feature)
			);
		}

		// The suggested site whose origin is the shown landing's, if any.
		void matchSuggestion() {
			selectedSuggestion.reset();
			if (!selectedLanding) {
				return;
			}
			for (std::size_t index = 0; index < suggestedSites.size(); ++index) {
				if (suggestedSites[index].origin == selectedLanding->origin) {
					selectedSuggestion = index;
					return;
				}
			}
		}

		// A land-tile click moves the crosshair at once; its landing resolves on the survey's worker.
		void trySelectSite(worldgen::LatLon picked) {
			auto result = model.getResult();
			if (!result || !result->grid)
				return;

			const worldgen::TileId tile = result->grid->fromLatLon(picked.latDeg, picked.lonDeg);

			// Pick errors (clicking water) surface as a short hint at the bottom;
			// selecting a valid tile clears it.
			if (worldgen::isWaterTile(*result, tile)) {
				setPickHint(true);
				return;
			}

			selectedPick = picked;
			pickMade = true;
			selectedLanding.reset();
			selectedSuggestion.reset();
			survey.resolve(picked);
			setPickHint(false);
			refreshDetails();
			refreshFooter();
		}

		void refreshDetails() {
			auto result = model.getResult();
			if (!pickMade || !result) {
				return;
			}
			if (selectedLanding) {
				details = world_sim::buildLandingSiteDetails(*result, *selectedLanding, selectedPick.latDeg, selectedPick.lonDeg);
				detailsPanel.show(details);
			} else {
				detailsPanel.showSurveying(world_sim::landingCoordinates(selectedPick.latDeg, selectedPick.lonDeg));
			}
		}

		void land() {
			auto result = model.getResult();
			if (!selectedLanding || !result)
				return;

			const worldgen::LatLon origin = worldgen::globe::latLonOf(selectedLanding->origin);
			LOG_INFO(
				Game,
				"WorldCreatorScene: landing lat=%.5f lon=%.5f",
				origin.latDeg,
				origin.lonDeg
			);

			auto config = std::make_unique<world_sim::GameStartConfig>();
			config->source = world_sim::GameStartConfig::Source::NewGame;
			config->world = result;
			config->landing = *selectedLanding;
			config->party = world_sim::NewGameSetup::Get().party;
			world_sim::GameStartConfig::SetPending(std::move(config));
			owner->scenes().switchTo(world_sim::scenes::GameLoading.name);

			// Last, so that nothing in a save can keep the game from starting
			if (world_sim::WorldSaver* const saver = owner->context<world_sim::GameContext>().worldSaver; saver != nullptr) {
				saver->save(std::move(result));
			}
		}

		void goBackToParty() {
			if (model.getState() == world_sim::WorldCreatorState::Generating) {
				model.cancelGeneration();
			}
			owner->scenes().switchTo(world_sim::scenes::PartySelect.name);
		}

		// The ground round each pole where nobody can land: darkened, with a thin edge, in logical px.
		void renderNoLandingGround(const cedar::Rect& rect, float scale, const sitka::Theme& theme) const {
			cedar::Color fill = theme.get(tokens::color::bgVoid);
			fill.a = kNoLandingFillAlpha;
			const cedar::Color edge = theme.get(tokens::color::textDim);
			cedar::Primitives::pushClip(rect);
			for (const bool north : {true, false}) {
				const std::vector<cedar::Vec2> outline = globe.groundRoundPole(north, worldgen::kUnbuildablePoleMeters, rect);
				if (outline.size() < 3) {
					continue;
				}
				std::vector<std::uint16_t> indices;
				for (std::uint16_t corner = 1; corner + 1U < outline.size(); ++corner) {
					indices.insert(indices.end(), {std::uint16_t{0}, corner, static_cast<std::uint16_t>(corner + 1U)});
				}
				cedar::Primitives::drawTriangles({
					.vertices = outline.data(),
					.indices = indices.data(),
					.vertexCount = outline.size(),
					.indexCount = indices.size(),
					.color = fill,
				});
				cedar::Primitives::drawPolyline({.points = outline, .width = kNoLandingStroke * scale, .color = edge, .closed = true});
			}
			cedar::Primitives::popClip();
		}

		// Suggested site markers on screen, in logical px, sized in ui px by `scale`: a diamond for a
		// river site, a circle for a lake site. Static; the pulse is the selection's.
		void renderSuggestedSites(const cedar::Rect& rect, float scale, const sitka::Theme& theme) const {
			if (!markersShown()) {
				return;
			}
			const cedar::Color outline = theme.get(tokens::color::data);
			const cedar::Color dot = theme.get(tokens::color::dataBright);
			const float				radius = kSuggestedMarkerRadius * scale;
			const float				stroke = kSuggestedMarkerStroke * scale;
			for (const worldgen::globe::Landing& site : suggestedSites) {
				const MarkerPlacement marker = placeMarker(site, rect);
				if (!marker.onScreen) {
					continue;
				}
				const float x = marker.x;
				const float y = marker.y;
				if (site.feature == worldgen::FreshWaterFeature::River) {
					const std::array<cedar::Vec2, 4> corners{{{x, y - radius}, {x + radius, y}, {x, y + radius}, {x - radius, y}}};
					cedar::Primitives::drawPolyline({
						.points = corners,
						.width = stroke,
						.color = outline,
						.join = cedar::Primitives::LineJoin::Miter,
						.closed = true,
					});
				} else {
					cedar::Primitives::drawCircle({
						.center = {x, y},
						.radius = radius,
						.style = {
							.fill = cedar::Color{0.0F, 0.0F, 0.0F, 0.0F},
							.border = cedar::BorderStyle{.color = outline, .width = stroke}
						},
					});
				}
				cedar::Primitives::drawCircle({.center = {x, y}, .radius = kSuggestedMarkerDotRadius * scale, .style = {.fill = dot}});
			}
		}

		// /api/state?what=landingSites (landing-sites.md section 9). Marker positions are the window's logical px.
		std::string landingSitesJson() {
			const std::shared_ptr<const worldgen::GeneratedWorld> world = model.getResult();
			const cedar::Rect								  rect = stageLogicalRect();
			const bool											  globeShown = reviewing();

			std::string sites;
			for (std::size_t index = 0; index < suggestedSites.size(); ++index) {
				const worldgen::globe::Landing& site = suggestedSites[index];
				const worldgen::LatLon		 origin = worldgen::globe::latLonOf(site.origin);
				const MarkerPlacement		 marker = globeShown ? placeMarker(site, rect) : MarkerPlacement{};
				sites += std::format(
					R"({}{{"index":{},"latDeg":{},"lonDeg":{},"kind":"{}","biome":{},"onScreen":{},"x":{},"y":{}}})",
					index == 0 ? "" : ",",
					index,
					origin.latDeg,
					origin.lonDeg,
					featureName(site.feature),
					world ? biomeJson(*world, site.tile) : "null",
					marker.onScreen,
					marker.nearSide ? std::format("{}", marker.x) : "null",
					marker.nearSide ? std::format("{}", marker.y) : "null"
				);
			}

			std::string selection = "null";
			if (pickMade) {
				std::string landing =
					R"("landingLatDeg":null,"landingLonDeg":null,"biome":null,"feature":null,"recommended":null,"refused":null)";
				if (selectedLanding) {
					const worldgen::LatLon origin = worldgen::globe::latLonOf(selectedLanding->origin);
					landing = std::format(
						R"("landingLatDeg":{},"landingLonDeg":{},"biome":{},"feature":"{}","recommended":{},"refused":{})",
						origin.latDeg,
						origin.lonDeg,
						world ? biomeJson(*world, selectedLanding->tile) : "null",
						featureName(selectedLanding->feature),
						selectedLanding->recommended(),
						selectedLanding->refused
					);
				}
				selection = std::format(
					R"({{"pickLatDeg":{},"pickLonDeg":{},"suggestedIndex":{},{}}})",
					selectedPick.latDeg,
					selectedPick.lonDeg,
					selectedSuggestion ? std::to_string(*selectedSuggestion) : "null",
					landing
				);
			}

			return std::format(
				R"({{"surveying":{},"resolving":{},"markersShown":{},"cameraMoving":{},"sites":[{}],"selection":{}}})",
				survey.surveying(),
				pickMade && !selectedLanding,
				markersShown(),
				globe.isCameraMoving(),
				sites,
				selection
			);
		}

		// Landing marker: pulsing crosshair ring on the selected site, in logical px, sized in ui px by `scale`.
		void renderMarker(const cedar::Rect& rect, float scale, const sitka::Theme& theme) const {
			float sx = 0.0F;
			float sy = 0.0F;
			if (!pickMade || !globe.projectLatLon(selectedPick, rect, sx, sy)) {
				return;
			}
			const cedar::Color accent = theme.get(tokens::color::accent);
			cedar::Color		ring = accent;
			const float				pulse = 0.5F + 0.5F * std::sin(markerPulse * 4.0F);
			ring.a = 0.9F - pulse * 0.5F;
			const float ringR = (9.0F + pulse * 4.0F) * scale;
			cedar::Primitives::drawCircle({
				.center = {sx, sy},
				.radius = ringR,
				.style = {
					.fill = cedar::Color{0.0F, 0.0F, 0.0F, 0.0F}, .border = cedar::BorderStyle{.color = ring, .width = 1.5F * scale}
				},
			});
			cedar::Primitives::drawCircle({.center = {sx, sy}, .radius = 2.5F * scale, .style = {.fill = accent}});
			const float							  tickIn = 13.0F * scale;
			const float							  tickLength = 6.0F * scale;
			const std::array<cedar::Vec2, 4> dirs{{{1.0F, 0.0F}, {-1.0F, 0.0F}, {0.0F, 1.0F}, {0.0F, -1.0F}}};
			for (const auto& d : dirs) {
				cedar::Primitives::drawLine(
					{.start = {sx + d.x * tickIn, sy + d.y * tickIn},
					 .end = {sx + d.x * (tickIn + tickLength), sy + d.y * (tickIn + tickLength)},
					 .style = {.color = accent, .width = 1.5F * scale}}
				);
			}
		}
	};

} // namespace

namespace world_sim::scenes {
	extern const world_sim::SceneInfo WorldCreator = {kSceneName, []() { return std::make_unique<WorldCreatorScene>(); }};
} // namespace world_sim::scenes
