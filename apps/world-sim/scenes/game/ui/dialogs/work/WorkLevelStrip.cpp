#include "WorkLevelStrip.h"

#include "scenes/shared/SalalUi.h"

#include <assets/PriorityConfig.h>

#include <sitka/Context.h>
#include <sitka/components/Control.h>
#include <sitka/shapes/Icon.h>
#include <sitka/shapes/Text.h>

#include <cstdlib>
#include <string>
#include <utility>

namespace world_sim {

	namespace {

		constexpr float kChoiceSize = 26.0F;
		constexpr float kIconSize = 14.0F;
		constexpr float kPad = 4.0F;
		constexpr float kChoiceGap = 2.0F;
		constexpr float kOffCell = 4.0F;

		class LevelChoice : public sitka::Control {
		  public:
			struct Args {
				UI_COMMON_ARGS
				std::optional<int>	  level;
				bool				  selected = false;
				std::function<void()> onPick;
			};

			explicit LevelChoice(const Args& args)
				: level(args.level),
				  selected(args.selected),
				  onPick(args.onPick) {}

			[[nodiscard]] const char* typeName() const override { return "LevelChoice"; }

		  protected:
			void onMount() override {
				const sitka::Theme& theme = getContext()->getTheme();
				setStyle({.backgroundColor = cedar::Color{0.0F, 0.0F, 0.0F, 0.0F}, .borderRadius = theme.get(tokens::radius::rSm)});
				setLayout(
					{.display = sitka::Display::Flex, .alignItems = sitka::AlignItems::Center, .justifyContent = sitka::JustifyContent::Center}
				);
				Control::onMount();
				if (level.has_value()) {
					addChild<sitka::Text>({
						.style = world_sim::text(theme, {.family = sitka::tokens::font::family::mono, .size = tokens::fontSize::fsBase})
									 .extend({.color = workLevelColor(theme, *level)}),
						.text = std::to_string(*level),
					});
				} else {
					addChild<sitka::Icon>(
						{.size = {kIconSize, kIconSize}, .style = {.color = theme.get(tokens::color::textDim)}, .name = "close"}
					);
				}
				setActive(selected);
			}

			void activate() override { onPick(); }

		  private:
			std::optional<int>	  level;
			bool				  selected;
			std::function<void()> onPick;
		};

	} // namespace

	cedar::Color workLevelColor(const sitka::Theme& theme, int level, bool dimmed) {
		constexpr int	   kMiddle = (1 + assets::kLowestWorkLevel) / 2;
		if (dimmed) {
			return theme.get(level > kMiddle ? tokens::color::textDisabled : tokens::color::textDim);
		}
		const cedar::Color plain = theme.get(tokens::color::textBright);
		const cedar::Color end = theme.get(level < kMiddle ? tokens::color::statusOk : tokens::color::textDim);
		const float		   share = static_cast<float>(std::abs(level - kMiddle)) / static_cast<float>(kMiddle - 1);
		return {
			plain.r + ((end.r - plain.r) * share),
			plain.g + ((end.g - plain.g) * share),
			plain.b + ((end.b - plain.b) * share),
			plain.a + ((end.a - plain.a) * share),
		};
	}

	void pickWorkLevel(sitka::KeyEvent& event, const std::function<void(std::optional<int>)>& onLevel) {
		if (event.type != sitka::KeyEvent::Type::Down || event.mods != 0) {
			return;
		}
		if (event.key >= sitka::Key::Num1 && event.key <= sitka::Key::Num9) {
			event.consume();
			onLevel(static_cast<int>(event.key) - static_cast<int>(sitka::Key::Num1) + 1);
		} else if (event.key == sitka::Key::X) {
			event.consume();
			onLevel(std::nullopt);
		}
	}

	WorkLevelStrip::WorkLevelStrip(const Args& args)
		: current(args.current),
		  off(args.off),
		  onLevel(args.onLevel) {}

	sitka::Ref<WorkLevelStrip> WorkLevelStrip::open(
		sitka::Component& host, const sitka::Component& cell, const Args& args, std::function<void()> onDismiss, int player
	) {
		// From the cell's middle, so the same gap clears it whichever side the strip lands on.
		const cedar::Rect			box = cell.screenBounds();
		const cedar::Vec2			middle{box.x + (box.width * 0.5F), box.y + (box.height * 0.5F)};
		sitka::Ref<WorkLevelStrip> strip = host.openOverlay<WorkLevelStrip>(
			args,
			{.kind = sitka::OverlayKind::Menu,
			 .player = player,
			 .placement =
				 sitka::Anchored{
					 .side = sitka::Side::Below,
					 .align = sitka::Align::Center,
					 .gap = (box.height * 0.5F) + kOffCell,
					 .point = host.screenToLocal(middle)
				 },
			 .onDismiss = std::move(onDismiss)}
		);
		if (WorkLevelStrip* shown = strip.get(); shown != nullptr && shown->first.get() != nullptr) {
			shown->first.get()->focus(player);
		}
		return strip;
	}

	sitka::StyleId WorkLevelStrip::themeStyle() const {
		return sitka::styles::overlay.theme;
	}

	void WorkLevelStrip::onMount() {
		setLayout({.display = sitka::Display::Flex, .gap = kChoiceGap, .padding = kPad});
		setFocusGroup(sitka::FocusGroup{.orientation = sitka::FocusGroup::Orientation::Horizontal, .wrap = true});
		for (int level = 0; level <= assets::kLowestWorkLevel; ++level) {
			const std::optional<int>	  picks = level == 0 ? std::nullopt : std::optional(level);
			const bool					  selected = picks.has_value() ? picks == current : off;
			const sitka::Ref<LevelChoice> choice = addChild<LevelChoice>({
				.id = picks.has_value() ? "level_" + std::to_string(level) : std::string("level_off"),
				.size = {kChoiceSize, kChoiceSize},
				.level = picks,
				.selected = selected,
				.onPick = [this, picks] { onLevel(picks); },
			});
			if (selected || level == 0) {
				first = choice;
			}
		}
	}

	void WorkLevelStrip::handleKey(sitka::KeyEvent& event) {
		pickWorkLevel(event, onLevel);
	}

} // namespace world_sim
