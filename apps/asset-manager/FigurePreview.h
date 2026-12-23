#pragma once

// FigurePreview - a skeleton figure def in the detail pane, or a garment def on the figure it fits, over what he
// wears under it (docs/technical/rendering/skeleton-figures.md, section 8, stage 8). Left, the figure at a turn,
// playing a clip under a posture with the item the clip needs, and his skeleton's true and drawn joints over him when
// switched on. Right, what he wears (for a figure def), his hair, a slider for each number a body is rolled from over
// the range the def rolls it in, and the counts of his mesh. Every picker lists what the loaded data holds. He is
// seen from the front or in the game's view, through the game's own figure pipeline (worldview::FigureStage), at one
// scale for every body and turn, and a mesh is built only for a pose not shown since the last pick.

#include <assets/figure/FigureLook.h>
#include <sitka/Component.h>
#include <sitka/components/Select.h>
#include <sitka/components/Slider.h>
#include <sitka/shapes/Text.h>
#include <world/rendering/FigureStage.h>
#include <world/rendering/ItemViewDrawing.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace asset_manager {

	/// What the preview shows, held by the pane so a reload or another selection keeps it.
	struct FigurePreviewState {
		std::optional<worldview::FigurePicks> picks; ///< unset: the def's own
		bool								  playing = true;
		bool								  trueJoints = false;
		bool								  drawnJoints = false;
	};

	/// The figure himself, drawn in its box.
	class FigureStageView : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
			std::string			  defName;
			FigurePreviewState	  state; ///< its picks are set, and settled for the def
			std::function<void()> onCounted; ///< counts() changed
		};

		explicit FigureStageView(const Args& args);

		void show(const FigurePreviewState& state);

		/// Of the clip at the picks. Only once onCounted was called.
		[[nodiscard]] worldview::FigureCounts counts() const { return worldview::figureCounts(steps, step); }

		[[nodiscard]] const char* typeName() const override { return "FigureStageView"; }

	  protected:
		void onMount() override;
		void update(float dt) override;
		void render() override;

	  private:
		void drawJoints(const worldview::StagedFigure& shown, const worldview::ItemScreenFrame& frame, bool honest);

		std::string			  defName;
		FigurePreviewState	  state;
		std::function<void()> onCounted;

		worldview::FigureStager									stager;
		std::optional<assets::FigureLook>						look; ///< the picked body in the picked outfit
		std::vector<std::optional<worldview::StagedFigure>>		steps; ///< the clip's steps at the picks, as they are reached
		size_t													step = 0;
		float													phase = 0.0F;
		std::optional<worldview::StageBox>						box; ///< the clip's
		std::vector<std::pair<size_t, size_t>>					bones;
	};

	class FigurePreview : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
			std::string								   defName;
			FigurePreviewState						   state;
			float									   factsWidth = 0.0F;
			std::function<void(const FigurePreviewState&)> onChange;
		};

		explicit FigurePreview(const Args& args);

		/// The right column, for what the pane adds under the figure's own facts.
		[[nodiscard]] sitka::Ref<sitka::Component> factsColumn() const { return facts; }

		[[nodiscard]] const char* typeName() const override { return "FigurePreview"; }

	  protected:
		void onMount() override;

	  private:
		void buildStage(sitka::Ref<sitka::Component> column);
		void buildFacts(sitka::Ref<sitka::Component> column);
		void changed();
		void showCounts();

		struct BodyRow {
			sitka::Ref<sitka::Slider> slider; ///< none for a number the def rolls one value of
			sitka::Ref<sitka::Text>	  value;
		};

		std::string									   defName;
		FigurePreviewState							   state;
		float										   factsWidth;
		std::function<void(const FigurePreviewState&)> onChange;

		sitka::Ref<sitka::Component> facts;
		sitka::Ref<FigureStageView>	 stage;
		sitka::Ref<sitka::Select>	 posture;
		sitka::Ref<sitka::Text>		 turnValue;
		std::vector<BodyRow>		 bodyRows; ///< by ecs::kBodyFields
		sitka::Ref<sitka::Text>		 item;
		sitka::Ref<sitka::Text>		 pace;
		sitka::Ref<sitka::Text>		 level;
		sitka::Ref<sitka::Text>		 triangles;
		sitka::Ref<sitka::Text>		 vertices;
		sitka::Ref<sitka::Text>		 slices;
		sitka::Ref<sitka::Text>		 orderLoops;
	};

} // namespace asset_manager
