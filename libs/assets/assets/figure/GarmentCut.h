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

	/// `shapes` at one detail level, on a slot's grid. With `meetsOther` the slot's other side is drawn too, so an edge
	/// down the seam between them is none.
	[[nodiscard]] ClothSide cutSide(std::span<const DrawnShape> shapes, GarmentSlot slot, const ClothGrid& grid, float pixelsPerMeter, bool meetsOther);

	/// `garment` with its drawings cut for every detail level of the figure it fits.
	[[nodiscard]] std::shared_ptr<const GarmentDef> cutGarment(const GarmentDef& garment, const FigureDef& figure);

	/// Cuts every garment def that has drawings, once checkFigureReferences has reported on them all.
	void cutGarments(std::unordered_map<std::string, AssetDefinition>& definitions);

} // namespace assets
