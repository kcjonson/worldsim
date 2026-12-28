#pragma once

// DrawingKeyGuide - the key guide (building-construction D15): while a drawing tool is on and Show
// key guide is, a small panel above the construction strip with the tool's keys, a legend line for
// each helper that is on, its glyph drawn as the preview draws that mark, and a foot line.
// Collapsed, a "Keys ?" chip, which opens it. It takes the pointer only inside its own box, and the
// HUD gives it no keyboard focus.

#include "UserSettings.h"
#include "scenes/game/world/construction/DrawingFeedback.h"

#include <sitka/input/InputTypes.h>
#include <sitka/Component.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace world_sim {

	enum class AreaUse;
	enum class ToolKind;

	/// A run of a key row's keys: a key chip, or the words beside one.
	struct KeyGuidePart {
		std::string text;
		bool		chip = false;

		bool operator==(const KeyGuidePart&) const = default;
	};

	/// A key row: its keys, then what they do.
	struct KeyGuideKeyRow {
		std::vector<KeyGuidePart> keys;
		std::string				  action;

		bool operator==(const KeyGuideKeyRow&) const = default;
	};

	/// A legend row: a helper's mark, then what it means.
	struct KeyGuideLegendRow {
		LegendGlyph glyph;
		std::string text;

		bool operator==(const KeyGuideLegendRow&) const = default;
	};

	struct KeyGuideContent {
		std::vector<KeyGuideKeyRow>	   keyRows;
		std::vector<KeyGuideLegendRow> legendRows;
		std::vector<KeyGuidePart>	   foot;
	};

	/// What the key guide lists for `tool` under `settings`: the design spec's key rows for the tool, and for an area
	/// tool what it draws (`use`), then a legend row for each helper that is on (the Freeform, wall, and Modify
	/// tools only), then the foot line.
	[[nodiscard]] KeyGuideContent keyGuideContent(ToolKind tool, AreaUse use, const DrawingSettings& settings);

	/// What the key guide lists while an item that turns is being placed (rotatable-placed-items 14.4): its key
	/// rows, no legend, and the foot line.
	[[nodiscard]] KeyGuideContent placingKeyGuideContent();

	/// Whether `event` collapses or opens the key guide: the `?` character, whatever keys typed it,
	/// or a press of H that is not a repeat.
	[[nodiscard]] bool togglesKeyGuide(const sitka::InputEvent& event);

	/// Whether the game takes an event as the key guide's toggle. It is fed every event the ui left, so
	/// it knows whether the last key-down was a repeat: the `?` character carries no repeat flag, and a
	/// held `?` would otherwise flip the guide at the key-repeat rate.
	class KeyGuideToggle {
	  public:
		struct State {
			bool toolActive = false;
			bool modalDialogOpen = false;
			bool showKeyGuide = false;
		};

		/// True when `event` toggles the key guide: `togglesKeyGuide`, while a drawing tool is active,
		/// no modal dialog is open and the setting shows the guide, and not typed by a held key.
		[[nodiscard]] bool takes(const sitka::InputEvent& event, const State& state);

	  private:
		bool lastKeyDownRepeated = false;
	};

	class DrawingKeyGuide : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
			std::function<void()> onOpen; // a click on the chip
		};

		explicit DrawingKeyGuide(const Args& args);

		/// Shown while `tool` is on (drawing for `use`), or an item that turns is being placed (`placing`), and `settings`
		/// shows the key guide: the panel, or the chip while `collapsed`. The rows are built again only when one of them
		/// changes.
		void show(std::optional<ToolKind> tool, AreaUse use, bool placing, const DrawingSettings& settings, bool collapsed);

		[[nodiscard]] const char* typeName() const override { return "DrawingKeyGuide"; }

	  protected:
		void onMount() override;

	  private:
		void build();

		struct Shown {
			std::optional<ToolKind> tool;
			AreaUse					use{};
			bool					placing = false;
			DrawingSettings			settings;
			bool					collapsed = false;

			bool operator==(const Shown&) const = default;
		};

		std::function<void()>  onOpen;
		std::optional<Shown>   shown;
		sitka::Ref<sitka::Component> panel;
		sitka::Ref<sitka::Component> chip;
	};

} // namespace world_sim
