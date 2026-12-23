#pragma once

// A figure def, or a garment def on the figure it fits, staged for looking at outside the game: the asset manager's
// figure preview (skeleton-figures.md, section 8, stage 8). What there is to pick is read from the def, so a clip,
// posture, outfit, or hair style a mod adds is there to pick with nothing changed here. A set of picks becomes the key
// the game would build that figure's mesh for (FigureKey.h), with the item its clip needs: a seated clip's seat, a
// pinned clip's surface, a holding clip's crate, each the first such thing the loaded data holds, placed about him as
// the game places it.

#include "world/rendering/FigureKey.h"

#include <assets/AssetDefinition.h>
#include <assets/ItemView.h>
#include <assets/figure/FigureDef.h>
#include <assets/figure/FigureLook.h>
#include <assets/figure/FigurePose.h>
#include <cedar/vector/Types.h>
#include <ecs/components/Body.h>
#include <ecs/figure/BodyRoll.h>

#include <glm/vec2.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace worldview {

	/// The def of the figure `defName` is shown on: itself for a figure def, and the one it fits for a garment def. Null
	/// for any other, and for a garment whose figure is not loaded.
	[[nodiscard]] const assets::AssetDefinition* shownFigure(const std::string& defName);

	/// One entry of a picker: what a pick of it holds, and what it is called.
	struct FigureOption {
		std::string value;
		std::string label;
		bool		operator==(const FigureOption&) const = default;
	};

	[[nodiscard]] std::vector<FigureOption> clipOptions(const assets::FigureDef& figure);
	/// The first is no posture, an empty value.
	[[nodiscard]] std::vector<FigureOption> postureOptions(const assets::FigureDef& figure);
	[[nodiscard]] std::vector<FigureOption> outfitOptions(const assets::FigureDef& figure);
	[[nodiscard]] std::vector<FigureOption> hairOptions(const assets::FigureDef& figure);
	[[nodiscard]] std::vector<FigureOption> beardOptions();

	/// What of a figure is shown.
	struct FigurePicks {
		std::string clip;
		std::string posture; ///< empty for none
		std::string outfit;
		ecs::Body	body{};
		float		turnRadians = 0.0F;
		assets::Viewpoint	   viewpoint = assets::Viewpoint::Front;
		std::optional<uint8_t> level; ///< unset: the finest
		bool		operator==(const FigurePicks&) const = default;
	};

	/// The def's base body standing in its first outfit, facing the viewer and seen from the front. A base skin or hair
	/// colour that is not in the def's palette is the palette's nearest.
	[[nodiscard]] FigurePicks openingPicks(const assets::FigureDef& figure);

	/// `picks` as `figure` can show them: a name it does not have, a level past its last, or a number outside its range
	/// (what a reload or another figure leaves) goes back to what openingPicks has, or to the end of the range.
	[[nodiscard]] FigurePicks settledPicks(const assets::FigureDef& figure, FigurePicks picks);

	/// The ends of what the def rolls for one number of a body.
	struct BodyLimits {
		float				least = 0.0F;
		float				most = 0.0F;
		[[nodiscard]] bool varies() const { return most > least; }
	};
	[[nodiscard]] BodyLimits bodyLimits(const assets::FigureDef& figure, const ecs::BodyField& field);

	/// The body at the most of every range the def rolls from, which no person of it outgrows.
	[[nodiscard]] ecs::Body largestBody(const assets::FigureDef& figure);

	/// How the figure `defName` is shown on looks at `picks`, settled for it: the picked body, in the picked outfit for a
	/// figure def, and in the garment and what it is shown over for a garment def.
	[[nodiscard]] assets::FigureLook shownLook(const std::string& defName, const FigurePicks& picks);

	/// What a clip needs by the figure.
	struct StageItem {
		enum class Use : uint8_t { Seat, Surface, Carried };
		Use							   use = Use::Seat;
		const assets::AssetDefinition* def = nullptr;
	};

	/// The item `clip` is shown with: the first def by name whose <usePose> plays it and has the seat or the surface it
	/// needs, or for a clip whose hands hold, the first furniture that comes packaged. None for a clip that needs none, one
	/// that lies, which is shown on the ground, and when the data has no such item.
	[[nodiscard]] std::optional<StageItem> stageItem(const assets::ClipDef& clip);

	/// A figure's key and where its item is.
	struct FigureStaging {
		FigureKey				 key;
		std::optional<StageItem> item;
		glm::vec2				 itemFromFigure{0.0F}; ///< a seat's or a surface's pivot from the figure's origin
		uint32_t				 itemTurnQuanta = 0;

		/// Items are drawn by the game's view only: seen from the front he holds the pose the item gives him without it.
		[[nodiscard]] bool drawsItem() const { return item.has_value() && key.viewpoint == assets::Viewpoint::Game; }
	};

	/// The staging of `picks`, settled for `figure`, at `phase` of the clip.
	[[nodiscard]] FigureStaging stageFigure(const assets::FigureDef& figure, const FigurePicks& picks, float phase);

	/// A staging as it is drawn.
	struct StagedFigure {
		/// The figure and its item in painting order, in view metres from the middle of the stage: the point that stays
		/// where it is as he turns.
		std::vector<cedar::TessellatedMesh> pieces;
		glm::vec2							figureOrigin{0.0F}; ///< his origin from there, on the screen
		glm::vec2							low{0.0F}; ///< the box of the pieces
		glm::vec2							high{0.0F};
		assets::FigurePose					pose;
		/// The figure's own mesh, its item left out.
		size_t		vertices = 0;
		size_t		triangles = 0;
		size_t		slices = 0;
		int			orderLoops = 0;
		std::string error; ///< why he is not drawn; empty when he is
	};

	/// What the meshes of a clip's steps come to: the most over the clip once every step of it is built, and until then
	/// the shown step's own.
	struct FigureCounts {
		size_t		triangles = 0;
		size_t		vertices = 0;
		size_t		slices = 0;
		int			orderLoops = 0;
		bool		wholeClip = false;
		std::string error; ///< a step's that could not be built, and the counts are then nothing
	};
	/// `shown` is a step that is built.
	[[nodiscard]] FigureCounts figureCounts(std::span<const std::optional<StagedFigure>> steps, size_t shown);

	class FigureStager {
	  public:
		/// Builds what `staging` draws, its person looking as `look` does.
		[[nodiscard]] StagedFigure build(const FigureStaging& staging, const assets::FigureLook& look);

	  private:
		struct KeptView {
			uint32_t		 templateId = 0;
			uint32_t		 turnQuanta = 0;
			uint8_t			 level = 0;
			uint64_t		 generation = 0;
			uint64_t		 usedBuild = 0;
			assets::ItemView view;
		};
		[[nodiscard]] const assets::ItemView& viewOf(uint32_t templateId, uint32_t turnQuanta, float pixelsPerMeter);

		std::vector<KeptView> views; ///< the last build's, so a clip that plays beside a still item builds the item once
		uint64_t			  builds = 0;
	};

	/// Turns enough for a StageBox that holds a figure at any turn.
	inline constexpr int kEveryTurn = 8;

	/// The box that holds `clip` in `posture` (empty for none) played by the largest body of `def`, seen from `viewpoint`,
	/// from the middle of the stage, at `turns` turns round from facing the viewer: one scale for every body. Measured in
	/// the first outfit and the base body's hair, with a margin for the others.
	struct StageBox {
		glm::vec2 low{0.0F};
		glm::vec2 high{0.0F};
	};
	[[nodiscard]] StageBox stageBox(
		const assets::AssetDefinition& def, const std::string& clip, const std::string& posture, assets::Viewpoint viewpoint,
		int turns = kEveryTurn
	);

	/// The skeleton's lines: pairs of joints of a FigurePose, the limbs' mount points joined to the spine.
	[[nodiscard]] std::vector<std::pair<size_t, size_t>> skeletonLines(const assets::SkeletonDef& skeleton);

} // namespace worldview
