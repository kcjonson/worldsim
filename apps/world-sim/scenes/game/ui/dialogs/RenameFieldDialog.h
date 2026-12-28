#pragma once

// RenameFieldDialog - a modal sitka::Dialog with a field's name to type over, opened from the field's panel. The HUD
// takes no focus, so the name is typed here and its keys never reach the world. Rename and Enter hand the name over and
// close; a blank one can't be.

#include <fields/FieldStore.h>

#include <sitka/components/Button.h>
#include <sitka/components/Dialog.h>
#include <sitka/components/TextInput.h>

#include <functional>
#include <string>

namespace world_sim {

	class RenameFieldDialog {
	  public:
		using RenamedCallback = std::function<void(fields::FieldId field, const std::string& name)>;

		explicit RenameFieldDialog(RenamedCallback onRenamed);

		// Its rows' callbacks hold it.
		RenameFieldDialog(const RenameFieldDialog&) = delete;
		RenameFieldDialog& operator=(const RenameFieldDialog&) = delete;
		RenameFieldDialog(RenameFieldDialog&&) = delete;
		RenameFieldDialog& operator=(RenameFieldDialog&&) = delete;
		~RenameFieldDialog() = default;

		void open(sitka::Component& opener, fields::FieldId field, const std::string& name, int player = 0);
		void close();

		[[nodiscard]] bool			  isOpen() const { return dialog.get() != nullptr; }
		[[nodiscard]] fields::FieldId fieldId() const { return field; }

	  private:
		void build(sitka::Dialog& shown, const std::string& name, int player);
		void accept();

		RenamedCallback onRenamed;
		fields::FieldId field = fields::kInvalidField;

		sitka::Ref<sitka::Dialog>	 dialog;
		sitka::Ref<sitka::TextInput> nameInput;
		sitka::Ref<sitka::Button>	 renameButton;
	};

} // namespace world_sim
