#include "RenameFieldDialog.h"

#include <sitka/Context.h>
#include <sitka/theme/Variants.h>

#include <algorithm>
#include <cstddef>
#include <utility>

namespace world_sim {

	namespace {

		constexpr float		  kWidth = 380.0F;
		constexpr std::size_t kLongestName = 28; // characters: a line of the field's panel

		// As FieldStore::rename has it.
		bool isBlank(const std::string& name) {
			return name.find_first_not_of(" \t\r\n") == std::string::npos;
		}

	} // namespace

	RenameFieldDialog::RenameFieldDialog(RenamedCallback onRenamed)
		: onRenamed(std::move(onRenamed)) {}

	void RenameFieldDialog::open(sitka::Component& opener, fields::FieldId fieldToName, const std::string& name, int player) {
		if (isOpen()) {
			return;
		}
		field = fieldToName;
		dialog = sitka::Dialog::open(
			opener,
			{
				.id = "rename_field",
				.title = "Rename field",
				.panelSize = {kWidth, sitka::kAuto},
				.footer = true,
				.onClose = [this] { dialog = {}; },
			},
			player
		);
		if (sitka::Dialog* shown = dialog.get()) {
			build(*shown, name, player);
		}
	}

	void RenameFieldDialog::close() {
		if (sitka::Dialog* shown = dialog.get()) {
			shown->close();
		}
	}

	void RenameFieldDialog::build(sitka::Dialog& shown, const std::string& name, int player) {
		const float height = sitka::sizeMetrics(shown.getContext()->getTheme(), sitka::ControlSize::Md).controlHeight;
		nameInput = shown.content().addChild<sitka::TextInput>({
			.id = "rename_field_name",
			.size = {sitka::percent(100.0F), height},
			.text = name,
			.maxLength = std::max(kLongestName, name.size()),
			.onChange = [this](const std::string& typed) { renameButton.get()->setEnabled(!isBlank(typed)); },
			.onSubmit = [this](const std::string& /*typed*/) { accept(); },
		});
		const sitka::Ref<sitka::Component> actions = shown.footer();
		actions.addChild<sitka::Button>({.id = "rename_field_cancel", .label = "Cancel", .onPress = [this] { close(); }});
		renameButton = actions.addChild<sitka::Button>({
			.id = "rename_field_accept",
			.label = "Rename",
			.variant = sitka::ButtonVariant::Primary,
			.onPress = [this] { accept(); },
		});
		nameInput.get()->focus(player);
	}

	void RenameFieldDialog::accept() {
		const std::string typed = nameInput.get()->getText();
		if (isBlank(typed)) {
			return;
		}
		close();
		if (onRenamed) {
			onRenamed(field, typed);
		}
	}

} // namespace world_sim
