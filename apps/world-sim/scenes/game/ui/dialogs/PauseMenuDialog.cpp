#include "PauseMenuDialog.h"

#include <sitka/Context.h>
#include <sitka/components/ListRow.h>

#include <string>
#include <utility>

namespace world_sim {

	namespace {

		constexpr float kDialogWidth = 420.0F;
		constexpr float kRowHeight = 44.0F;

	} // namespace

	PauseMenuDialog::PauseMenuDialog(const Args& args)
		: onClose(args.onClose),
		  onSettings(args.onSettings),
		  onMainMenu(args.onMainMenu),
		  onQuitGame(args.onQuitGame) {}

	void PauseMenuDialog::open(sitka::Component& opener, int player) {
		if (isOpen()) {
			return;
		}
		this->player = player;
		dialog = sitka::Dialog::open(
			opener,
			{
				.id = "pause_menu",
				.title = "Menu",
				.kicker = "Paused",
				.panelSize = {kDialogWidth, sitka::kAuto},
				.onClose =
					[this] {
						dialog = {};
						if (onClose) {
							onClose();
						}
					},
			},
			player
		);
		if (sitka::Dialog* shown = dialog.get()) {
			build(*shown);
		}
	}

	void PauseMenuDialog::close() {
		if (sitka::Dialog* shown = dialog.get()) {
			sitka::Context&			  context = *shown->getContext();
			const sitka::Ref<sitka::Dialog> entry = dialog;
			dialog = {};
			context.closeOverlay(entry);
		}
	}

	void PauseMenuDialog::build(sitka::Dialog& shown) {
		const sitka::Ref<sitka::Component> rows = shown.content().addChild<sitka::Component>({
			.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = 2.0F},
		});
		// A row with no action is disabled, and dimmed, since ListRow draws disabled the same as enabled.
		const auto row = [&rows](const char* id, const char* label, const char* hint, const char* icon, std::function<void()> action) {
			const bool available = action != nullptr;
			return rows.addChild<sitka::ListRow>({
				.id = id,
				.enabled = available,
				.size = {sitka::percent(100.0F), kRowHeight},
				.label = label,
				.trailing = hint,
				.icon = icon,
				.dim = !available,
				.onPress = std::move(action),
			});
		};
		// First, so the focus the dialog moves in lands here: Space, the pause key, resumes rather than
		// pressing Main Menu.
		const sitka::Ref<sitka::ListRow> resume = row("pause_menu_resume", "Resume", "Back to the colony", "play", [this] {
			if (sitka::Dialog* shown = dialog.get()) {
				shown->close();
			}
		});
		row("pause_menu_save", "Save", "Not available yet", "save", nullptr);
		row("pause_menu_load", "Load", "Not available yet", "list", nullptr);
		// Focus goes back to Resume first, so the menu Settings returns to resumes on Space as it did when it opened.
		row("pause_menu_settings", "Settings", "Interface and drawing", "gear", [this, resume] {
			if (sitka::Dialog* shown = dialog.get()) {
				shown->getContext()->focus(resume, player);
			}
			if (onSettings) {
				onSettings();
			}
		});
		row("pause_menu_main_menu", "Main Menu", "Unsaved progress is lost", "home", onMainMenu);
		row("pause_menu_quit", "Quit Game", "Quit to desktop", "close", onQuitGame);
	}

} // namespace world_sim
