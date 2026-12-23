#pragma once

// InfoSlot - Generic slot types for EntityInfoView
//
// Building blocks for entity information display. Adapters convert domain data
// (stations, storage, construction, world entities) into slot lists; colonists
// get the richer ColonistPanelData that drives the tabbed layout.

#include <ecs/EntityID.h>

#include <functional>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace world_sim {

	/// Text with label: "Task: Going to eat"; with no label, the text alone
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

	/// Union of all slot types - adapters return vectors of these
	using InfoSlot = std::variant<TextSlot, ProgressBarSlot, TextListSlot, ActionButtonSlot, ChoiceSlot>;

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

		// Generic entities: slots rendered top-to-bottom
		std::vector<InfoSlot> slots;

		// Colonist selection: tabbed layout data (slots unused)
		std::optional<ColonistPanelData> colonist;
	};

} // namespace world_sim
