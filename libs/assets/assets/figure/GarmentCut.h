#pragma once

// A garment's drawings cut up once, when it loads (docs/technical/rendering/garment-slots.md, section 3): each shape
// a detail level draws, as convex pieces that each lie in one cell of its slot's grid.

#include "assets/figure/FigureDef.h"

#include <glm/vec2.hpp>

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace assets {

	struct AssetDefinition;
	struct ValidationReport;

	/// The least <tessellation clothCurve>, and what a drawing is read at to check it: a coarser level holds less.
	inline constexpr float kFinestClothCurve = 0.5F;

	/// One flat paint of a drawing: a shape's fill, or its stroke.
	struct DrawnShape {
		std::vector<glm::vec2> triangles; ///< three corners each, in template units
		ClothColor			   color;
		float				   minPixelsPerMeter = 0.0F; ///< its data-lod
		bool				   stroke = false;
	};

	struct SlotDrawingArgs {
		std::string_view				 svg;
		std::string_view				 file; ///< what a problem calls it
		GarmentSlot						 slot = GarmentSlot::Body;
		std::span<const GarmentColorDef> colors;
		float							 curveTolerance = kFinestClothCurve;
	};

	/// The shapes of a slot's drawing, in painting order. What is wrong with it goes in `issues`, each naming the file.
	[[nodiscard]] std::vector<DrawnShape> readSlotDrawing(const SlotDrawingArgs& args, std::vector<std::string>& issues);

	/// `shapes` at one detail level, on a slot's grid. A shape's edge down the seam is none of the cloth's where
	/// `otherSide`, the slot's other drawing, goes on from it.
	[[nodiscard]] ClothSide
	cutSide(std::span<const DrawnShape> shapes, std::span<const DrawnShape> otherSide, GarmentSlot slot, const ClothGrid& grid, float pixelsPerMeter);

	/// The corners of a side's pieces, and four for each point of its lines: about what drawing it costs.
	[[nodiscard]] size_t cornersOf(const ClothSide& side);

	/// Whether a cut goes all the way round from its template's top to `hem`, the lowest it is drawn, with no gap.
	[[nodiscard]] bool closedRound(const ClothCut& cut, float hem);

	/// The most corners a drawing is cut into at one level, by cornersOf. A figure is one mesh of 65,535 vertices or isn't
	/// drawn: in three layers from neck to foot and a hat, with every drawing nearly this fine, it takes at most about 65,000
	/// of them. A second hat, or a fourth layer, as fine may not fit.
	inline constexpr size_t kMostClothCorners = 1400;

	/// What is wrong with a drawing once it is cut.
	struct DrawingIssue {
		std::string file; ///< its name
		std::string message;
	};

	/// `garment` with its drawings cut for every detail level of the figure it fits. A slot with a drawing past
	/// its most corners is left without cloth, and said in `issues`.
	[[nodiscard]] std::shared_ptr<const GarmentDef> cutGarment(const GarmentDef& garment, const FigureDef& figure, std::vector<DrawingIssue>& issues);

	/// Cuts every garment def that has drawings, once checkFigureReferences has reported on them all.
	void cutGarments(std::unordered_map<std::string, AssetDefinition>& definitions, ValidationReport& report);

} // namespace assets
