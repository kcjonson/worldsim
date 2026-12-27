#pragma once

// InfoSlot - Generic slot types for EntityInfoView
//
// Building blocks for entity information display. Adapters convert domain data
// (stations, storage, construction, world entities) into slot lists; colonists
// get the richer ColonistPanelData that drives the tabbed layout.

#include <assets/AssetDefinition.h>
#include <ecs/EntityID.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace world_sim {

	/// Text with label: "Task: Eating"; with no label, the text alone
	struct TextSlot {
		std::string label;
		std::string value;
	};

	/// Progress bar with label and 0-100 value: "Hunger: [====    ]"
	struct ProgressBarSlot {
		std::string label;
		float		value; // 0.0 to 100.0
	};

	/// List of text items with header: "Work Orders:" followed by bullet points
	struct TextListSlot {
		std::string				 header;
		std::vector<std::string> items;
	};

	/// Action button for entity actions: [Place], [Demolish], [Open Crafting Menu]
	struct ActionButtonSlot {
		std::string			  role; // what pressing it does ("demolish_building"), the button's id in the tree; unique in a panel
		std::string			  label;
		std::function<void()> onClick;
	};

	/// One of several values the player picks from: "Owner: [Ana v]"
	struct ChoiceSlot {
		struct Option {
			std::string label;
			std::string value;
			bool		operator==(const Option&) const = default;
		};
		std::string								label;
		std::vector<Option>						options;
		std::string								value; // the chosen option's
		std::function<void(const std::string&)> onChoose;
	};

	/// One of a few values, each shown and picked with one click
	struct RadioSlot {
		std::string				 role; // what is chosen ("door_setting"), in the group's id in the tree; unique in a panel
		std::vector<std::string> options;
		int						 selected = 0;
		std::function<void(int)> onChoose;
	};

	/// How many of a storage container's slots are in use
	struct StorageFullness {
		std::uint32_t usedSlots = 0;
		std::uint32_t slots = 0;
		bool		  operator==(const StorageFullness&) const = default;
	};

	/// A placed storage container: how full it is, what is in it, and what it is short of
	struct StorageSlot {
		struct Held {
			std::string	  defName;
			std::string	  label;
			std::uint32_t count = 0;
			bool		  operator==(const Held&) const = default;
		};
		/// An item, or a category as a whole, short of its minimum
		struct Wanted {
			std::string			 defName;									 // empty for a category
			assets::ItemCategory category = assets::ItemCategory::None; // None for an item
			std::string			 label;
			std::uint32_t		 held = 0; // how many count toward the minimum
			std::uint32_t		 minimum = 0;
			std::uint32_t		 onTheWay = 0;
			bool				 operator==(const Wanted&) const = default;
		};
		using OpenItemCallback = std::function<void(const std::string& defName)>;

		StorageFullness		fullness;
		std::vector<Held>	current;	// one a kind, the largest count first, then by name
		std::vector<Wanted> callingFor; // by name; none for a container somebody owns
		OpenItemCallback	onOpenItem; // a press on an item in `current`

		// Whether both show the same, whatever a press does.
		bool operator==(const StorageSlot& other) const {
			return fullness == other.fullness && current == other.current && callingFor == other.callingFor;
		}
	};

	/// Union of all slot types - adapters return vectors of these
	using InfoSlot = std::variant<TextSlot, ProgressBarSlot, TextListSlot, ActionButtonSlot, ChoiceSlot, RadioSlot, StorageSlot>;

	/// Colonist data for the tabbed panel: header (name/mood/task) + Needs/Bio/Gear
	/// tabs + the Draft/Go-to action row. Produced by adaptColonistStatus.
	struct ColonistPanelData {
		ecs::EntityID id{0};
		std::string	  name;
		float		  moodValue{0.0F};	   // 0-100
		std::string	  moodLabel;		   // band name from the mood config, e.g. "Content"
		std::string	  moodCause;		   // what pulls mood down most, e.g. "Hunger"; empty when nothing does
		std::string	  currentTask;		   // header task meter label ("Idle" when none)
		float		  taskProgress{-1.0F}; // 0..1 while an action runs, <0 otherwise
		bool		  controlled{false};   // direct player control (drives Draft/Release)
		std::string	  age{"--"};		   // placeholder until an age system exists

		std::vector<ProgressBarSlot> needs;

		// Gear (from ecs::Inventory)
		std::string				 hands;	   // "(empty)" | "L: X  R: Y" | "Axe x2 (both hands)"
		std::vector<std::string> belt;	   // filled belt slots
		std::vector<std::string> backpack; // "Item xN" lines
		float					 carriedKg{0.0F};
		float					 capacityKg{0.0F};
	};

	/// Complete panel content description produced by adapters
	struct PanelContent {
		std::string title;
		std::string subtitle; // dim line under the title (world entities: resource status)
		std::function<void()> onBack; // the arrow over the title, which goes back to what this was opened from; none: no arrow

		// Generic entities: slots rendered top-to-bottom
		std::vector<InfoSlot> slots;

		// Colonist selection: tabbed layout data (slots unused)
		std::optional<ColonistPanelData> colonist;
	};

} // namespace world_sim
