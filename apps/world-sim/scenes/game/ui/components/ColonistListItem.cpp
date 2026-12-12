#include "ColonistListItem.h"

#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <sitka/theme/Variants.h>

#include <algorithm>
#include <string>

namespace world_sim {

	namespace {

		constexpr float kWidth = 184.0F;
		constexpr float kHeight = 46.0F;
		constexpr float kAvatar = 30.0F;
		constexpr float kPad = 8.0F;
		constexpr float kEdge = 2.0F;
		// The name row is always as tall as the episode badge, so the badge coming and going moves nothing on the card;
		// the info column holds that row and the activity meter under it.
		constexpr float kTopRowHeight = 20.0F;
		constexpr float kInfoHeight = 35.0F;

		std::string firstNameOf(const std::string& full) {
			const std::size_t space = full.find(' ');
			return space == std::string::npos ? full : full.substr(0, space);
		}

	} // namespace

	ColonistListItem::ColonistListItem(const Args& args)
		: data(args.colonist),
		  selected(args.isSelected),
		  onSelect(args.onSelect) {}

	void ColonistListItem::onMount() {
		Control::onMount();
		const sitka::Theme& theme = getContext()->getTheme();
		const sitka::Size	 spec = getSizeSpec();
		setSize({spec.width.isAuto() ? sitka::Length(kWidth) : spec.width, spec.height.isAuto() ? sitka::Length(kHeight) : spec.height});
		setLayout({
			.display = sitka::Display::Flex,
			.gap = theme.get(tokens::spacing::space2),
			.padding = {0.0F, kPad},
			.alignItems = sitka::AlignItems::Center,
		});
		const sitka::Style edge{.backgroundColor = theme.get(tokens::color::accent)};
		selectedEdge = addChild<sitka::Rectangle>({
			.size = {kEdge, sitka::kAuto},
			.layout = {.position = sitka::Position::Absolute, .inset = {.top = kEdge, .bottom = kEdge, .left = 0.0F}},
			.style = edge,
		});
		controlledEdge = addChild<sitka::Rectangle>({
			.size = {kEdge, sitka::kAuto},
			.layout = {.position = sitka::Position::Absolute, .inset = {.top = kEdge, .right = 0.0F, .bottom = kEdge}},
			.style = {.backgroundColor = theme.get(tokens::color::data)},
		});
		avatar = addChild<theme::Avatar>({.size = {kAvatar, kAvatar}, .seed = data.name});
		sitka::Ref<sitka::Component> info = addChild<sitka::Component>({
			.size = {sitka::kAuto, kInfoHeight},
			.layout = {
				.display = sitka::Display::Flex,
				.flexDirection = sitka::FlexDirection::Column,
				.justifyContent = sitka::JustifyContent::SpaceBetween,
				.flexGrow = 1.0F
			},
		});
		sitka::Ref<sitka::Component> top = info.addChild<sitka::Component>({
			.size = {sitka::kAuto, kTopRowHeight},
			.layout =
				{.display = sitka::Display::Flex, .gap = theme.get(tokens::spacing::space1), .alignItems = sitka::AlignItems::Center, .flexShrink = 0.0F},
		});
		name = top.addChild<sitka::Text>(
			{.layout = {.flexGrow = 1.0F},
			 .style = world_sim::text(
				 theme, {.family = sitka::tokens::font::family::display, .size = tokens::fontSize::fsSm, .color = tokens::color::textBright}
			 )}
		);
		// Orange, the kit's warning: every shipped episode is a mood the player should see, none of them a danger.
		episode = top.addChild<sitka::Badge>({.visible = false, .label = kEpisodeBadge, .tone = sitka::Tone::Warning});
		mood = top.addChild<sitka::Text>(
			{.style = world_sim::text(
				 theme, {.family = sitka::tokens::font::family::mono, .size = tokens::fontSize::fs2xs, .color = tokens::color::text}
			 )}
		);
		activity = info.addChild<sitka::ProgressBar>({.controlSize = sitka::ControlSize::Sm, .inlineLabel = true});
		show();
	}

	void ColonistListItem::setSelected(bool value) {
		if (selected != value) {
			selected = value;
			show();
		}
	}

	void ColonistListItem::setColonistData(const adapters::ColonistData& value) {
		data = value;
		show();
	}

	void ColonistListItem::activate() {
		if (onSelect) {
			onSelect(data.id);
		}
	}

	// The card's surface, edges, avatar, labels and meter from the data, the selection and control.
	void ColonistListItem::show() {
		if (getContext() == nullptr || activity.get() == nullptr) {
			return;
		}
		const sitka::Theme& theme = getContext()->getTheme();
		const bool		 controlled = data.playerControlled;
		const float		 moodRatio = std::clamp(data.mood / 100.0F, 0.0F, 1.0F);
		setStyle({
			.backgroundColor = theme.get((selected || controlled) ? tokens::color::bgPanelRaised : tokens::color::bgPanel),
			.borderColor = theme.get(controlled ? tokens::color::data : tokens::color::lineHairline),
			.borderWidth = theme.get(tokens::border::bw),
			.borderRadius = theme.get(tokens::radius::rMd),
		});
		selectedEdge.get()->setVisible(selected);
		controlledEdge.get()->setVisible(controlled);
		avatar.get()->setMood(moodRatio);
		avatar.get()->setSelected(selected);
		name.get()->setText(firstNameOf(data.name));
		episode.get()->setVisible(data.inEpisode);
		sitka::Style moodStyle = mood.get()->getDeclaredStyle();
		moodStyle.color = sitka::toneColors(theme, sitka::Tone::Auto, moodRatio).color;
		mood.get()->setStyle(moodStyle);
		mood.get()->setText(std::to_string(static_cast<int>(moodRatio * 100.0F)) + "%");
		// The task meter: an empty track while idle or still walking to the work.
		const bool		 idle = data.activity.empty();
		const bool		 acting = data.activityProgress >= 0.0F;
		sitka::ProgressBar& meter = *activity.get();
		meter.setValue(acting ? data.activityProgress : 0.0F);
		meter.setTone(idle ? sitka::Tone::Default : sitka::Tone::Accent);
		meter.setLabel(idle ? "Idle" : data.activity);
		// An episode's label is long ("Wandering off alone") and its percent says little of a mood that lasts hours, so the
		// meter gives the label the whole track while the badge shows.
		const bool percent = acting && !data.inEpisode;
		meter.setValueText(percent ? std::to_string(static_cast<int>(data.activityProgress * 100.0F)) + "%" : std::string());
	}

} // namespace world_sim
