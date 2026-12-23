#include "GearTabView.h"
#include "TabStyles.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <world/rendering/FigureKey.h>
#include <world/rendering/FigureStage.h>
#include <world/rendering/ItemViewDrawing.h>

#include <sitka/Context.h>
#include <sitka/shapes/Icon.h>
#include <sitka/shapes/Rectangle.h>
#include <sitka/shapes/Text.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <optional>
#include <string>

namespace world_sim {

	namespace {

		constexpr float kSlotBoxHeight = 40.0F;
		constexpr float kStackRowHeight = 18.0F;
		constexpr float kBeltCellSize = 40.0F;
		constexpr float kToolIcon = 18.0F;
		constexpr float kPlusIcon = 12.0F;
		constexpr float kQtyColumn = 44.0F;
		constexpr float kKgColumn = 64.0F;
		constexpr float kFigureWidth = 130.0F;
		constexpr float kFigureHeight = 250.0F;
		constexpr float kEmptyWash = 0.4F; // an empty slot's inset fill
		constexpr float kLoadWarn = 0.85F; // past this share of capacity, a meter turns to warning

		std::string kg1(float kg) {
			return std::format("{:.1f}", kg);
		}

		std::string kg0(float kg) {
			return std::format("{:.0f}", kg);
		}

		cedar::Color faded(cedar::Color color, float alpha) {
			color.a *= alpha;
			return color;
		}

	} // namespace

	// An item's name on one line. What it is cuts off where the room ends, so a long name
	// never runs under its neighbours, and whose it is stays whole after it.
	class GearNameLine : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
			sitka::Style textStyle;
		};

		explicit GearNameLine(const Args& args)
			: textStyle(args.textStyle) {}

		[[nodiscard]] const char* typeName() const override { return "GearNameLine"; }

		void setName(const ItemName& name) {
			kind.get()->setText(name.kind);
			owner.get()->setText(name.owner);
			owner.get()->setVisible(!name.owner.empty());
		}

	  protected:
		void onMount() override {
			setMinSize({0.0F, sitka::kAuto});
			setOverflow(sitka::Overflow::Clip);
			sitka::Layout line = getLayout();
			line.display = sitka::Display::Flex;
			line.gap = getContext()->getTheme().get(tokens::spacing::space1);
			setLayout(line);
			sitka::Ref<sitka::Component> clip =
				addChild<sitka::Component>({.minSize = {0.0F, sitka::kAuto}, .overflow = sitka::Overflow::Clip});
			kind = clip.addChild<sitka::Text>({.style = textStyle});
			owner = addChild<sitka::Text>({.visible = false, .layout = {.flexShrink = 0.0F}, .style = textStyle});
		}

	  private:
		sitka::Style			textStyle;
		sitka::Ref<sitka::Text> kind;
		sitka::Ref<sitka::Text> owner;
	};

	// A paperdoll slot: a mono kicker over the item's name, or "+ Empty". A filled slot takes an
	// accent border, and a two-hand item a "2H" chip.
	class GearSlotBox : public sitka::Rectangle {
	  public:
		struct Args {
			UI_COMMON_ARGS
			std::string label;
		};

		explicit GearSlotBox(const Args& args)
			: label(args.label) {}

		[[nodiscard]] const char* typeName() const override { return "GearSlotBox"; }

		void setItem(const ItemName& item, const std::string& chipText) {
			filled = true;
			name.get()->setName(item);
			chipLabel.get()->setText(chipText);
			chip.get()->setVisible(!chipText.empty());
			show();
		}

		void setEmpty() {
			filled = false;
			show();
		}

	  protected:
		void onMount() override {
			const sitka::Theme& theme = getContext()->getTheme();
			// At least the stub's height, and taller where a filled slot's name needs it.
			setMinSize({sitka::kAuto, kSlotBoxHeight});
			sitka::Layout column = getLayout();
			column.display = sitka::Display::Flex;
			column.flexDirection = sitka::FlexDirection::Column;
			column.gap = theme.get(tokens::spacing::space1);
			column.padding = {5.0F, theme.get(tokens::spacing::space2)};
			setLayout(column);
			addChild<sitka::Text>({.style = tabs::kickerText(theme, tokens::color::textFaint), .text = label});
			sitka::Ref<sitka::Component> row = addChild<sitka::Component>({
				.layout = {.display = sitka::Display::Flex, .gap = theme.get(tokens::spacing::space15), .alignItems = sitka::AlignItems::Center},
			});
			empty = row.addChild<sitka::Text>(
				{.style = world_sim::text(theme, {.size = tokens::fontSize::fsXs, .color = tokens::color::textFaint}), .text = "+ Empty"}
			);
			name = row.addChild<GearNameLine>(
				{.layout = {.flexGrow = 1.0F}, .textStyle = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::textBright})}
			);
			chip = row.addChild<sitka::Rectangle>({
				.layout = {.display = sitka::Display::Flex, .padding = {1.0F, theme.get(tokens::spacing::space1)}},
				.style = {
					.backgroundColor = faded(theme.get(tokens::color::accent), 0.15F),
					.borderColor = faded(theme.get(tokens::color::accent), 0.5F),
					.borderWidth = theme.get(tokens::border::bw),
					.borderRadius = theme.get(tokens::radius::rSm),
				},
			});
			chipLabel = chip.addChild<sitka::Text>(
				{.style = world_sim::text(
					 theme, {.family = sitka::tokens::font::family::mono, .size = tokens::fontSize::fs2xs, .color = tokens::color::accent}
				 )}
			);
			show();
		}

	  private:
		void show() {
			if (getContext() == nullptr || empty.get() == nullptr) {
				return;
			}
			const sitka::Theme&		theme = getContext()->getTheme();
			const cedar::Color fill = theme.get(tokens::color::bgInset);
			setStyle({
				.backgroundColor = filled ? fill : faded(fill, kEmptyWash),
				.borderColor = theme.get(filled ? tokens::color::accent : tokens::color::lineHairline),
				.borderWidth = theme.get(tokens::border::bw),
				.borderRadius = theme.get(tokens::radius::rSm),
			});
			empty.get()->setVisible(!filled);
			name.get()->setVisible(filled);
			if (!filled) {
				chip.get()->setVisible(false);
			}
		}

		std::string			   label;
		bool				   filled = false;
		sitka::Ref<sitka::Text>	   empty;
		sitka::Ref<GearNameLine>	   name;
		sitka::Ref<sitka::Rectangle> chip;
		sitka::Ref<sitka::Text>	   chipLabel;
	};

	// A row of text at the left and an optional mono value at the right, in the accent: a section's
	// header ("FIELD PACK", "14.3 / 30 kg") or a caption.
	class GearTextRow : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
			std::string left;
			std::string right;
			sitka::Style	leftStyle;
		};

		explicit GearTextRow(const Args& args)
			: left(args.left),
			  right(args.right),
			  leftStyle(args.leftStyle) {}

		[[nodiscard]] const char* typeName() const override { return "GearTextRow"; }

		void setLeft(const std::string& text) { leftText.get()->setText(text); }
		void setRight(const std::string& text) {
			rightText.get()->setText(text);
			rightText.get()->setVisible(!text.empty());
		}

	  protected:
		void onMount() override {
			const sitka::Theme& theme = getContext()->getTheme();
			sitka::Layout		 row = getLayout();
			row.display = sitka::Display::Flex;
			row.gap = theme.get(tokens::spacing::space2);
			row.alignItems = sitka::AlignItems::Center;
			setLayout(row);
			leftText = addChild<sitka::Text>({.layout = {.flexGrow = 1.0F}, .style = leftStyle, .text = left});
			sitka::Style value = world_sim::text(
				theme, {.family = sitka::tokens::font::family::mono, .size = tokens::fontSize::fsSm, .color = tokens::color::accent}
			);
			value.fontSize = leftStyle.fontSize;
			rightText = addChild<sitka::Text>({.visible = !right.empty(), .style = value, .text = right});
		}

	  private:
		std::string		  left;
		std::string		  right;
		sitka::Style		  leftStyle;
		sitka::Ref<sitka::Text> leftText;
		sitka::Ref<sitka::Text> rightText;
	};

	// One backpack stack: its name, the quantity and the mass, the last two right-aligned in columns.
	class GearStackRow : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
		};

		[[nodiscard]] const char* typeName() const override { return "GearStackRow"; }

		void setItem(const GearItem& item) {
			name.get()->setName(item.name);
			quantity.get()->setText(item.quantity > 1 ? "x" + std::to_string(item.quantity) : std::string());
			mass.get()->setText(kg1(item.totalKg) + " kg");
		}

	  protected:
		void onMount() override {
			const sitka::Theme& theme = getContext()->getTheme();
			setSize({getSizeSpec().width, kStackRowHeight});
			sitka::Layout row = getLayout();
			row.display = sitka::Display::Flex;
			row.alignItems = sitka::AlignItems::Center;
			setLayout(row);
			name = addChild<GearNameLine>(
				{.layout = {.flexGrow = 1.0F}, .textStyle = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::text})}
			);
			const sitka::Style right{.textAlign = cedar::HorizontalAlign::Right};
			quantity = addChild<sitka::Text>({
				.size = {kQtyColumn, sitka::kAuto},
				.style =
					world_sim::text(
						theme, {.family = sitka::tokens::font::family::mono, .size = tokens::fontSize::fs2xs, .color = tokens::color::textDim}
					)
						.extend(right),
			});
			mass = addChild<sitka::Text>({
				.size = {kKgColumn, sitka::kAuto},
				.style = world_sim::text(
							 theme,
							 {.family = sitka::tokens::font::family::mono, .size = tokens::fontSize::fs2xs, .color = tokens::color::dataBright}
				)
							 .extend(right),
			});
		}

	  private:
		sitka::Ref<GearNameLine> name;
		sitka::Ref<sitka::Text> quantity;
		sitka::Ref<sitka::Text> mass;
	};

	// A quick-draw belt slot: a bordered square with a tool glyph when filled, a faint plus when not.
	class GearBeltCell : public sitka::Rectangle {
	  public:
		struct Args {
			UI_COMMON_ARGS
		};

		[[nodiscard]] const char* typeName() const override { return "GearBeltCell"; }

		void setFilled(bool value) {
			filled = value;
			show();
		}

	  protected:
		void onMount() override {
			const sitka::Theme& theme = getContext()->getTheme();
			setSize({kBeltCellSize, kBeltCellSize});
			sitka::Layout centre = getLayout();
			centre.display = sitka::Display::Flex;
			centre.alignItems = sitka::AlignItems::Center;
			centre.justifyContent = sitka::JustifyContent::Center;
			setLayout(centre);
			tool = addChild<sitka::Icon>(
				{.size = {kToolIcon, kToolIcon}, .style = {.color = theme.get(tokens::color::accent)}, .name = "hammer"}
			);
			plus = addChild<sitka::Icon>(
				{.size = {kPlusIcon, kPlusIcon}, .style = {.color = theme.get(tokens::color::textDim)}, .name = "plusBold"}
			);
			show();
		}

	  private:
		void show() {
			if (getContext() == nullptr || tool.get() == nullptr) {
				return;
			}
			const sitka::Theme&		theme = getContext()->getTheme();
			const cedar::Color fill = theme.get(tokens::color::bgInset);
			setStyle({
				.backgroundColor = filled ? fill : faded(fill, kEmptyWash),
				.borderColor = theme.get(filled ? tokens::color::lineEdge : tokens::color::lineHairline),
				.borderWidth = theme.get(tokens::border::bw),
				.borderRadius = theme.get(tokens::radius::rSm),
			});
			tool.get()->setVisible(filled);
			plus.get()->setVisible(!filled);
		}

		bool			  filled = false;
		sitka::Ref<sitka::Icon> tool;
		sitka::Ref<sitka::Icon> plus;
	};

	// The colonist, standing and facing the viewer in what he wears, by the mesh the world draws him with. One scale for
	// every colonist, so a tall one is taller here too. Built when he or the loaded definitions change.
	class GearFigure : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
		};

		[[nodiscard]] const char* typeName() const override { return "GearFigure"; }

		void show(const GearPerson& value) {
			if (value != person) {
				person = value;
				shown.reset();
			}
		}

	  protected:
		void onMount() override { setSize({kFigureWidth, kFigureHeight}); }

		void render() override {
			const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			if (!shown.has_value() || generation != registry.generation()) {
				build(registry);
			}
			if (shown->pieces.empty()) {
				return;
			}
			const glm::vec2 extent = box.high - box.low;
			const glm::vec2 middle = (box.high + box.low) / 2.0F;
			const float		scale = std::min(size.x / extent.x, size.y / extent.y);
			const worldview::ItemScreenFrame frame{
				.pivot = {size.x * 0.5F - middle.x * scale, size.y * 0.5F - middle.y * scale}, .pixelsPerMeter = scale
			};
			const assets::ItemOverlayStyle& look = assets::ConstructionRegistry::Get().rendering().itemOverlays;
			for (const cedar::TessellatedMesh& piece : shown->pieces) {
				worldview::drawItemView(piece, frame, look, {.opacity = opacity(), .key = drawKey()});
			}
		}

	  private:
		void build(const assets::AssetRegistry& registry) {
			shown.emplace();
			const assets::AssetDefinition* def = registry.getDefinition(person.defName);
			if (def == nullptr || def->figure == nullptr) {
				return;
			}
			if (generation != registry.generation() || boxDef != person.defName) {
				box = worldview::stageBox(*def, std::string(assets::kStandClip), std::string(), assets::Viewpoint::Front, 1);
				boxDef = person.defName;
				generation = registry.generation();
			}
			const assets::FigureLook look = worldview::personLook(
				*def, person.body.has_value() ? &*person.body : nullptr, person.worn.has_value() ? &*person.worn : nullptr
			);
			shown = worldview::FigureStager{}.build(worldview::stageFigure(*def->figure, worldview::openingPicks(*def->figure), 0.0F), look);
		}

		GearPerson							   person;
		std::optional<worldview::StagedFigure> shown;
		worldview::StageBox					   box;
		std::string							   boxDef;		   ///< the figure def `box` is of
		std::optional<uint64_t>				   generation; ///< the registry's when `box` and `shown` were built
	};

	namespace {

		sitka::Ref<sitka::Component> column(sitka::Component& parent, float gap, float grow = 0.0F) {
			return parent.addChild<sitka::Component>({
				.size = {grow > 0.0F ? sitka::Length(0.0F) : sitka::kAuto, sitka::kAuto},
				.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = gap, .flexGrow = grow},
			});
		}

		// A slot has no column for the quantity, so it is part of the name.
		ItemName slotName(const GearItem& item) {
			ItemName name = item.name;
			if (item.quantity > 1) {
				name.kind += " x" + std::to_string(item.quantity);
			}
			return name;
		}

	} // namespace

	void GearTabView::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		const float		 sectionGap = theme.get(tokens::spacing::space4);
		const float		 slotGap = theme.get(tokens::spacing::space15);
		const float		 rowGap = theme.get(tokens::spacing::space1);
		sitka::Layout		 layout = getLayout();
		layout.display = sitka::Display::Flex;
		layout.flexDirection = sitka::FlexDirection::Column;
		layout.gap = sectionGap;
		setLayout(layout);

		const float		heading = theme.get(tokens::fontSize::fsSm);
		const sitka::Style headingStyle =
			world_sim::text(
				theme, {.family = sitka::tokens::font::family::display, .size = tokens::fontSize::fsSm, .color = tokens::color::textBright}
			)
				.extend({
					.letterSpacing = heading * theme.get(tokens::letterSpacing::lsWide),
					.textTransform = cedar::TextTransform::Uppercase,
				});
		const sitka::Style captionStyle = world_sim::text(theme, {.size = tokens::fontSize::fs2xs, .color = tokens::color::textFaint});

		// The paperdoll: what is worn, the figure, back and belt and the hands.
		sitka::Ref<sitka::Component> paperdoll = addChild<sitka::Component>({.layout = {.display = sitka::Display::Flex, .gap = sectionGap}});
		sitka::Ref<sitka::Component> worn = column(*paperdoll.get(), slotGap, 1.0F);
		// Only a pack has a slot, on the back, so the rest of what is worn is a plain list.
		worn.addChild<GearTextRow>({.left = "Worn", .leftStyle = headingStyle});
		const sitka::Style wornStyle = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::text});
		for (sitka::Ref<GearNameLine>& row : wornRows) {
			row = worn.addChild<GearNameLine>({.id = "gear_worn_row", .visible = false, .textStyle = wornStyle});
		}
		wornMoreRow = worn.addChild<GearTextRow>({.visible = false, .leftStyle = captionStyle});
		wornEmptyRow = worn.addChild<GearTextRow>(
			{.left = "Nothing worn", .leftStyle = world_sim::text(theme, {.size = tokens::fontSize::fsXs, .color = tokens::color::textFaint})}
		);
		sitka::Ref<sitka::Component> figureColumn = paperdoll.addChild<sitka::Component>({
			.size = {kFigureWidth, sitka::kAuto},
			.layout = {
				.display = sitka::Display::Flex,
				.flexDirection = sitka::FlexDirection::Column,
				.alignItems = sitka::AlignItems::Center,
				.justifyContent = sitka::JustifyContent::Center,
			},
		});
		figure = figureColumn.addChild<GearFigure>({.id = "gear_figure"});
		sitka::Ref<sitka::Component> carried = column(*paperdoll.get(), slotGap, 1.0F);
		backBox = carried.addChild<GearSlotBox>({.id = "gear_back", .label = "Back"});
		carried.addChild<GearSlotBox>({.label = "Belt"});
		bothHandsBox = carried.addChild<GearSlotBox>({.visible = false, .label = "Both Hands"});
		leftHandBox = carried.addChild<GearSlotBox>({.label = "Left Hand"});
		rightHandBox = carried.addChild<GearSlotBox>({.label = "Right Hand"});

		// The Field Pack: the cargo meter over the stacks.
		sitka::Ref<sitka::Component> pack = column(*this, rowGap);
		packHeader = pack.addChild<GearTextRow>({.left = "Field Pack", .leftStyle = headingStyle});
		packMeter = pack.addChild<sitka::ProgressBar>({.value = 0.0F, .tone = sitka::Tone::Info, .controlSize = sitka::ControlSize::Sm});
		pack.addChild<GearTextRow>({.left = "Weight-based - cargo in hands & pack - tools ride free", .leftStyle = captionStyle});
		sitka::Ref<sitka::Component> stacks = column(*pack.get(), theme.get(tokens::spacing::space05));
		for (sitka::Ref<GearStackRow>& row : packRows) {
			row = stacks.addChild<GearStackRow>({.id = "gear_pack_row", .visible = false});
		}
		packMoreRow = stacks.addChild<GearTextRow>({.visible = false, .leftStyle = captionStyle});
		packEmptyRow = stacks.addChild<GearTextRow>(
			{.left = "Nothing carried",
			 .leftStyle = world_sim::text(theme, {.size = tokens::fontSize::fsXs, .color = tokens::color::textFaint})}
		);

		// The Tool Belt: two quick-draw slots.
		sitka::Ref<sitka::Component> belt = column(*this, rowGap);
		beltHeader = belt.addChild<GearTextRow>({.left = "Tool Belt", .leftStyle = headingStyle});
		belt.addChild<GearTextRow>({.left = "Quick-draw slots - one-hand tools only", .leftStyle = captionStyle});
		sitka::Ref<sitka::Component> cells =
			belt.addChild<sitka::Component>({.layout = {.display = sitka::Display::Flex, .gap = theme.get(tokens::spacing::space2)}});
		for (sitka::Ref<GearBeltCell>& cell : beltCells) {
			cell = cells.addChild<GearBeltCell>({});
		}

		totalMeter =
			addChild<sitka::ProgressBar>({.value = 0.0F, .tone = sitka::Tone::Info, .label = "Carry Load", .controlSize = sitka::ControlSize::Sm});
		update({});
	}

	void GearTabView::update(const GearData& gear) {
		if (totalMeter.get() == nullptr) {
			return;
		}

		figure.get()->show(gear.person);

		for (size_t i = 0; i < kWornRowPool; ++i) {
			GearNameLine& row = *wornRows[i].get();
			row.setVisible(i < gear.worn.size());
			if (i < gear.worn.size()) {
				row.setName(gear.worn[i]);
			}
		}
		const bool moreWorn = gear.worn.size() > kWornRowPool;
		wornMoreRow.get()->setVisible(moreWorn);
		if (moreWorn) {
			wornMoreRow.get()->setLeft("+" + std::to_string(gear.worn.size() - kWornRowPool) + " more");
		}
		wornEmptyRow.get()->setVisible(gear.worn.empty() && !gear.back.has_value());

		if (gear.back.has_value()) {
			backBox.get()->setItem(*gear.back, "");
		} else {
			backBox.get()->setEmpty();
		}

		// One spanning box for a two-hand armful, otherwise a box per hand.
		bothHandsBox.get()->setVisible(gear.bothHands);
		leftHandBox.get()->setVisible(!gear.bothHands);
		rightHandBox.get()->setVisible(!gear.bothHands);
		if (gear.bothHands && gear.leftHand.has_value()) {
			bothHandsBox.get()->setItem(slotName(*gear.leftHand), "2H");
		} else {
			const auto hand = [](GearSlotBox& box, const std::optional<GearItem>& item) {
				if (item.has_value()) {
					box.setItem(slotName(*item), "");
				} else {
					box.setEmpty();
				}
			};
			hand(*leftHandBox.get(), gear.leftHand);
			hand(*rightHandBox.get(), gear.rightHand);
		}

		const float cargo = gear.capacityKg > 0.0F ? gear.cargoKg / gear.capacityKg : 0.0F;
		packHeader.get()->setRight(kg1(gear.cargoKg) + " / " + kg0(gear.capacityKg) + " kg");
		packMeter.get()->setValue(cargo);
		packMeter.get()->setTone(cargo > kLoadWarn ? sitka::Tone::Warning : sitka::Tone::Info);

		for (size_t i = 0; i < kPackRowPool; ++i) {
			GearStackRow& row = *packRows[i].get();
			row.setVisible(i < gear.items.size());
			if (i < gear.items.size()) {
				row.setItem(gear.items[i]);
			}
		}
		const bool more = gear.items.size() > kPackRowPool;
		packMoreRow.get()->setVisible(more);
		if (more) {
			packMoreRow.get()->setLeft("+" + std::to_string(gear.items.size() - kPackRowPool) + " more");
		}
		packEmptyRow.get()->setVisible(gear.items.empty());

		size_t beltUsed = 0;
		for (size_t i = 0; i < beltCells.size(); ++i) {
			const bool filled = gear.belt[i].has_value();
			beltCells[i].get()->setFilled(filled);
			beltUsed += filled ? 1 : 0;
		}
		beltHeader.get()->setRight(
			std::to_string(beltUsed) + " / " + std::to_string(beltCells.size()) + " slots - " + kg1(gear.beltKg) + " kg"
		);

		const float total = gear.capacityKg > 0.0F ? gear.totalKg / gear.capacityKg : 0.0F;
		totalMeter.get()->setValue(total);
		totalMeter.get()->setValueText(kg1(gear.totalKg) + " / " + kg0(gear.capacityKg) + " kg");
		totalMeter.get()->setTone(total > kLoadWarn ? sitka::Tone::Warning : sitka::Tone::Info);
	}

} // namespace world_sim
