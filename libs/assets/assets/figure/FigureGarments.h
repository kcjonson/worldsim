#pragma once

// Which garments can be worn together and which lies over which, and what an outfit puts on a posed figure beyond the
// layers on its bones (docs/technical/rendering/skeleton-figures.md, sections 4.7, 4.8, and 5.5): a hang over both
// legs, a cap on a joint, a pack on the back, a helmet's cover on the head, and the marks drawn on any of them. Each
// is sized from the body and from what is worn under it, so it fits any body over any garments.

#include "assets/ViewProjection.h"
#include "assets/figure/FigureBody.h"
#include "assets/figure/FigureDef.h"
#include "assets/figure/FigureHead.h"
#include "assets/figure/FigureLoft.h"
#include "assets/figure/FigureOrder.h"
#include "assets/figure/FigurePose.h"
#include "assets/figure/GarmentSlots.h"

#include <cedar/graphics/Color.h>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace assets {

	/// What two garments both fill, so they can't be worn together: a slot's name, or "the back". Nothing when they don't
	/// clash.
	[[nodiscard]] std::optional<std::string_view> clashingPlace(const GarmentDef& first, const GarmentDef& second);

	/// Whether `inner` lies inside `outer` where both are on a bone: by the first slot each is worn in, one worn only on
	/// the back being outside them all. Of two garments that don't clash, one always lies inside the other.
	[[nodiscard]] bool wornInside(const GarmentDef& inner, const GarmentDef& outer);

	/// Puts `garment` among `worn`, garments that don't clash, innermost first, and keeps them so: returns what it
	/// clashed with, which is off. `defOf` gives a garment's def; one with none (its def is gone since) clashes with
	/// nothing.
	template <typename Garment, typename DefOf>
	std::vector<Garment> putOn(std::vector<Garment>& worn, Garment garment, const DefOf& defOf) {
		const GarmentDef* def = defOf(garment);
		const auto		  staysOn = [&](const Garment& other) {
			   const GarmentDef* otherDef = defOf(other);
			   return def == nullptr || otherDef == nullptr || !clashingPlace(*def, *otherDef).has_value();
		};
		const auto			 off = std::stable_partition(worn.begin(), worn.end(), staysOn);
		std::vector<Garment> cameOff(std::make_move_iterator(off), std::make_move_iterator(worn.end()));
		worn.erase(off, worn.end());
		const auto over = std::ranges::find_if(worn, [&](const Garment& other) {
			const GarmentDef* otherDef = defOf(other);
			return def != nullptr && otherDef != nullptr && wornInside(*def, *otherDef);
		});
		worn.insert(over, std::move(garment));
		return cameOff;
	}

	std::vector<FigureWorn> putOn(std::vector<FigureWorn>& worn, FigureWorn garment);

	/// A hang as one figure wears it at one pose: a loft from just above the root joint to the middle of the limbs it
	/// covers at its hem, wide enough at its middle and its hem to hold both, and any hang under it. It is a measured one
	/// (`def`) or a drawn one (`cloth`).
	struct FigureHang {
		glm::vec3				start{0.0F};
		glm::vec3				end{0.0F};
		std::vector<SectionKey> keys; ///< the top, the middle, the hem; the stand-off is in them
		cedar::Color			color;
		const FigureWorn*		worn = nullptr;
		const GarmentHangDef*	def = nullptr;
		const ClothLayer*		cloth = nullptr;	///< of the torso's DressedPart::hanging
		std::array<float, 3>	marks{};			///< a drawn one's: the template's y at each ring
		float					hem = 0.0F;			///< how far down it hangs, in lengths of the limb's first bone
		size_t					limb = 0;			///< the limb it hangs over, both sides
		bool					coversSecond = false; ///< its hem is past the limb's first bone
		/// Over a seated lap, the height it falls to from the knees.
		std::optional<float> fallsTo;
		std::vector<OrderProxy> proxies;
	};

	/// The loft a hang is, on the torso's `exponent`. Its keys are the hang's own, which has to outlive it.
	[[nodiscard]] LoftSpec loftOf(const FigureHang& hang, const FigurePose& pose, float exponent);

	/// What a drawn hang's cloth lies on, `loft` its loftOf. It comes off `torso` at the hips; null for one over a seated lap,
	/// whose top ring stands upright before the trunk, whose own lies flat.
	[[nodiscard]] HangSurface surfaceOf(const FigureHang& hang, const LoftSpec& loft, const LoftSpec* torso, const FigureDef& figure, const FigureBody& body);

	/// How far down the template of `legs` the bottom of `body` is on a hang.
	[[nodiscard]] float bodyFootOn(const FigureHang& hang, const FigureDef& figure, const FigureBody& body);

	/// A cap on one side's joint. One that a garment over it covers is under that, and isn't among these.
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
		std::vector<FigureHang> hangs; ///< innermost first
		std::vector<FigureCap>	caps;
		std::vector<FigurePack> packs;
	};

	struct GarmentArgs {
		const FigureDef&			figure;
		const FigureBody&			body;
		std::span<const FigureWorn> outfit;
		std::span<const DressedPart> dressed; ///< dressFigure's, by part, for the same outfit and level
		const FigurePose&			 pose;
		std::span<const FigurePartSpan> spans; ///< figurePartSpans's
		float						 pixelsPerMeter = 0.0F;
		const ClipDef&				 clip; ///< seated, a hang past the knees lies over the lap and falls from them
		float						 steepCheats = 1.0F; ///< ViewProjection's
	};

	/// The hangs, caps, and packs of an outfit on a posed figure, with those a level of `pixelsPerMeter` draws. A
	/// garment put by during the clip (GarmentDef::wornDuring) gives none.
	[[nodiscard]] FigureGarments wearGarments(const GarmentArgs& args);

	/// The helmet an outfit puts on the head, the outermost when it has more than one; none for an outfit with none
	/// worn during `clip`, and at a level its cover is not drawn at.
	[[nodiscard]] std::optional<HeadHelmet>
	helmetOf(const FigureDef& figure, std::span<const FigureWorn> outfit, float pixelsPerMeter, const ClipDef& clip);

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
