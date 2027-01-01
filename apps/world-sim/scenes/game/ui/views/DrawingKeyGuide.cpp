#include "DrawingKeyGuide.h"

#include "scenes/game/world/construction/DrawingSystem.h"
#include "scenes/game/world/construction/KeyGuideVisibility.h"
#include "scenes/shared/SalalUi.h"

#include <assets/ConstructionRegistry.h>

#include <sitka/Context.h>
#include <sitka/components/Control.h>
#include <sitka/components/KeyCap.h>
#include <sitka/shapes/Rectangle.h>
#include <sitka/shapes/Text.h>

#include <utility>

namespace world_sim {

	namespace {

		constexpr char32_t	  kToggleCharacter = U'?';
		constexpr const char* kChipText = "Keys ?";

		KeyGuidePart key(std::string text) {
			return {.text = std::move(text), .chip = true};
		}

		KeyGuidePart words(std::string text) {
			return {.text = std::move(text), .chip = false};
		}

		std::vector<KeyGuidePart> footLine() {
			return {key("?"), words("or"), key("H"), words("hides this")};
		}

		// The key rows in the drawing-system spec's Key guide and building-construction's, each tool's in its order.
		std::vector<KeyGuideKeyRow> keyRowsOf(ToolKind tool, AreaUse use) {
			const KeyGuidePart either = words("/");
			// Before the row for Alt, which these two tools list last.
			const auto withRowKeys = [&](std::vector<KeyGuideKeyRow> rows) {
				if (use == AreaUse::Field) {
					rows.insert(rows.end() - 1, KeyGuideKeyRow{{key("Q"), either, key("E")}, "Turn the rows"});
				}
				return rows;
			};
			switch (tool) {
				case ToolKind::Paint: {
					const assets::BrushConfig&	brush = assets::ConstructionRegistry::Get().snapping().brush;
					std::vector<KeyGuideKeyRow> rows{
						{{key("Drag")}, "Paint"},
						{{key("Click")}, "Paint one dab"},
						{{key(std::string(1, brush.smallerKey)), either, key(std::string(1, brush.largerKey))}, "Smaller or larger brush"},
						{{key("Esc"), either, key("Right-click")}, "Drop what is being painted"},
						{{key("Esc"), words("again")}, "Leave the tool"},
					};
					if (use == AreaUse::Field) {
						rows.push_back({{key("Q"), either, key("E")}, "Turn the rows"});
					}
					return rows;
				}
				case ToolKind::Rectangle:
					return withRowKeys({
						{{key("Click")}, "Place two opposite corners (or drag)"},
						{{key("Backspace"), either, key("Esc"), either, key("Right-click")}, "Drop the first corner"},
						{{key("Esc"), words("again")}, "Leave the tool"},
						{{key("Alt")}, "Hold to place the raw cursor (no snapping)"},
					});
				case ToolKind::Freeform:
					return withRowKeys({
						{{key("Click")}, "Place a point"},
						{{key("Click"), words("point 1")}, "Close the shape"},
						{{key("Backspace")}, "Undo a point"},
						{{key("Esc"), either, key("Right-click")}, "Cancel the shape"},
						{{key("Esc"), words("again")}, "Leave the tool"},
						{{key("Alt")}, "Hold to turn snapping off"},
					});
				case ToolKind::Wall:
					return {
						{{key("Click")}, "Place a point"},
						{{key("Click"), words("point 1")}, "Close the loop"},
						{{key("Double-click"), either, key("Enter")}, "End the wall"},
						{{key("Right-click")}, "End the wall and leave the tool"},
						{{key("Backspace")}, "Undo a point"},
						{{key("Esc")}, "End the wall"},
						{{key("Esc"), words("again")}, "Leave the tool"},
						{{key("Ctrl+click"), words("a foundation edge")}, "Wall the whole edge"},
						{{key("Alt")}, "Hold to turn snapping off"},
					};
				case ToolKind::Opening:
					return {
						{{key("Click"), words("a wall")}, "Place it"},
						{{key("Esc"), either, key("Right-click")}, "Leave the tool"},
					};
				case ToolKind::Modify:
					return {
						{{key("Click"), words("the edge, points outside, the edge again")}, "Add"},
						{{key("Ctrl")}, "Hold to subtract (points inside)"},
						{{key("Backspace")}, "Undo a point"},
						{{key("Esc"), either, key("Right-click")}, "Cancel the edit"},
						{{key("Esc"), words("again")}, "Stop modifying"},
						{{key("Alt")}, "Hold to turn snapping off"},
					};
			}
			return {};
		}

		// The tools that draw the helpers' marks: those that run the snap engine's guides.
		bool drawsHelpers(ToolKind tool) {
			switch (tool) {
				case ToolKind::Freeform:
				case ToolKind::Wall:
				case ToolKind::Modify:
					return true;
				case ToolKind::Rectangle:
				case ToolKind::Paint:
				case ToolKind::Opening:
					return false;
			}
			return false;
		}

		// The design spec's legend lines, each shown while its helpers are on.
		std::vector<KeyGuideLegendRow> legendRowsOf(ToolKind tool, const DrawingSettings& settings) {
			std::vector<KeyGuideLegendRow> rows;
			if (!drawsHelpers(tool)) {
				return rows;
			}
			const bool guides =
				settings.angleSteps || settings.guidesFromShape || settings.alignToExistingBuildings || settings.guidesFromNorthAndSouth;
			if (guides) {
				rows.push_back({LegendGlyph::Guide, "Lined up with something"});
			}
			if (guides || settings.angleReadout) {
				rows.push_back({LegendGlyph::RightAngle, "A square corner"});
			}
			if (guides && settings.guideCrossings) {
				rows.push_back({LegendGlyph::Crossing, "Two guides cross"});
			}
			if (settings.commonLengths) {
				rows.push_back({LegendGlyph::CommonLength, "= and ticks: same length as an edge already built"});
			}
			if (settings.angleReadout) {
				rows.push_back({LegendGlyph::AngleArc, "Arc and degrees: the corner's angle"});
			}
			return rows;
		}

		// A legend line's glyph: the plan of its mark, drawn in its box.
		class LegendGlyphView : public sitka::Component {
		  public:
			struct Args {
				UI_COMMON_ARGS
				LegendGlyph glyph = LegendGlyph::Guide;
			};

			explicit LegendGlyphView(const Args& args)
				: glyph(args.glyph) {}

			[[nodiscard]] const char* typeName() const override { return "LegendGlyphView"; }

		  protected:
			void onMount() override {
				const assets::PreviewStyle& preview = assets::ConstructionRegistry::Get().rendering().preview;
				const assets::StyleColor&	drawing = preview.drawingColor;
				plan = planLegendGlyph(glyph, preview, {drawing.r, drawing.g, drawing.b, drawing.a});
			}

			void render() override { drawFeedbackPlan(plan, drawKey(), opacity()); }

			[[nodiscard]] std::optional<cedar::Vec2>
			intrinsicSize(std::optional<float> /*width*/, float /*availableWidth*/) const override {
				return cedar::Vec2{kLegendGlyphWidth, kLegendGlyphHeight};
			}

		  private:
			LegendGlyph			glyph;
			DrawingFeedbackPlan plan;
		};

		// The collapsed key guide: a press opens it.
		class KeyGuideChip : public sitka::Control {
		  public:
			struct Args {
				UI_COMMON_ARGS
				std::function<void()> onOpen;
			};

			explicit KeyGuideChip(const Args& args)
				: onOpen(args.onOpen) {}

			[[nodiscard]] const char* typeName() const override { return "KeyGuideChip"; }

		  protected:
			void onMount() override {
				Control::onMount();
				const sitka::Theme& theme = getContext()->getTheme();
				sitka::Layout		 box = getLayout();
				box.display = sitka::Display::Flex;
				box.alignItems = sitka::AlignItems::Center;
				box.padding = {theme.get(tokens::spacing::space05), theme.get(tokens::spacing::space2)};
				setLayout(box);
				setStyle({
					.backgroundColor = theme.get(tokens::color::bgPanel),
					.borderColor = theme.get(tokens::color::lineEdge),
					.borderWidth = theme.get(tokens::border::bw),
					.borderRadius = theme.get(tokens::radius::radiusSm),
				});
				addChild<sitka::Text>({
					.style = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::textBright}),
					.text = kChipText,
				});
			}

			void activate() override {
				if (onOpen) {
					onOpen();
				}
			}

		  private:
			std::function<void()> onOpen;
		};

		// A row's keys: each chip a key cap, the words between them dim.
		void addParts(sitka::Component& into, const std::vector<KeyGuidePart>& parts, const sitka::Theme& theme) {
			const sitka::Style dim = world_sim::text(theme, {.size = tokens::fontSize::fsXs, .color = tokens::color::textDim});
			for (const KeyGuidePart& part : parts) {
				if (part.chip) {
					into.addChild<sitka::KeyCap>({.label = part.text});
				} else {
					into.addChild<sitka::Text>({.style = dim, .text = part.text});
				}
			}
		}

	} // namespace

	KeyGuideContent keyGuideContent(ToolKind tool, AreaUse use, const DrawingSettings& settings) {
		return {
			.keyRows = keyRowsOf(tool, use),
			.legendRows = legendRowsOf(tool, settings),
			.foot = footLine(),
		};
	}

	KeyGuideContent placingKeyGuideContent() {
		const KeyGuidePart either = words("/");
		return {
			.keyRows =
				{
					{{key("Q"), either, key("E")}, "Turn"},
					{{key("Drag")}, "Turn to face the pointer"},
					{{key("Alt")}, "Hold to turn freely"},
					{{key("Esc"), either, key("Right-click")}, "Leave"},
				},
			.foot = footLine(),
		};
	}

	bool togglesKeyGuide(const sitka::InputEvent& event) {
		using Type = sitka::InputEvent::Type;
		if (event.type == Type::Char) {
			return event.codepoint == kToggleCharacter;
		}
		return event.type == Type::KeyDown && !event.repeat && event.key == sitka::Key::H;
	}

	bool KeyGuideToggle::takes(const sitka::InputEvent& event, const State& state) {
		using Type = sitka::InputEvent::Type;
		if (event.type == Type::KeyDown) {
			lastKeyDownRepeated = event.repeat;
		}
		if (event.type == Type::Char && lastKeyDownRepeated) {
			return false;
		}
		return state.toolActive && !state.modalDialogOpen && state.showKeyGuide && togglesKeyGuide(event);
	}

	DrawingKeyGuide::DrawingKeyGuide(const Args& args)
		: onOpen(args.onOpen) {}

	void DrawingKeyGuide::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		setVisible(false);
		const float gap = theme.get(tokens::spacing::space1);
		panel = addChild<sitka::Rectangle>({
			.id = "key_guide_panel",
			.layout =
				{
					.display = sitka::Display::Flex,
					.flexDirection = sitka::FlexDirection::Column,
					.gap = gap,
					.padding = {gap, theme.get(tokens::spacing::space2)},
					.alignItems = sitka::AlignItems::Start,
				},
			.style = {
				.backgroundColor = theme.get(tokens::color::bgPanel),
				.borderColor = theme.get(tokens::color::lineEdge),
				.borderWidth = theme.get(tokens::border::bw),
				.borderRadius = theme.get(tokens::radius::radiusSm),
			},
		});
		chip = addChild<KeyGuideChip>({.id = "key_guide_chip", .visible = false, .onOpen = [this] {
										   if (onOpen) {
											   onOpen();
										   }
									   }});
	}

	void DrawingKeyGuide::show(std::optional<ToolKind> tool, AreaUse use, bool placing, const DrawingSettings& settings, bool collapsed) {
		const Shown now{.tool = tool, .use = use, .placing = placing, .settings = settings, .collapsed = collapsed};
		if (shown == now) {
			return;
		}
		shown = now;
		setVisible(keyGuideShown(tool, settings) || (placing && settings.showKeyGuide));
		if (isVisible()) {
			build();
		}
	}

	void DrawingKeyGuide::build() {
		sitka::Component* box = panel.get();
		sitka::Component* collapsedChip = chip.get();
		if (box == nullptr || collapsedChip == nullptr || !shown || (!shown->tool && !shown->placing)) {
			return;
		}
		box->setVisible(!shown->collapsed);
		collapsedChip->setVisible(shown->collapsed);
		const std::vector<sitka::ComponentId> old = box->getChildren();
		for (const sitka::ComponentId id : old) {
			box->removeChild(getContext()->find(id)->self());
		}
		if (shown->collapsed) {
			return;
		}

		const sitka::Theme&	  theme = getContext()->getTheme();
		const KeyGuideContent content = shown->tool ? keyGuideContent(*shown->tool, shown->use, shown->settings) : placingKeyGuideContent();
		const float			  gap = theme.get(tokens::spacing::space1);
		const sitka::Layout	  grid{
				 .display = sitka::Display::Grid,
				 .gap = gap,
				 .alignItems = sitka::AlignItems::Center,
				 .gridTemplateColumns = {sitka::kAuto, sitka::kAuto},
		 };
		const sitka::Layout keyRun{
			.display = sitka::Display::Flex, .gap = theme.get(tokens::spacing::space05), .alignItems = sitka::AlignItems::Center
		};
		// The grid's one gap is too tight between the widest key group and its action; rows keep it.
		sitka::Layout keyCell = keyRun;
		keyCell.padding = {0.0F, theme.get(tokens::spacing::space2), 0.0F, 0.0F};
		const sitka::Style action = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::text});

		sitka::Ref<sitka::Component> keys = box->addChild<sitka::Component>({.id = "key_guide_keys", .layout = grid});
		for (const KeyGuideKeyRow& row : content.keyRows) {
			sitka::Ref<sitka::Component> cell = keys.addChild<sitka::Component>({.id = "key_guide_key_row", .layout = keyCell});
			addParts(*cell.get(), row.keys, theme);
			keys.addChild<sitka::Text>({.style = action, .text = row.action});
		}
		if (!content.legendRows.empty()) {
			sitka::Ref<sitka::Component> legend = box->addChild<sitka::Component>({.id = "key_guide_legend", .layout = grid});
			for (const KeyGuideLegendRow& row : content.legendRows) {
				legend.addChild<LegendGlyphView>({.id = "key_guide_glyph", .glyph = row.glyph});
				legend.addChild<sitka::Text>({.style = action, .text = row.text});
			}
		}
		sitka::Ref<sitka::Component> foot = box->addChild<sitka::Component>({.id = "key_guide_foot", .layout = keyRun});
		addParts(*foot.get(), content.foot, theme);
	}

} // namespace world_sim
