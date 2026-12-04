#pragma once

// The detail pane's parts list (rotatable-placed-items.md, section 16): a parts def as its data model holds it
// (assets::partsList), each part with its footprint, its heights, its placements, and what its top and each face
// draws, as key and value rows, every length in metres. A part's row and each placement's row can be picked, which
// the pane marks in its previews, so an author finds the part a face belongs to; a second click clears the pick.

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

	/// The detail pane's key column, and the gap to the value beside it.
	inline constexpr float kPaneKeyWidth = 120.0F;
	inline constexpr float kPaneKeyGap = 12.0F;

	/// What is picked in the parts list: a part, which stands for every placement of it, or one placement.
	struct PartsPick {
		uint32_t				part = 0;  ///< into PartsAsset::parts
		std::optional<uint32_t> placement; ///< into PartsAsset::placements

		bool operator==(const PartsPick&) const = default;
	};

	/// The placements a pick marks; none for no pick, or for one the item no longer has (a reload changed it).
	[[nodiscard]] std::vector<uint32_t> pickedPlacements(const assets::PartsAsset& item, const std::optional<PartsPick>& pick);

	/// A key and its value that can be picked: selected, it takes the list row's active wash and accent bar, as an
	/// asset's row in the tree does.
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
			std::string								   defName;
			std::optional<PartsPick>				   picked;
			std::function<void(std::optional<PartsPick>)> onPick;
		};

		explicit PartsListView(const Args& args);

		[[nodiscard]] const char* typeName() const override { return "PartsListView"; }

	  protected:
		void onMount() override;

	  private:
		void pick(const PartsPick& row);

		std::string											   defName;
		std::optional<PartsPick>							   picked;
		std::function<void(std::optional<PartsPick>)>		   onPick;
		std::vector<std::pair<PartsPick, ui::Ref<PartsListRow>>> rows;
	};

} // namespace asset_manager
