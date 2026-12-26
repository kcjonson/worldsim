#pragma once

// ItemNameLine - an item's name on one line, as the dossier's Inventory tab and the storage dialog list it. What it
// is cuts off where the room ends, so a long name never runs under its neighbours, and whose it is and how many stay whole after it.

#include "TabStyles.h"

#include "scenes/game/ui/adapters/ItemLabel.h"

#include <sitka/Component.h>
#include <sitka/Context.h>
#include <sitka/shapes/Text.h>

#include <cstdint>
#include <string>

namespace world_sim::tabs {

	class ItemNameLine : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
			sitka::Style textStyle;
		};

		explicit ItemNameLine(const Args& args)
			: textStyle(args.textStyle) {}

		[[nodiscard]] const char* typeName() const override { return "ItemNameLine"; }

		void setName(const ItemName& name, uint32_t quantity = 1) {
			kind.get()->setText(name.kind);
			owner.get()->setText(name.owner);
			owner.get()->setVisible(!name.owner.empty());
			amount.get()->setText("x" + std::to_string(quantity));
			amount.get()->setVisible(quantity > 1);
		}

	  protected:
		void onMount() override {
			const sitka::Theme& theme = getContext()->getTheme();
			setMinSize({0.0F, sitka::kAuto});
			setOverflow(sitka::Overflow::Clip);
			sitka::Layout line = getLayout();
			line.display = sitka::Display::Flex;
			line.gap = theme.get(tokens::spacing::space1);
			setLayout(line);
			sitka::Ref<sitka::Component> clip =
				addChild<sitka::Component>({.minSize = {0.0F, sitka::kAuto}, .overflow = sitka::Overflow::Clip});
			kind = clip.addChild<sitka::Text>({.style = textStyle});
			owner = addChild<sitka::Text>({.visible = false, .layout = {.flexShrink = 0.0F}, .style = textStyle});
			amount = addChild<sitka::Text>(
				{.visible = false,
				 .layout = {.flexShrink = 0.0F},
				 .style = textStyle.extend({.color = theme.get(tokens::color::textDim)})}
			);
		}

	  private:
		sitka::Style			textStyle;
		sitka::Ref<sitka::Text> kind;
		sitka::Ref<sitka::Text> owner;
		sitka::Ref<sitka::Text> amount;
	};

} // namespace world_sim::tabs
