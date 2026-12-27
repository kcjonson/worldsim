// Settings Scene - game options.
//
// Options screen: a title, then the interface size, the landing settings, and the drawing settings, each
// under its kicker, one switch (or choice) each, the drawing settings led by three one-shot presets that set
// the helper switches and the foundation tool together. Every change applies at once and is saved to the settings
// file as it changes: the interface size is the App's ui.scale, the rest world_sim::UserSettings. A save that fails,
// here or in the game, shows a line over Back until one works. Opened over the main menu or the paused game, ESC or
// Back pops it; reached by name (--scene, the dev server's control), with nothing under it, they go to the main menu.

#include "SettingsScene.h"

#include "SceneTypes.h"
#include "UserSettings.h"
#include "scenes/shared/SalalUi.h"
#include <theme/Theme.h>

#include <application/App.h>
#include <cedar/primitives/Primitives.h>
#include <theme/InterfaceScale.h>
#include <theme/Keys.h>
#include <sitka/components/Button.h>
#include <sitka/components/SegmentedControl.h>
#include <sitka/components/Toggle.h>
#include <sitka/shapes/Text.h>
#include <cedar/utils/Log.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace {

	constexpr const char* kSceneName = "settings";
	constexpr float		  kColX = 80.0F;
	constexpr float		  kRowWidth = 480.0F;
	constexpr float		  kScrollbarReserve = 16.0F; // so a row never sits under the list's scrollbar

	// A push applies at the frame's scene step, so two presses in one frame would queue two Settings.
	bool pushQueued = false;

	namespace tokens = world_sim::tokens;
	namespace family = sitka::tokens::font::family;

	std::string formatNumber(float value) {
		char text[32];
		std::snprintf(text, sizeof(text), "%g", static_cast<double>(value));
		return text;
	}

	std::vector<std::string> interfaceSizeLabels() {
		std::vector<std::string> labels;
		for (const float size : theme::kInterfaceSizes) {
			labels.push_back(std::to_string(std::lround(size * 100.0F)) + "%");
		}
		return labels;
	}

	struct PresetButton {
		const char*				 id;
		const char*				 label;
		world_sim::DrawingPreset preset;
	};

	constexpr std::array<PresetButton, 3> kPresets{{
		{"drawing_preset_basic", "Basic", world_sim::DrawingPreset::Basic},
		{"drawing_preset_freeform", "Freeform", world_sim::DrawingPreset::Freeform},
		{"drawing_preset_helpers", "Freeform with helpers", world_sim::DrawingPreset::FreeformWithHelpers},
	}};

	struct SettingsArgs {
		bool overAnotherScene = false;
	};

	class SettingsScene : public app::TypedScene<SettingsArgs> {
	  public:
		explicit SettingsScene(SettingsArgs args)
			: overAnotherScene(args.overAnotherScene) {}

		void onEnter(app::App& app) override {
			pushQueued = false;
			owner = &app;
			LOG_INFO(Game, "SettingsScene - Entering");
			theme::apply(ui());
			build();
		}

		void update(const app::FrameContext& frame) override {
			if (theme::key(frame.input, sitka::Key::Escape).pressed()) {
				back();
			}
		}

		void render(float /*alpha*/) override { cedar::Primitives::clear(ui().getTheme().get(tokens::color::bgVoid)); }

		void onExit() override { LOG_INFO(Game, "SettingsScene - Exiting"); }

		std::string exportState() const override { return R"({"scene": "settings"})"; }
		const char* name() const override { return kSceneName; }

	  private:
		void back() {
			if (overAnotherScene) {
				owner->scenes().pop();
			} else {
				owner->scenes().switchTo(world_sim::scenes::MainMenu.name);
			}
		}

		void saveSettings() {
			world_sim::UserSettings::Get().save(owner->settings());
			showWhetherSaved();
		}

		void showWhetherSaved() {
			if (sitka::Text* line = saveError.get()) {
				line->setVisible(world_sim::UserSettings::Get().lastSaveFailed());
			}
		}

		void applyPreset(world_sim::DrawingPreset preset, const char* label) {
			world_sim::DrawingSettings& drawing = world_sim::UserSettings::Get().drawing;
			drawing = world_sim::withPreset(drawing, preset);
			for (const auto& [field, toggle] : drawingToggles) {
				if (sitka::Toggle* shown = toggle.get()) {
					shown->setOn(*field);
				}
			}
			LOG_INFO(
				Game, "Setting: drawing preset -> %s (foundation tool %s)", label, world_sim::foundationToolName(drawing.foundationTool)
			);
			saveSettings();
		}

		void build() {
			const sitka::Theme& theme = ui().getTheme();
			const sitka::Style	 description = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::textDim});
			const sitka::Style	 kicker = world_sim::text(
				 theme,
				 {.family = family::mono,
				  .size = tokens::fontSize::fs2xs,
				  .color = tokens::color::textFaint,
				  .tracking = tokens::letterSpacing::lsWider}
			 );

			const float space2 = theme.get(tokens::spacing::space2);
			const float space4 = theme.get(tokens::spacing::space4);
			const float space6 = theme.get(tokens::spacing::space6);
			const float space8 = theme.get(tokens::spacing::space8);

			// The title and Back stay put; the settings between them scroll on a canvas shorter than the
			// reference. The bottom padding keeps Back clear of the ESC hint.
			sitka::Ref<sitka::Component> column = root().addChild<sitka::Component>({
				.id = "settings",
				.size = {sitka::percent(100.0F), sitka::percent(100.0F)},
				.layout = {
					.display = sitka::Display::Flex,
					.flexDirection = sitka::FlexDirection::Column,
					.gap = space4,
					.padding = {space6, 0.0F, space8, kColX},
					.alignItems = sitka::AlignItems::Start,
				},
			});
			column.addChild<sitka::Text>({
				.id = "settings_title",
				.layout = {.flexShrink = 0.0F},
				.style = world_sim::text(
					theme,
					{.family = family::display,
					 .size = tokens::fontSize::fs4xl,
					 .color = tokens::color::textBright,
					 .tracking = tokens::letterSpacing::lsWider}
				),
				.text = "Settings",
			});

			sitka::Ref<sitka::Component> list = column.addChild<sitka::Component>({
				.id = "settings_list",
				.size = {kRowWidth + kScrollbarReserve, sitka::kAuto},
				.layout =
					{.display = sitka::Display::Flex,
					 .flexDirection = sitka::FlexDirection::Column,
					 .gap = space4,
					 .padding = {0.0F, kScrollbarReserve, 0.0F, 0.0F},
					 .flexGrow = 1.0F},
				.overflow = sitka::Overflow::Scroll,
				.pointerEvents = sitka::PointerEvents::Auto, // for the wheel between what is in it
			});

			list.addChild<sitka::Text>({.id = "settings_interface_kicker", .style = kicker, .text = "// INTERFACE"});
			sitka::Ref<sitka::Component> size = list.addChild<sitka::Component>({
				.id = "interface_size",
				.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = space2},
			});
			size.addChild<sitka::Text>({
				.id = "interface_size_label",
				.style = world_sim::text(theme, {.size = tokens::fontSize::fsBase, .color = tokens::color::text}),
				.text = "Interface size",
			});
			sitka::Ref<sitka::Component> sizeControls = size.addChild<sitka::Component>({
				.layout = {.display = sitka::Display::Flex, .gap = space4, .alignItems = sitka::AlignItems::Center},
			});
			sizeChoice = sizeControls.addChild<sitka::SegmentedControl>({
				.id = "interface_size_choice",
				.options = interfaceSizeLabels(),
				.selected = static_cast<int>(theme::nearestInterfaceSize(owner->uiScale())),
				.onChange = [this](int index) { setInterfaceSize(theme::kInterfaceSizes.at(static_cast<std::size_t>(index))); },
			});
			sizeReset = sizeControls.addChild<sitka::Button>({
				.id = "interface_size_reset",
				.enabled = owner->uiScale() != theme::kDefaultInterfaceSize,
				.label = "Reset",
				.variant = sitka::ButtonVariant::Ghost,
				.controlSize = sitka::ControlSize::Sm,
				.onPress = [this] {
					if (sitka::SegmentedControl* choice = sizeChoice.get()) {
						choice->setSelected(static_cast<int>(theme::nearestInterfaceSize(theme::kDefaultInterfaceSize)));
					}
					setInterfaceSize(theme::kDefaultInterfaceSize);
				},
			});
			size.addChild<sitka::Text>({
				.id = "interface_size_line",
				.style = description,
				.text = "Scales menus, panels, and text. The smaller sizes stop where text would get too small to read on this screen.",
				.wrap = true,
			});

			const auto addSwitch = [&](const char* id, const std::string& label, const std::string& line, bool& field) {
				sitka::Ref<sitka::Component> row = list.addChild<sitka::Component>({
					.id = id,
					.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = space2},
				});
				sitka::Ref<sitka::Toggle>	   toggle = row.addChild<sitka::Toggle>({
					   .id = std::string(id) + "_toggle",
					   .size = {kRowWidth, sitka::kAuto},
					   .label = label,
					   .on = field,
					   .onChange = [this, &field, label](bool on) {
						   field = on;
						   LOG_INFO(Game, "Setting: %s -> %s", label.c_str(), on ? "on" : "off");
						   saveSettings();
					   },
				   });
				row.addChild<sitka::Text>({
					.id = std::string(id) + "_line",
					.style = description,
					.text = line,
					.wrap = true,
				});
				return toggle;
			};
			// A preset sets these fields under their toggles, so the toggles are kept to show it.
			const auto addDrawingSwitch = [&](const char* id, const std::string& label, const std::string& line, bool& field) {
				drawingToggles.emplace_back(&field, addSwitch(id, label, line, field));
			};

			list.addChild<sitka::Text>({.id = "settings_landing_kicker", .style = kicker, .text = "// LANDING"});
			addSwitch(
				"landing_suggested_sites",
				"Show suggested landing sites",
				"Mark good places to start a colony on the globe: fresh water, food, wood, and a livable climate.",
				world_sim::UserSettings::Get().landing.showSuggestedSites
			);

			list.addChild<sitka::Text>({.id = "settings_drawing_kicker", .style = kicker, .text = "// DRAWING SETTINGS"});

			sitka::Ref<sitka::Component> presets = list.addChild<sitka::Component>({
				.id = "drawing_presets",
				.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = space2},
			});
			sitka::Ref<sitka::Component> presetRow = presets.addChild<sitka::Component>({
				.layout = {.display = sitka::Display::Flex, .gap = space2, .alignItems = sitka::AlignItems::Center},
			});
			for (const PresetButton& button : kPresets) {
				presetRow.addChild<sitka::Button>({
					.id = button.id,
					.label = button.label,
					.variant = sitka::ButtonVariant::Secondary,
					.controlSize = sitka::ControlSize::Sm,
					.onPress = [this, &button] { applyPreset(button.preset, button.label); },
				});
			}
			presets.addChild<sitka::Text>({
				.id = "drawing_presets_line",
				.style = description,
				.text = "Basic: the rectangle tool, no helpers. Freeform: point by point, no helpers. Freeform with helpers: every helper "
						"on. Each turns Round lengths on.",
				.wrap = true,
			});

			const assets::SnappingConfig& snapping = assets::ConstructionRegistry::Get().snapping();
			world_sim::DrawingSettings&	  drawing = world_sim::UserSettings::Get().drawing;

			addDrawingSwitch(
				"drawing_angle_steps",
				"Angle steps",
				"Turn segments in " + formatNumber(snapping.angleIncrementDegrees) +
					(snapping.angleIncrementDegrees == 1.0F ? " degree step." : " degree steps."),
				drawing.angleSteps
			);
			addDrawingSwitch(
				"drawing_guides_from_shape",
				"Guides from the shape",
				"Line up with the shape's own edges, parallel or square.",
				drawing.guidesFromShape
			);
			addDrawingSwitch(
				"drawing_align_existing",
				"Align to existing buildings",
				"Line up with nearby buildings' edges and corners.",
				drawing.alignToExistingBuildings
			);
			addDrawingSwitch(
				"drawing_guides_from_north_and_south",
				"Guides from north and south",
				"Line up north-south and east-west with points and corners.",
				drawing.guidesFromNorthAndSouth
			);
			addDrawingSwitch("drawing_crossings", "Crossings", "Snap to where two guides meet.", drawing.guideCrossings);
			addDrawingSwitch(
				"drawing_common_lengths", "Common lengths", "Match the lengths of edges already built.", drawing.commonLengths
			);
			addDrawingSwitch(
				"drawing_guide_distances", "Guide distances", "Show how far the cursor is along each guide.", drawing.guideDistances
			);
			addDrawingSwitch(
				"drawing_angle_readout", "Angle readout", "Show the angle of a corner that is not square.", drawing.angleReadout
			);
			addDrawingSwitch(
				"drawing_round_lengths",
				"Round lengths",
				"Segment lengths come out round: to " +
					formatNumber(assets::lengthIncrementAt(snapping, std::numeric_limits<float>::infinity())) +
					" m up close, in coarser steps as the view zooms out.",
				drawing.roundLengths
			);
			addDrawingSwitch(
				"drawing_key_guide",
				"Show key guide while drawing",
				"A small panel with the keys and what the lines mean.",
				drawing.showKeyGuide
			);

			saveError = column.addChild<sitka::Text>({
				.id = "settings_save_error",
				.visible = world_sim::UserSettings::Get().lastSaveFailed(),
				.layout = {.flexShrink = 0.0F},
				.style = world_sim::text(theme, {.size = tokens::fontSize::fsMd, .color = tokens::color::statusCrit}),
				.text = "Your settings couldn't be saved.",
			});
			column.addChild<sitka::Button>({
				.id = "settings_back",
				.layout = {.flexShrink = 0.0F},
				.label = "Back",
				.icon = "chevronLeft",
				.variant = sitka::ButtonVariant::Ghost,
				.onPress = [this] { back(); },
			});
			root().addChild<sitka::Text>({
				.id = "settings_hint",
				.layout = {.position = sitka::Position::Absolute, .inset = {.bottom = 16.0F, .left = kColX}},
				.style = kicker,
				.pointerEvents = sitka::PointerEvents::None,
				.text = "Press ESC to go back",
			});
		}

		void setInterfaceSize(float size) {
			owner->setUiScale(size);
			LOG_INFO(Game, "Setting: interface size -> %g", static_cast<double>(owner->uiScale()));
			if (sitka::Button* reset = sizeReset.get()) {
				reset->setEnabled(owner->uiScale() != theme::kDefaultInterfaceSize);
			}
			// Not save(): before a game loads, that would write the built-in default of every drawing setting the file lacks.
			world_sim::UserSettings::Get().saveFile(owner->settings());
			showWhetherSaved();
		}

		bool											   overAnotherScene;
		app::App*										   owner = nullptr;
		sitka::Ref<sitka::SegmentedControl>					   sizeChoice;
		sitka::Ref<sitka::Button>								   sizeReset;
		sitka::Ref<sitka::Text>								   saveError;
		std::vector<std::pair<bool*, sitka::Ref<sitka::Toggle>>> drawingToggles;
	};

} // namespace

namespace world_sim {
	void openSettings(app::SceneStack& stack) {
		if (pushQueued) {
			return;
		}
		pushQueued = true;
		stack.push<SettingsScene>({.overAnotherScene = true});
	}
} // namespace world_sim

// Export scene info for registry
namespace world_sim::scenes {
	extern const world_sim::SceneInfo Settings = {kSceneName, []() { return std::make_unique<SettingsScene>(SettingsArgs{}); }};
} // namespace world_sim::scenes
