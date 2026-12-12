#include "GlobalTaskRow.h"

#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>

#include <format>
#include <string>

namespace world_sim {

	namespace {

		constexpr float kPadding = 4.0F;
		constexpr float kGap = 8.0F; // between the description and its position and distance
		constexpr float kLine1Size = 12.0F;
		constexpr float kLine2Size = 10.0F;

		sitka::ColorToken statusColor(const adapters::GlobalTaskDisplayData& task) {
			return task.isBlocked ? tokens::color::textDim : tokens::color::statusOk;
		}

	} // namespace

	GlobalTaskRow::GlobalTaskRow(const Args& args)
		: task(args.task) {}

	void GlobalTaskRow::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		setLayout({.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = 2.0F, .padding = kPadding});
		setMargin(2.0F);
		const sitka::Style		   line1Style{.color = theme.get(tokens::color::text), .fontSize = kLine1Size};
		sitka::Ref<sitka::Component> head =
			addChild<sitka::Component>({.layout = {.display = sitka::Display::Flex, .gap = kGap, .alignItems = sitka::AlignItems::Start}});
		description = head.addChild<sitka::Text>({.layout = {.flexGrow = 1.0F}, .style = line1Style, .wrap = true});
		where = head.addChild<sitka::Text>({.layout = {.flexShrink = 0.0F}, .style = line1Style});
		line2 = addChild<sitka::Text>({.style = {.fontSize = kLine2Size}, .wrap = true});
		show();
	}

	void GlobalTaskRow::setTaskData(const adapters::GlobalTaskDisplayData& value) {
		task = value;
		show();
	}

	void GlobalTaskRow::show() {
		sitka::Text* what = description.get();
		sitka::Text* at = where.get();
		sitka::Text* second = line2.get();
		if (what == nullptr || at == nullptr || second == nullptr) {
			return;
		}
		what->setText(task.description);
		at->setText(std::format("{}  {}", task.position, task.distance));
		std::string status = task.status;
		if (!task.statusDetail.empty()) {
			status += " - " + task.statusDetail;
		}
		second->setText(status);
		second->setStyle({.color = getContext()->getTheme().get(statusColor(task)), .fontSize = kLine2Size});
	}

} // namespace world_sim
