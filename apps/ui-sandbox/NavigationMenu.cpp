#include "NavigationMenu.h"

#include <theme/Theme.h>
#include <sitka/shapes/Text.h>
#include <sitka/theme/Tokens.h>

#include <string_view>
#include <utility>

namespace ui_sandbox {

	namespace {
		constexpr float kMargin = 10.0F; // from the window's edges
		constexpr float kTabWidth = 116.0F;
		constexpr float kGap = 6.0F; // between the list and the tab
		constexpr float kPanelWidth = 200.0F;
		constexpr float kInset = 4.0F;

		cedar::Vec2 logicalSize(const cedar::Viewport& viewport) {
			return {static_cast<float>(viewport.logicalWidth), static_cast<float>(viewport.logicalHeight)};
		}
	} // namespace

	NavigationMenu::NavigationMenu(app::App& owningApp, Args args)
		: owner(owningApp),
		  scenes(std::move(args.scenes)),
		  context(logicalSize(owningApp.viewport())) {
		context.setScale(owningApp.uiLayoutScale());
		theme::apply(context);
		sitka::Ref<sitka::Component> root = context.root();
		root.get()->setLayout({
			.display = sitka::Display::Flex,
			.flexDirection = sitka::FlexDirection::Column,
			.gap = kGap,
			.padding = kMargin,
			.alignItems = sitka::AlignItems::End,
			.justifyContent = sitka::JustifyContent::End,
		});
		panel = root.addChild<sitka::Rectangle>({
			.id = "menu_panel",
			.visible = false,
			.size = {kPanelWidth, sitka::kAuto},
			.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .padding = kInset},
			.style = sitka::styles::overlay,
			.focusGroup = sitka::FocusGroup{.orientation = sitka::FocusGroup::Orientation::Vertical, .wrap = true},
		});
		panel.addChild<sitka::Text>({.margin = {6.0F, 8.0F}, .style = sitka::styles::label, .text = "SCENES"});
		for (std::size_t i = 0; i < scenes.size(); ++i) {
			rows.push_back(panel.addChild<sitka::ListRow>({
				.id = "menu_" + scenes[i],
				.label = scenes[i],
				.onPress = [this, i] { choose(i); },
			}));
		}
		tab = root.addChild<sitka::Button>({
			.id = "menu_tab",
			.size = {kTabWidth, sitka::kAuto},
			.label = "F1 scenes",
			.controlSize = sitka::ControlSize::Sm,
			.onPress = [this] { setOpen(!open); },
		});
		setOpen(args.open);
	}

	bool NavigationMenu::handleEvent(const sitka::InputEvent& event) {
		using Type = sitka::InputEvent::Type;
		const bool keyboard = event.type == Type::KeyDown || event.type == Type::KeyUp || event.type == Type::Char;
		if (keyboard && event.key == sitka::Key::F1) {
			if (event.type == Type::KeyDown && !event.repeat) {
				setOpen(!open);
			}
			return true;
		}
		if (keyboard) {
			if (!open) {
				return false;
			}
			if (event.type == Type::KeyDown && event.key == sitka::Key::Escape) {
				setOpen(false);
			} else {
				context.dispatch(event);
			}
			return true;
		}
		const bool took = context.dispatch(event);
		return took && event.type != Type::FocusLost;
	}

	void NavigationMenu::update(const app::FrameContext& frame) {
		const std::size_t running = current();
		for (std::size_t i = 0; i < rows.size(); ++i) {
			if (sitka::ListRow* row = rows[i].get()) {
				row->setSelected(i == running);
			}
		}
		context.update(frame.dt);
	}

	void NavigationMenu::render() {
		context.layout();
		context.render();
	}

	void NavigationMenu::onResize(const cedar::Viewport& viewport) {
		context.setViewport(logicalSize(viewport), owner.uiLayoutScale());
	}

	void NavigationMenu::setOpen(bool value) {
		open = value;
		panel.get()->setVisible(open);
		if (open) {
			const std::size_t running = current();
			if (running < rows.size()) {
				rows[running].get()->focus();
			}
		}
	}

	void NavigationMenu::choose(std::size_t index) {
		owner.scenes().switchTo(scenes[index]);
		setOpen(false);
	}

	std::size_t NavigationMenu::current() const {
		const std::string_view top = owner.scenes().topName();
		for (std::size_t i = 0; i < scenes.size(); ++i) {
			if (scenes[i] == top) {
				return i;
			}
		}
		return scenes.size();
	}

} // namespace ui_sandbox
