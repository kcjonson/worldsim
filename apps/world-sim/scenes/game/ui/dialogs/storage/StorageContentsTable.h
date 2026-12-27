#pragma once

// StorageContentsTable - the storage container dialog's Contents tab: StorageContents under its column headings, each
// category with an arrow that closes and opens its rows, or "Empty". A garment's or a tool's row is pressed to open it.
// What comes and goes updates it in place.

#include "GarmentPictures.h"
#include "StorageContents.h"

#include <sitka/Component.h>
#include <sitka/shapes/Rectangle.h>
#include <sitka/shapes/Text.h>

#include <functional>
#include <set>
#include <string>
#include <vector>

namespace world_sim {

	class StorageContentsTable : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
			const StorageContents* contents = nullptr; // outlives it, as `pictures` does
			GarmentPictures*	   pictures = nullptr;
			std::function<void(ecs::EntityID item)> onOpenItem;
		};

		explicit StorageContentsTable(const Args& args)
			: contents(args.contents),
			  pictures(args.pictures),
			  onOpenItem(args.onOpenItem) {}

		// Shows the contents as they are now.
		void show();
		// Opens every category, for a container the dialog has just opened on.
		void openEveryCategory();
		// Scrolls to the first row of `defName`, whose category is open; nothing when there is none.
		void reveal(const std::string& defName);

		// What the rows scroll in, for DialogSize.
		[[nodiscard]] const sitka::Component* scroller() const { return rows.get(); }

		[[nodiscard]] const char* typeName() const override { return "StorageContentsTable"; }

	  protected:
		void onMount() override;

	  private:
		void toggle(assets::ItemCategory category);
		void showHeadings(const std::vector<ContentsColumn>& columns);

		const StorageContents*		   contents;
		GarmentPictures*			   pictures;
		std::function<void(ecs::EntityID item)> onOpenItem;
		std::set<assets::ItemCategory> closed;
		std::vector<std::string>	   headed; // the headings shown

		sitka::Ref<sitka::Component> headings;
		sitka::Ref<sitka::Rectangle> rule;
		sitka::Ref<sitka::Component> rows;
		sitka::Ref<sitka::Text>		 empty;
	};

} // namespace world_sim
