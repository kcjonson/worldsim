#pragma once

// What an outfit puts on a posed figure beyond the layers on its bones (docs/technical/rendering/skeleton-figures.md,
// sections 4.7 and 5.5): a hang over both legs, a cap on a joint, a pack on the back, a helmet's cover on the head,
// and the marks drawn on any of them. Each is sized from the body and from what is worn under it, so it fits any
// body in any order of the outfit.

#include "assets/ViewProjection.h"
#include "assets/figure/FigureBody.h"
#include "assets/figure/FigureDef.h"
#include "assets/figure/FigureHead.h"
#include "assets/figure/FigureLoft.h"
#include "assets/figure/FigureOrder.h"
#include "assets/figure/FigurePose.h"

#include <cedar/graphics/Color.h>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace assets {

	/// A hang as one figure wears it at one pose: a loft from just above the root joint to the middle of the limbs it
	/// covers at its hem, wide enough at its middle and its hem to hold both.
	struct FigureHang {
		glm::vec3				start{0.0F};
		glm::vec3				end{0.0F};
		std::vector<SectionKey> keys; ///< the top, the middle, the hem; the stand-off is in them
		cedar::Color			color;
		const FigureWorn*		worn = nullptr;
		const GarmentHangDef*	def = nullptr;
		size_t					limb = 0;			///< the limb it hangs over, both sides
		bool					coversSecond = false; ///< its hem is past the limb's first bone
		std::vector<OrderProxy> proxies;
	};

	/// A cap on one side's joint.
	struct FigureCap {
		Ellipsoid	 volume;
		cedar::Color color;
		size_t		 part = 0; ///< the part (figurePartSpans) it is drawn after
	};

	/// A pack on the trunk: a loft along the spine's part, behind everything worn there.
	struct FigurePack {
		float					from = 0.0F;
		float					to = 1.0F;
		std::vector<SectionKey> keys;
		cedar::Color			color;
		cedar::Color			capColor;			///< its far end
		float					squareness = 2.0F;	///< GarmentPackDef's
		std::vector<GarmentDecalDef> trim;			///< the ring round it and the line down its back
		std::vector<OrderProxy> proxies;
	};

	struct FigureGarments {
		std::vector<FigureHang> hangs;
		std::vector<FigureCap>	caps;
		std::vector<FigurePack> packs;
	};

	struct GarmentArgs {
		const FigureDef&			figure;
		const FigureBody&			body;
		std::span<const FigureWorn> outfit;
		std::span<const DressedBone> dressed; ///< dressFigure's, for the same outfit and level
		const FigurePose&			 pose;
		std::span<const FigurePartSpan> spans; ///< figurePartSpans's
		float						 pixelsPerMeter = 0.0F;
		bool						 resting = false; ///< lying or seated
		bool						 seated = false; ///< a hang past the knees lies over the lap and falls from them
		float						 steepCheats = 1.0F; ///< ViewProjection's
	};

	/// The hangs, caps, and packs of an outfit on a posed figure, with those a level of `pixelsPerMeter` draws. A
	/// garment that is put by to rest (GarmentDef::wornResting) gives none to a figure lying or seated.
	[[nodiscard]] FigureGarments wearGarments(const GarmentArgs& args);

	/// The helmet an outfit puts on the head, the outermost when it has more than one; none for an outfit with none
	/// and at a level its cover is not drawn at.
	[[nodiscard]] std::optional<HeadHelmet> helmetOf(const FigureDef& figure, std::span<const FigureWorn> outfit, float pixelsPerMeter);

	/// One mark as it is drawn: a filled shape, or a stroke.
	struct DecalShape {
		std::vector<glm::vec2> points; ///< view metres
		cedar::Color		   color;
		bool				   fill = false;
		bool				   rim = false;		///< a fill outlined
		float				   width = 0.0F;	///< a stroke's, metres
	};

	struct DecalArgs {
		const LoftSpec&					   spec;
		const StandOff&					   standOff; ///< of the layer they lie on
		std::span<const GarmentDecalDef>   decals;
		std::span<const cedar::Color>	   colors; ///< the garment's, as worn
		cedar::Color					   skin;
		float							   from = 0.0F; ///< the stretch of the bone they may show on
		float							   to = 1.0F;
		float							   pixelsPerMeter = 0.0F;
		const ViewProjection&			   view;
	};

	/// The marks of a layer as the viewer sees them: a line and a ring cut into the runs on the side of the part that
	/// faces the viewer, a patch whole when most of its points do and left out otherwise.
	[[nodiscard]] std::vector<DecalShape> placeDecals(const DecalArgs& args);

} // namespace assets
