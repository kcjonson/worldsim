#include "ConstructionConfigStrip.h"

#include "scenes/game/world/construction/DrawingStatusHint.h"
#include "scenes/game/world/construction/RowDirection.h"
#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <sitka/components/Control.h>

#include <algorithm>
#include <array>
#include <format>

namespace world_sim {

	namespace {

		constexpr float kWidthShare = 0.6F; // of the viewport
		constexpr float kCardWidth = 120.0F; // the narrowest; a longer name widens its card
		constexpr float kPresetCardWidth = 88.0F;
		constexpr float kCardHeight = 40.0F;
		constexpr float kCardSpacing = 8.0F;
		constexpr float kPadding = 12.0F;
		constexpr float kReadoutGap = 8.0F; // past the gap, before the readouts
		// Where the validity line starts, from the readouts' left edge.
		constexpr float kMessageOffset = 180.0F;
		constexpr float kModifyMessageOffset = 280.0F;

		bool sameColor(sitka::ColorToken a, sitka::ColorToken b) {
			return a.table == b.table && a.index == b.index;
		}

		std::string costText(float costPerSquareMeter) {
			return std::format("{:.1f} /m\xC2\xB2", costPerSquareMeter);
		}

		std::string thicknessText(float meters) {
			return std::format("{:.2f} m", meters);
		}

		// The tool picker's cards, in the order they show.
		struct DrawingModeCard {
			assets::DrawingMode	   tool;
			const char*			   name;
			const char*			   detail;
		};
		constexpr std::array<DrawingModeCard, 2> kDrawingModeCards{{
			{assets::DrawingMode::Rectangle, "Rectangle", "Two corners"},
			{assets::DrawingMode::Freeform, "Freeform", "Point by point"},
		}};

		// Modify's toggle cards, Add then Subtract.
		struct ModifyCard {
			bool		subtract;
			const char* name;
			const char* detail;
		};
		constexpr std::array<ModifyCard, 2> kModifyCards{{
			{false, "Add", "Points outside"},
			{true, "Subtract", "Points inside"},
		}};

		std::string lowercase(std::string text) {
			for (char& character : text) {
				if (character >= 'A' && character <= 'Z') {
					character = static_cast<char>(character - 'A' + 'a');
				}
			}
			return text;
		}

		// A tool, material, or thickness card: its name over a detail line. Picked, it takes the active wash and
		// a thick accent border. A press picks it.
		class StripCard : public sitka::Control {
		  public:
			struct Args {
				UI_COMMON_ARGS
				std::string								name;
				std::string								detail;
				bool									picked = false;
				std::function<void(const std::string&)> onPick;
			};

			explicit StripCard(const Args& args)
				: name(args.name),
				  detail(args.detail),
				  picked(args.picked),
				  onPick(args.onPick) {}

			void show(std::string detailText, bool isPicked) {
				detail = std::move(detailText);
				if (sitka::Text* shown = detailLine.get()) {
					shown->setText(detail);
				}
				if (picked != isPicked) {
					picked = isPicked;
					tint();
				}
			}

			[[nodiscard]] const char* typeName() const override { return "StripCard"; }

		  protected:
			void onMount() override {
				Control::onMount();
				const sitka::Theme& theme = getContext()->getTheme();
				sitka::Layout		 column = getLayout();
				column.display = sitka::Display::Flex;
				column.flexDirection = sitka::FlexDirection::Column;
				column.gap = theme.get(tokens::spacing::space05);
				column.padding = {5.0F, 8.0F};
				setLayout(column);
				addChild<sitka::Text>(
					{.style = world_sim::text(theme, {.size = tokens::fontSize::fsBase, .color = tokens::color::textBright}), .text = name}
				);
				detailLine = addChild<sitka::Text>(
					{.style = world_sim::text(theme, {.size = tokens::fontSize::fsXs, .color = tokens::color::textDim}), .text = detail}
				);
				tint();
			}

			void activate() override {
				if (onPick) {
					onPick(name);
				}
			}

		  private:
			void tint() {
				const sitka::Theme& theme = getContext()->getTheme();
				setStyle({
					.backgroundColor = theme.get(picked ? tokens::color::bgActive : tokens::color::bgInset),
					.borderColor = theme.get(picked ? tokens::color::accent : tokens::color::lineEdge),
					.borderWidth = theme.get(picked ? tokens::border::bwThick : tokens::border::bw),
				});
			}

			std::string								name;
			std::string								detail;
			bool									picked;
			std::function<void(const std::string&)> onPick;
			sitka::Ref<sitka::Text>						detailLine;
		};

	} // namespace

	ConstructionConfigStrip::ConstructionConfigStrip(const Args& args)
		: onDrawingModeSelected(args.onDrawingModeSelected),
		  onMaterialSelected(args.onMaterialSelected),
		  onThicknessSelected(args.onThicknessSelected),
		  onOpeningThicknessSelected(args.onOpeningThicknessSelected),
		  onSubtractToggled(args.onSubtractToggled) {}

	void ConstructionConfigStrip::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		const sitka::Size	 spec = getSizeSpec();
		setSize(
			{spec.width.isAuto() ? sitka::percent(kWidthShare * 100.0F) : spec.width,
			 spec.height.isAuto() ? sitka::Length(kHeight) : spec.height}
		);
		sitka::Layout row = getLayout();
		row.display = sitka::Display::Flex;
		row.flexDirection = sitka::FlexDirection::Row;
		row.gap = kCardSpacing;
		row.padding = {0.0F, kPadding};
		row.alignItems = sitka::AlignItems::Center;
		setLayout(row);
		setStyle(
			sitka::Style{
				.backgroundColor = theme.get(tokens::color::bgPanel),
				.borderColor = theme.get(tokens::color::lineEdge),
				.borderWidth = theme.get(tokens::border::bw),
			}
				.extend(getDeclaredStyle())
		);
		setVisible(status.active);

		const sitka::Layout cards{.display = sitka::Display::Flex, .gap = kCardSpacing, .alignItems = sitka::AlignItems::Center};
		toolPicker =
			addChild<sitka::Component>({.id = "config_strip_tools", .margin = {0.0F, kCardSpacing * 2.0F, 0.0F, 0.0F}, .layout = cards});
		toolCards.clear();
		for (const DrawingModeCard& card : kDrawingModeCards) {
			toolCards.push_back(toolPicker.addChild<StripCard>({
				.id = std::string("config_strip_tool_") + card.name,
				.size = {sitka::kAuto, kCardHeight},
				.minSize = {kPresetCardWidth, sitka::kAuto},
				.name = card.name,
				.detail = card.detail,
				.picked = status.mode == card.tool,
				.onPick = [this, tool = card.tool](const std::string&) {
					if (onDrawingModeSelected) {
						onDrawingModeSelected(tool);
					}
				},
			}));
		}
		modifyToggle =
			addChild<sitka::Component>({.id = "config_strip_modify", .margin = {0.0F, kCardSpacing * 2.0F, 0.0F, 0.0F}, .layout = cards});
		modifyCards.clear();
		for (const ModifyCard& card : kModifyCards) {
			modifyCards.push_back(modifyToggle.addChild<StripCard>({
				.id = std::string("config_strip_modify_") + card.name,
				.size = {sitka::kAuto, kCardHeight},
				.minSize = {kPresetCardWidth, sitka::kAuto},
				.name = card.name,
				.detail = card.detail,
				.picked = status.subtractToggle == card.subtract,
				.onPick = [this, subtract = card.subtract](const std::string&) {
					if (onSubtractToggled) {
						onSubtractToggled(subtract);
					}
				},
			}));
		}
		materialCards = addChild<sitka::Component>({.id = "config_strip_materials", .layout = cards});
		presetCards =
			addChild<sitka::Component>({.id = "config_strip_presets", .margin = {0.0F, 0.0F, 0.0F, kCardSpacing * 2.0F}, .layout = cards});
		readouts = addChild<sitka::Component>({
			.id = "config_strip_readouts",
			.margin = {0.0F, 0.0F, 0.0F, kReadoutGap},
			.layout = {
				.display = sitka::Display::Flex,
				.flexDirection = sitka::FlexDirection::Column,
				.gap = theme.get(tokens::spacing::space05),
				.alignItems = sitka::AlignItems::Start
			},
		});
		const sitka::Style readout = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::text});
		readoutTop = readouts.addChild<sitka::Text>({.id = "config_strip_readout_top", .style = readout});
		readoutBottom = readouts.addChild<sitka::Text>({.id = "config_strip_readout_bottom", .style = readout});
		messageColor = tokens::color::statusOk;
		message = addChild<sitka::Text>(
			{.id = "config_strip_message",
			 .style = world_sim::text(theme, {.size = tokens::fontSize::fsBase, .color = messageColor}),
			 .text = "Ready",
			 .wrap = true}
		);
		showCards();
		showReadouts();
	}

	void ConstructionConfigStrip::setMaterials(std::vector<std::pair<std::string, float>> value) {
		materials = std::move(value);
		showCards();
	}

	void ConstructionConfigStrip::setThicknessPresets(std::vector<ThicknessPresetInfo> value) {
		presets = std::move(value);
		showCards();
	}

	void ConstructionConfigStrip::setOpeningThicknesses(std::vector<ThicknessPresetInfo> value) {
		openingThicknesses = std::move(value);
		showCards();
	}

	void ConstructionConfigStrip::pickThickness(const std::string& name) {
		const std::function<void(const std::string&)>& pick = status.opening ? onOpeningThicknessSelected : onThicknessSelected;
		if (pick) {
			pick(name);
		}
	}

	void ConstructionConfigStrip::setStatus(const DrawingStatus& value) {
		const bool picksChanged = status.material != value.material || status.thicknessPreset != value.thicknessPreset ||
								  status.wall != value.wall || status.modify != value.modify ||
								  status.subtractToggle != value.subtractToggle || status.mode != value.mode || status.use != value.use ||
								  status.opening != value.opening || status.openingThickness != value.openingThickness ||
								  status.openingThicknessesRefused != value.openingThicknessesRefused || pointerOnStrip != isHovered();
		status = value;
		pointerOnStrip = isHovered();
		setVisible(status.active);
		if (picksChanged) {
			showCards();
		}
		showReadouts();
	}

	void ConstructionConfigStrip::keepCardsRightOf(float left) {
		const float viewportWidth = getContext()->getViewport().x;
		const float centredStart = (viewportWidth * (1.0F - kWidthShare) * 0.5F) + kPadding;
		const float move = std::max(0.0F, left - centredStart);
		if (move == cardsMoved) {
			return;
		}
		cardsMoved = move;
		setSize(
			{move > 0.0F ? sitka::Length((viewportWidth * kWidthShare) + (move * 2.0F)) : sitka::percent(kWidthShare * 100.0F),
			 getSizeSpec().height}
		);
		sitka::Layout row = getLayout();
		row.padding = {0.0F, kPadding, 0.0F, kPadding + (move * 2.0F)};
		setLayout(row);
	}

	void ConstructionConfigStrip::showCards() {
		sitka::Component* toolRow = toolPicker.get();
		sitka::Component* materialRow = materialCards.get();
		sitka::Component* presetRow = presetCards.get();
		sitka::Component* modifyRow = modifyToggle.get();
		if (toolRow == nullptr || materialRow == nullptr || presetRow == nullptr || modifyRow == nullptr) {
			return;
		}
		modifyRow->setVisible(status.modify);
		for (std::size_t index = 0; index < modifyCards.size(); ++index) {
			if (auto* card = static_cast<StripCard*>(modifyCards[index].get())) {
				card->show(kModifyCards[index].detail, status.subtractToggle == kModifyCards[index].subtract);
			}
		}
		toolRow->setVisible(status.mode.has_value());
		for (std::size_t index = 0; index < toolCards.size(); ++index) {
			if (auto* card = static_cast<StripCard*>(toolCards[index].get())) {
				card->show(kDrawingModeCards[index].detail, status.mode == kDrawingModeCards[index].tool);
			}
		}
		// The foundation tools offer no material they would refuse.
		std::vector<std::pair<std::string, float>> offeredMaterials = materials;
		if (status.mode.has_value()) {
			std::erase_if(offeredMaterials, [](const auto& material) { return !foundationMaterialRefusal(material.first).empty(); });
		}
		// Modify keeps the foundation's material and a field has none, so there's nothing to pick.
		const bool drawingField = status.mode && status.use == AreaUse::Field;
		materialRow->setVisible(!status.modify && !drawingField && !offeredMaterials.empty());
		materialRow->reconcileChildren(
			offeredMaterials,
			[](const std::pair<std::string, float>& material) { return material.first; },
			[&](const std::pair<std::string, float>& material) -> sitka::Ref<sitka::Component> {
				return materialRow->addChild<StripCard>({
					.id = "config_strip_card_" + material.first,
					.size = {sitka::kAuto, kCardHeight},
					.minSize = {kCardWidth, sitka::kAuto},
					.name = material.first,
					.detail = costText(material.second),
					.picked = material.first == status.material,
					.onPick = onMaterialSelected,
				});
			},
			[&](sitka::Component& card, const std::pair<std::string, float>& material) {
				static_cast<StripCard&>(card).show(costText(material.second), material.first == status.material);
			}
		);
		// One row of thickness cards, the wall tool's presets or the door and window tools' own: a preset thicker than
		// the wall the tool is on is disabled, except while the pointer is on the strip, where the tool still holds
		// the wall it was last on and the card has to take a click.
		const std::vector<ThicknessPresetInfo>& thicknesses = status.opening ? openingThicknesses : presets;
		const std::string&						pickedThickness = status.opening ? status.openingThickness : status.thicknessPreset;
		const std::vector<std::string>&			refused = status.openingThicknessesRefused;
		const auto offered = [&](const ThicknessPresetInfo& preset) {
			return !status.opening || pointerOnStrip || std::ranges::find(refused, preset.name) == refused.end();
		};
		presetRow->setVisible((status.wall || status.opening) && !thicknesses.empty());
		presetRow->reconcileChildren(
			thicknesses,
			[](const ThicknessPresetInfo& preset) { return preset.name; },
			[&](const ThicknessPresetInfo& preset) -> sitka::Ref<sitka::Component> {
				return presetRow->addChild<StripCard>({
					.id = "config_strip_preset_" + preset.name,
					.enabled = offered(preset),
					.size = {sitka::kAuto, kCardHeight},
					.minSize = {kPresetCardWidth, sitka::kAuto},
					.name = preset.name,
					.detail = thicknessText(preset.thicknessMeters),
					.picked = preset.name == pickedThickness,
					.onPick = [this](const std::string& name) { pickThickness(name); },
				});
			},
			[&](sitka::Component& card, const ThicknessPresetInfo& preset) {
				static_cast<StripCard&>(card).show(thicknessText(preset.thicknessMeters), preset.name == pickedThickness);
				card.setEnabled(offered(preset));
			}
		);
	}

	void ConstructionConfigStrip::showReadouts() {
		sitka::Text* top = readoutTop.get();
		sitka::Text* bottom = readoutBottom.get();
		sitka::Text* line = message.get();
		if (top == nullptr || bottom == nullptr || line == nullptr) {
			return;
		}
		const sitka::Theme& theme = getContext()->getTheme();

		const float offset = status.modify ? kModifyMessageOffset : kMessageOffset;
		if (readouts.get()->getSizeSpec().width.resolve(0.0F) != offset - kCardSpacing) {
			readouts.get()->setSize({offset - kCardSpacing, sitka::kAuto});
			sitka::Style topStyle = top->getDeclaredStyle();
			topStyle.color = theme.get(status.modify ? tokens::color::textBright : tokens::color::text);
			top->setStyle(topStyle);
		}

		const bool rectangle = status.mode == assets::DrawingMode::Rectangle;
		const bool field = status.mode && status.use == AreaUse::Field;
		// A rectangle has no points to count, and its size reads at the cursor.
		bottom->setVisible(!rectangle || field);
		if (status.modify) {
			// The edit and the foundation's material, then the outline the commit would leave and how
			// much it changes the foundation by.
			top->setText("Modify foundation (" + lowercase(status.material) + ")");
			bottom->setText(std::format("Area: {:.1f} m\xC2\xB2 ({:+.1f})", status.areaSquareMeters, status.areaDeltaSquareMeters));
		} else if (status.mode) {
			// The shape's area, then its point count (none for a rectangle) and a field's row direction.
			top->setText(std::format("Area: {:.1f} m\xC2\xB2", status.areaSquareMeters));
			std::string detail = rectangle ? std::string{} : std::format("Points: {}", status.pointCount);
			if (field) {
				detail += (detail.empty() ? "Rows: " : "  Rows: ") + (status.rowMillidegrees ? rowDirectionText(*status.rowMillidegrees) : "-");
			}
			bottom->setText(std::move(detail));
		} else if (status.opening) {
			// The type comes from the Build menu and the thickness from the cards; the validity line carries the
			// snap and placement feedback.
			top->setText("Opening: " + status.openingType);
			bottom->setText(std::format("Width: {:.2f} m", status.openingWidthMeters));
		} else if (status.wall) {
			top->setText(std::format("Len: {:.1f} m  (seg {:.1f} m)", status.totalLengthMeters, status.segmentLengthMeters));
			bottom->setText(std::format("Cost: {}  Work: {:.0f}", status.wallCost, status.wallWork));
		}

		StatusHint			 hint = statusHint(status);
		const sitka::ColorToken color = hint.tone == StatusHintTone::Crit	 ? tokens::color::statusCrit
									 : hint.tone == StatusHintTone::Warn ? tokens::color::statusWarn
																		 : tokens::color::statusOk;
		line->setText(std::move(hint.text));
		if (!sameColor(color, messageColor)) {
			messageColor = color;
			sitka::Style lineStyle = line->getDeclaredStyle();
			lineStyle.color = theme.get(color);
			line->setStyle(lineStyle);
		}
	}

} // namespace world_sim
