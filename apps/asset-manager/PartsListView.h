#pragma once

// The detail pane's parts list (rotatable-placed-items.md, section 16): a parts def as its data model holds it
// (assets::partsList), each part with its footprint, its heights, its placements, and what its top and each face
// draws, as key and value rows named as the XML names them, every length in metres. A part's row and each
// placement's row can be pressed while pressing it would mark something in the previews (a part the item was built
// with, placed somewhere). The pane owns the pick: the list reports a press and shows the pick it is given.

#include <assets/PartsAsset.h>
#include <ui/Component.h>
#include <ui/components/Control.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace asset_manager {

	/// What is picked in the parts list: a part, which stands for every placement of it, or one placement.
	struct PartsPick {
		uint32_t				part = 0;  ///< into PartsAsset::parts
		std::optional<uint32_t> placement; ///< into PartsAsset::placements

		bool operator==(const PartsPick&) const = default;
	};

	/// The placements a pick marks: those of its part the item was built with. None for no pick, or for one the item no
	/// longer has (a reload changed it).
	[[nodiscard]] std::vector<uint32_t> pickedPlacements(const assets::PartsAsset& item, const std::optional<PartsPick>& pick);

	/// A key and its value that can be pressed: selected, it takes the list row's active wash and accent bar, as an
	/// asset's row in the tree does. Its value wraps, and the row grows with it.
	class PartsListRow : public ui::Control {
	  public:
		struct Args {
			UI_COMMON_ARGS
			std::string			  key;
			std::string			  value;
			bool				  selected = false;
			std::function<void()> onPress;
		};

		explicit PartsListRow(const Args& args);

		void setSelected(bool value);

		[[nodiscard]] const char* typeName() const override { return "PartsListRow"; }
		[[nodiscard]] ui::StyleId themeStyle() const override;

	  protected:
		void onMount() override;
		void activate() override;

	  private:
		std::string			   key;
		std::string			   value;
		bool				   selectedAtStart;
		std::function<void()>  onPress;
		ui::Ref<ui::Rectangle> bar;
	};

	class PartsListView : public ui::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
			std::string					   defName;
			std::optional<PartsPick>	   picked; ///< the pick its rows open showing
			std::function<void(PartsPick)> onPress;
		};

		explicit PartsListView(const Args& args);

		/// Shows `pick` as the selected row, or none.
		void showPicked(const std::optional<PartsPick>& pick);

		[[nodiscard]] const char* typeName() const override { return "PartsListView"; }

	  protected:
		void onMount() override;

	  private:
		std::string												 defName;
		std::optional<PartsPick>								 pickedAtStart;
		std::function<void(PartsPick)>							 onPress;
		std::vector<std::pair<PartsPick, ui::Ref<PartsListRow>>> rows;
	};

} // namespace asset_manager
