// gallery: worldsim's theme on salal's ui, to eyeball against the React prototype's component gallery.
// salal's components in each variant under worldsim's tokens; worldsim's own Panel and Avatar; the
// palette; and every icon in worldsim's set.

#include "SceneTypes.h"

#include <theme/Avatar.h>
#include <theme/Icons.h>
#include <theme/Panel.h>
#include <theme/Theme.h>
#include <theme/Tokens.h>

#include <cedar/primitives/Primitives.h>
#include <scene/Scene.h>
#include <sitka/components/Badge.h>
#include <sitka/components/Button.h>
#include <sitka/components/Divider.h>
#include <sitka/components/KeyCap.h>
#include <sitka/components/ProgressBar.h>
#include <sitka/components/SegmentedControl.h>
#include <sitka/components/Slider.h>
#include <sitka/components/Stat.h>
#include <sitka/components/TabBar.h>
#include <sitka/components/Tooltip.h>
#include <sitka/shapes/Icon.h>
#include <sitka/shapes/Rectangle.h>
#include <sitka/shapes/Text.h>
#include <sitka/theme/Tokens.h>

#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>

namespace {

	constexpr const char* kSceneName = "gallery";
	constexpr std::size_t kIconColumns = 18;

	namespace t = theme::tokens::theme;

	sitka::Layout flex(sitka::FlexDirection direction, float gap) {
		return {.display = sitka::Display::Flex, .flexDirection = direction, .gap = gap, .alignItems = sitka::AlignItems::Start};
	}

	sitka::Ref<sitka::Component> section(sitka::Ref<sitka::Component> parent, const char* label, sitka::FlexDirection direction, float gap) {
		sitka::Ref<sitka::Component> column = parent.addChild<sitka::Component>({.layout = flex(sitka::FlexDirection::Column, 8.0F)});
		column.addChild<sitka::Text>({.style = sitka::styles::label, .text = label});
		return column.addChild<sitka::Component>({.layout = flex(direction, gap)});
	}

	class GalleryScene : public app::Scene {
	  public:
		const char* name() const override { return kSceneName; }

		void onEnter(app::App& /*app*/) override {
			theme::apply(ui());
			sitka::Layout stage = flex(sitka::FlexDirection::Column, 20.0F);
			stage.padding = 24.0F;
			root().get()->setLayout(stage);
			root().addChild<sitka::Text>({.style = sitka::styles::text::display, .text = "Component library"});

			sitka::Ref<sitka::Component> columns = root().addChild<sitka::Component>({.layout = flex(sitka::FlexDirection::Row, 40.0F)});
			sitka::Ref<sitka::Component> left = columns.addChild<sitka::Component>({.layout = flex(sitka::FlexDirection::Column, 18.0F)});
			buttons(section(left, "BUTTONS", sitka::FlexDirection::Row, 12.0F));
			stats(section(left, "STATS", sitka::FlexDirection::Row, 32.0F));
			bars(section(left, "BARS", sitka::FlexDirection::Column, 12.0F));
			badges(section(left, "BADGES", sitka::FlexDirection::Row, 8.0F));
			controls(section(left, "CONTROLS", sitka::FlexDirection::Column, 12.0F));

			sitka::Ref<sitka::Component> middle = columns.addChild<sitka::Component>({.layout = flex(sitka::FlexDirection::Column, 18.0F)});
			people(section(middle, "PEOPLE", sitka::FlexDirection::Row, 10.0F));
			sliders(section(middle, "SLIDERS", sitka::FlexDirection::Column, 8.0F));
			tooltip(section(middle, "TOOLTIP", sitka::FlexDirection::Row, 0.0F));

			panels(section(columns, "PANELS", sitka::FlexDirection::Column, 20.0F));

			palette(section(root(), "PALETTE", sitka::FlexDirection::Row, 8.0F));
			icons(section(root(), "ICONS", sitka::FlexDirection::Column, 18.0F));
		}

		void render(float /*alpha*/) override { cedar::Primitives::clear(ui().getTheme().get(t::color::bgVoid)); }

	  private:
		static void buttons(sitka::Ref<sitka::Component> row) {
			constexpr std::array<std::pair<const char*, sitka::ButtonVariant>, 4> kVariants{{
				{"PRIMARY", sitka::ButtonVariant::Primary},
				{"SECONDARY", sitka::ButtonVariant::Secondary},
				{"GHOST", sitka::ButtonVariant::Ghost},
				{"DANGER", sitka::ButtonVariant::Danger},
			}};
			for (const auto& [label, variant] : kVariants) {
				row.addChild<sitka::Button>({.size = {150.0F, sitka::kAuto}, .label = label, .variant = variant});
			}
		}

		static void stats(sitka::Ref<sitka::Component> row) {
			row.addChild<sitka::Stat>({.label = "POPULATION", .value = "12"});
			row.addChild<sitka::Stat>({.label = "FOOD", .value = "86", .unit = "%", .tone = sitka::Tone::Positive});
			row.addChild<sitka::Stat>({.label = "THREAT", .value = "2", .tone = sitka::Tone::Danger});
			row.addChild<sitka::Stat>({.label = "POWER", .value = "1.8", .unit = "kW", .tone = sitka::Tone::Info});
		}

		static void bars(sitka::Ref<sitka::Component> column) {
			const sitka::Size width{360.0F, sitka::kAuto};
			column.addChild<sitka::ProgressBar>({.size = width, .value = 0.72F, .label = "MOOD", .valueText = "72%"});
			column.addChild<sitka::ProgressBar>({.size = width, .value = 0.30F, .label = "HULL", .valueText = "30%"});
			column.addChild<sitka::ProgressBar>({.size = width, .value = 0.85F, .tone = sitka::Tone::Info, .label = "POWER", .valueText = "85%"});
			column.addChild<sitka::ProgressBar>(
				{.size = width,
				 .value = 0.62F,
				 .tone = sitka::Tone::Accent,
				 .label = "BUILD FOUNDATION",
				 .valueText = "62%",
				 .inlineLabel = true}
			);
		}

		static void badges(sitka::Ref<sitka::Component> row) {
			constexpr std::array<std::pair<const char*, sitka::Tone>, 6> kTones{{
				{"DEFAULT", sitka::Tone::Default},
				{"ACCENT", sitka::Tone::Accent},
				{"DATA", sitka::Tone::Info},
				{"OK", sitka::Tone::Positive},
				{"WARN", sitka::Tone::Warning},
				{"CRIT", sitka::Tone::Danger},
			}};
			for (const auto& [label, tone] : kTones) {
				row.addChild<sitka::Badge>({.label = label, .tone = tone});
			}
			row.addChild<sitka::Badge>({.label = "ONLINE", .tone = sitka::Tone::Positive, .dot = true});
		}

		static void controls(sitka::Ref<sitka::Component> column) {
			column.addChild<sitka::SegmentedControl>(
				{.size = {380.0F, sitka::kAuto}, .options = {"TERRAIN", "BIOMES", "TEMP", "RAIN"}, .tone = sitka::Tone::Info}
			);
			column.addChild<sitka::TabBar>(
				{.size = {320.0F, sitka::kAuto},
				 .tabs =
					 {{.id = "bio", .label = "BIO"},
					  {.id = "needs", .label = "NEEDS"},
					  {.id = "skills", .label = "SKILLS"},
					  {.id = "gear", .label = "GEAR"}},
				 .selectedId = "needs"}
			);
			sitka::Ref<sitka::Component> keys = column.addChild<sitka::Component>({.layout = flex(sitka::FlexDirection::Row, 8.0F)});
			for (const char* key : {"B", "M", "ESC", "SPACE"}) {
				keys.addChild<sitka::KeyCap>({.label = key});
			}
			column.addChild<sitka::Divider>({.size = {380.0F, sitka::kAuto}, .label = "FIELD REPORT"});
		}

		static void people(sitka::Ref<sitka::Component> row) {
			row.addChild<theme::Avatar>({.seed = "Mara Vance", .mood = 0.72F});
			row.addChild<theme::Avatar>({.seed = "Idris Okonkwo", .mood = 0.45F});
			row.addChild<theme::Avatar>({.seed = "Rin Calloway", .mood = 0.2F});
			row.addChild<theme::Avatar>({.seed = "Vale", .mood = 0.9F, .selected = true});
		}

		static void sliders(sitka::Ref<sitka::Component> column) {
			column.addChild<sitka::Slider>(
				{.size = {220.0F, sitka::kAuto}, .value = 0.62F, .label = "WATER", .showValue = true, .format = [](float) {
					 return std::string("62%");
				 }}
			);
			column.addChild<sitka::Slider>(
				{.size = {220.0F, sitka::kAuto}, .value = 0.31F, .label = "ATMOSPHERE", .showValue = true, .format = [](float) {
					 return std::string("0.7 atm");
				 }}
			);
		}

		static void tooltip(sitka::Ref<sitka::Component> row) {
			sitka::Ref<sitka::Button> dossier = row.addChild<sitka::Button>({.label = "MARA VANCE", .variant = sitka::ButtonVariant::Ghost});
			dossier.get()->setTooltip(sitka::tooltip(sitka::TooltipText{.title = "Double-click for full dossier"}));
		}

		static void panels(sitka::Ref<sitka::Component> column) {
			const sitka::Size		   wide{300.0F, 180.0F};
			const sitka::Size		   low{300.0F, 150.0F};
			sitka::Ref<sitka::Component> top = column.addChild<sitka::Component>({.layout = flex(sitka::FlexDirection::Row, 20.0F)});
			top.addChild<theme::Panel>({.size = wide, .title = "REGION", .kicker = "SURVEY"});
			top.addChild<theme::Panel>(
				{.size = wide,
				 .title = "TELEMETRY",
				 .kicker = "FEED",
				 .variant = theme::PanelVariant::Raised,
				 .accent = theme::PanelAccent::Data}
			);
			sitka::Ref<sitka::Component> bottom = column.addChild<sitka::Component>({.layout = flex(sitka::FlexDirection::Row, 20.0F)});
			bottom.addChild<theme::Panel>(
				{.size = low,
				 .title = "READOUT",
				 .variant = theme::PanelVariant::Inset,
				 .accent = theme::PanelAccent::None,
				 .corners = false}
			);
			bottom.addChild<theme::Panel>(
				{.size = low, .title = "HUD", .kicker = "COMPACT", .variant = theme::PanelVariant::Raised, .compact = true}
			);
		}

		void palette(sitka::Ref<sitka::Component> row) {
			const sitka::Theme&					 tokens = ui().getTheme();
			const std::array<sitka::ColorToken, 11> kSwatches{
				t::color::accent,
				t::color::accentBright,
				t::color::data,
				t::color::dataBright,
				t::color::statusOk,
				t::color::statusWarn,
				t::color::statusCrit,
				t::color::textBright,
				t::color::bgPanel,
				t::color::bgPanelRaised,
				t::color::bgInset,
			};
			for (const sitka::ColorToken swatch : kSwatches) {
				row.addChild<sitka::Rectangle>(
					{.size = {36.0F, 36.0F},
					 .style = {
						 .backgroundColor = tokens.get(swatch),
						 .borderColor = tokens.get(t::color::lineEdge),
						 .borderWidth = tokens.get(t::border::bw)
					 }}
				);
			}
		}

		static void icons(sitka::Ref<sitka::Component> grid) {
			const auto&			   names = theme::iconAtlas().names;
			sitka::Ref<sitka::Component> row;
			for (std::size_t i = 0; i < names.size(); ++i) {
				if (i % kIconColumns == 0) {
					row = grid.addChild<sitka::Component>({.layout = flex(sitka::FlexDirection::Row, 18.0F)});
				}
				row.addChild<sitka::Icon>({.size = {24.0F, 24.0F}, .name = std::string(names[i].name)});
			}
		}
	};

} // namespace

namespace ui_sandbox::scenes {
	extern const ui_sandbox::SceneInfo Gallery = {kSceneName, []() { return std::make_unique<GalleryScene>(); }};
} // namespace ui_sandbox::scenes
