#pragma once

// Tree rows for the asset manager's left panel, as salal's ui controls: an asset row (its thumbnail
// and definition name), selected with ListRow's accent bar, and a category header with a chevron that
// collapses and expands its rows.

#include "AssetThumbnail.h"

#include <sitka/components/Control.h>
#include <sitka/shapes/Icon.h>

#include <functional>
#include <string>

namespace asset_manager {

	class AssetRow : public sitka::Control {
	  public:
		struct Args {
			UI_COMMON_ARGS
			std::string								defName;
			bool									selected = false;
			std::function<void(const std::string&)> onSelect;
			cedar::CoordinateSystem*				coordinateSystem = nullptr; // the app's, for the thumbnail's detail
		};

		explicit AssetRow(const Args& args);

		void setSelected(bool value);

		[[nodiscard]] const char* typeName() const override { return "AssetRow"; }
		[[nodiscard]] sitka::StyleId themeStyle() const override;

	  protected:
		void onMount() override;
		void activate() override;

	  private:
		std::string								defName;
		bool									selectedAtStart;
		std::function<void(const std::string&)> onSelect;
		cedar::CoordinateSystem*				coordinateSystem;
		sitka::Ref<sitka::Rectangle>					bar;
	};

	class GroupHeaderRow : public sitka::Control {
	  public:
		struct Args {
			UI_COMMON_ARGS
			std::string			  label;
			bool				  expanded = true;
			std::function<void()> onToggle;
		};

		explicit GroupHeaderRow(const Args& args);

		[[nodiscard]] const char* typeName() const override { return "GroupHeaderRow"; }
		[[nodiscard]] sitka::StyleId themeStyle() const override;

	  protected:
		void onMount() override;
		void activate() override;

	  private:
		std::string			  label;
		bool				  expanded;
		std::function<void()> onToggle;
	};

} // namespace asset_manager
