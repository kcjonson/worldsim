#include "ClothingSlotBoxes.h"

#include "scenes/game/ui/components/CutText.h"
#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <sitka/components/Control.h>
#include <sitka/shapes/Text.h>

#include <nlohmann/json.hpp>

#include <array>
#include <cstddef>

namespace world_sim {

	namespace {

		using assets::ClothingSlot;

		constexpr float kBoxWidth = 160.0F;
		constexpr float kBoxGap = 6.0F;
		constexpr float kColumnGap = 10.0F;
		constexpr float kPadX = 8.0F;
		constexpr float kInner = kBoxWidth - (2.0F * kPadX);

		constexpr std::array<ClothingSlot, 6>
			kLeft{ClothingSlot::Head, ClothingSlot::Eyes, ClothingSlot::Face, ClothingSlot::Neck, ClothingSlot::Hands, ClothingSlot::Belt};
		constexpr std::array<ClothingSlot, 6> kRight{
			ClothingSlot::Tops,
			ClothingSlot::Midlayer,
			ClothingSlot::Outerwear,
			ClothingSlot::Bottoms,
			ClothingSlot::Footwear,
			ClothingSlot::Underwear,
		};
		constexpr float kBoxHeight =
			(ClothingSlotBoxes::kHeight - (kBoxGap * static_cast<float>(kLeft.size() - 1))) / static_cast<float>(kLeft.size());

	} // namespace

	class ClothingSlotBox : public sitka::Control {
	  public:
		struct Args {
			UI_COMMON_ARGS
			std::string			  name;
			std::function<void()> onPress;
		};

		explicit ClothingSlotBox(const Args& args)
			: name(args.name),
			  onPress(args.onPress) {}

		[[nodiscard]] const char* typeName() const override { return "ClothingSlotBox"; }

		void describe(nlohmann::json& node) const override {
			Control::describe(node);
			node["state"]["selected"] = isSelected;
			node["value"] = data.setting.empty() ? data.text : data.text + " | " + data.setting;
		}

		void show(const ClothingSlotBoxData& value, bool selected) {
			if (value != data) {
				data = value;
				showData();
			}
			if (selected != isSelected) {
				isSelected = selected;
				showSelected();
			}
		}

	  protected:
		void onMount() override {
			const sitka::Theme& theme = getContext()->getTheme();
			setSize({kBoxWidth, kBoxHeight});
			sitka::Layout column = getLayout();
			column.display = sitka::Display::Flex;
			column.flexDirection = sitka::FlexDirection::Column;
			column.justifyContent = sitka::JustifyContent::Center;
			column.gap = theme.get(tokens::spacing::space05);
			column.padding = {0.0F, kPadX};
			setLayout(column);
			showSelected();
			Control::onMount();
			sitka::Ref<sitka::Component> top = addChild<sitka::Component>(
				{.layout = {.display = sitka::Display::Flex, .justifyContent = sitka::JustifyContent::SpaceBetween}}
			);
			label = top.addChild<sitka::Text>(
				{.style = world_sim::text(theme, {.size = tokens::fontSize::fsXs, .color = tokens::color::textDim}), .text = name}
			);
			setting = top.addChild<sitka::Text>({});
			sitka::Ref<sitka::Component> bottom =
				addChild<sitka::Component>({.layout = {.display = sitka::Display::Flex, .gap = theme.get(tokens::spacing::space1)}});
			issue = bottom.addChild<sitka::Text>(
				{.style = world_sim::text(theme, {.size = tokens::fontSize::fsBase, .color = tokens::color::statusWarn}), .text = "!"}
			);
			there = bottom.addChild<sitka::Text>({});
			showData();
		}

		void activate() override { onPress(); }

	  private:
		void showData() {
			const sitka::Theme& theme = getContext()->getTheme();
			const float			gap = theme.get(tokens::spacing::space1);
			setting.get()->setStyle(
				world_sim::text(
					theme, {.size = tokens::fontSize::fsXs, .color = data.isSet ? tokens::color::textBright : tokens::color::textFaint}
				)
			);
			setting.get()->setVisible(!data.setting.empty());
			cutToFit(*setting.get(), data.setting, kInner - label.get()->measureExtent().size.x - (2.0F * gap));
			issue.get()->setVisible(data.hasIssue);
			there.get()->setStyle(
				world_sim::text(
					theme, {.size = tokens::fontSize::fsBase, .color = data.isEmpty ? tokens::color::textFaint : tokens::color::textBright}
				)
			);
			cutToFit(*there.get(), data.text, kInner - (data.hasIssue ? issue.get()->measureExtent().size.x + gap : 0.0F));
		}

		void showSelected() {
			const sitka::Theme& theme = getContext()->getTheme();
			setStyle({
				.backgroundColor = theme.get(isSelected ? tokens::color::bgPanelRaised : tokens::color::bgInset),
				.borderColor = theme.get(isSelected ? tokens::color::textBright : tokens::color::lineEdge),
				.borderWidth = theme.get(tokens::border::bw),
				.borderRadius = theme.get(tokens::radius::rSm),
			});
		}

		std::string				name;
		std::function<void()>	onPress;
		ClothingSlotBoxData		data;
		bool					isSelected = false;
		sitka::Ref<sitka::Text> label;
		sitka::Ref<sitka::Text> setting;
		sitka::Ref<sitka::Text> issue;
		sitka::Ref<sitka::Text> there;
	};

	ClothingSlotBoxes::ClothingSlotBoxes(const Args& args)
		: onSelect(args.onSelect) {}

	void ClothingSlotBoxes::onMount() {
		setSize({getSizeSpec().width, kHeight});
		sitka::Layout row = getLayout();
		row.display = sitka::Display::Flex;
		row.gap = kColumnGap;
		setLayout(row);
		const auto addColumn = [this](const std::array<ClothingSlot, 6>& slots) {
			sitka::Ref<sitka::Component> column = addChild<sitka::Component>({
				.layout =
					{.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = kBoxGap, .flexShrink = 0.0F},
				.focusGroup = sitka::FocusGroup{.orientation = sitka::FocusGroup::Orientation::Vertical},
			});
			for (const ClothingSlot slot : slots) {
				const std::string name(assets::kClothingSlotNames[static_cast<std::size_t>(slot)]);
				boxes[static_cast<std::size_t>(slot)] =
					column.addChild<ClothingSlotBox>({.id = "slot_" + name, .name = name, .onPress = [this, slot] { onSelect(slot); }});
			}
		};
		addColumn(kLeft);
		between = addChild<sitka::Component>({.size = {0.0F, kHeight}, .layout = {.flexGrow = 1.0F}});
		addColumn(kRight);
	}

	void ClothingSlotBoxes::show(const outfits::BySlot<ClothingSlotBoxData>& data, ClothingSlot selected) {
		for (std::size_t slot = 0; slot < boxes.size(); ++slot) {
			boxes[slot].get()->show(data[slot], static_cast<ClothingSlot>(slot) == selected);
		}
	}

} // namespace world_sim
