#pragma once

// Lofted parts and the garment layers on them (docs/technical/rendering/skeleton-figures.md, sections 5.4 and 5.5):
// a part is a few cross-sections along a bone, a hard plate a layer standing off it, and along one bone only the
// outermost layer shows, with drawn cloth over it.

#include "assets/figure/FigureBody.h"
#include "assets/figure/FigureDef.h"

#include <cedar/graphics/Color.h>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstddef>
#include <deque>
#include <span>
#include <vector>

namespace assets {

	/// A bone's part in the world: its ends, its axes, and its sections.
	struct LoftSpec {
		glm::vec3					start{0.0F};
		glm::vec3					along{0.0F};  ///< unit, start toward end
		glm::vec3					across{0.0F}; ///< unit, the figure's left made square to `along`
		glm::vec3					front{0.0F};  ///< unit, the part's front
		float						length = 0.0F;
		std::span<const SectionKey> keys;
		float						exponent = 2.0F;
		bool						roundStart = false;
		bool						roundEnd = false;
	};

	/// The part from `start` to `end` with the figure's left `left`, or `alternate` where the bone lies along it. A
	/// trunk part's front is `along x across`; a limb's is `across x along`.
	[[nodiscard]] LoftSpec makeLoftSpec(glm::vec3 start, glm::vec3 end, glm::vec3 left, glm::vec3 alternate, bool trunk);

	struct LoftSection {
		float width = 0.0F;
		float depth = 0.0F;
		float forward = 0.0F;
	};

	/// The keys at `at`, by a Catmull-Rom spline with one-sided end tangents. `keys` has at least two.
	[[nodiscard]] LoftSection sectionAt(std::span<const SectionKey> keys, float at);

	/// A later layer clears the ones under it by this much, in metres.
	inline constexpr float kLayerClearance = 0.005F;

	/// How finely one detail level cuts a part (FigureTessellation).
	struct LoftDetail {
		int roundEndRings = 2;
		int midStations = 1;
	};

	/// A layer's stand-off along its stretch: `start` at `from` to `end` at `to`.
	struct StandOff {
		float from = 0.0F;
		float to = 1.0F;
		float start = 0.0F;
		float end = 0.0F;

		[[nodiscard]] float at(float fraction) const;
	};

	struct LoftGeometry {
		std::vector<std::vector<glm::vec3>> rings; ///< in order along the bone, the rings of a rounded end included
		std::vector<glm::vec3>				centres;
	};

	/// Where a ring's points are round its section, in shares of its half-sizes: `ringPoints` of them, worked out once
	/// for each exponent.
	class RingShares {
	  public:
		explicit RingShares(int newRingPoints)
			: ringPoints(newRingPoints) {}

		[[nodiscard]] std::span<const glm::vec2> of(float exponent);

	  private:
		struct Entry {
			float				   exponent = 0.0F;
			std::vector<glm::vec2> shares;
		};
		int				  ringPoints;
		std::deque<Entry> entries;
	};

	/// The rings of `spec` between two fractions of its bone, its sections grown by `standOff`.
	[[nodiscard]] LoftGeometry
	loftGeometry(const LoftSpec& spec, float from, float to, const StandOff& standOff, const LoftDetail& detail, RingShares& shares);

	struct SurfacePoint {
		glm::vec3 point{0.0F};
		glm::vec3 normal{0.0F};
	};

	/// The point on the part's surface at a fraction along it and a bearing round it (degrees, 0 its front, positive
	/// toward the figure's left), lifted off it by `lift`.
	[[nodiscard]] SurfacePoint surfaceAt(const LoftSpec& spec, const StandOff& standOff, float fraction, float bearingDegrees, float lift);

	/// A garment as one figure wears it: its def and its colours, main the colour of what it is made of.
	struct FigureWorn {
		const GarmentDef*		  garment = nullptr;
		std::vector<cedar::Color> colors;
	};

	/// `garment` made of something of the colour `main`.
	[[nodiscard]] FigureWorn wornGarment(const GarmentDef& garment, cedar::Color main);

	/// One layer on a bone's part: the bare body (no garment), or a garment's plate.
	struct PartLayer {
		StandOff		  standOff;
		cedar::Color	  color;
		const FigureWorn* worn = nullptr;
	};

	/// Marks on what a bone's part wears (GarmentShellDef), standing off all of it.
	struct PartShell {
		StandOff			   standOff;
		const FigureWorn*	   worn = nullptr;
		const GarmentShellDef* def = nullptr;
	};

	/// Drawn cloth on a bone's part: a slot's, or the part of it on one of the slot's two bones.
	struct ClothLayer {
		const GarmentSlotDef* slot = nullptr;
		const FigureWorn*	  worn = nullptr;
		size_t				  bone = 0;			 ///< of the slot's (SlotBones)
		float				  looseStart = 0.0F; ///< as it is worn, clear of what is under it
		float				  looseEnd = 0.0F;
		StandOff			  standOff; ///< the same between the ends of the drawing, by the bone's fractions
		CoveredCells		  covered;	///< what the layers over it hide
	};

	/// A stretch of a bone and the layer that shows on it.
	struct PartStretch {
		size_t layer = 0;
		float  from = 0.0F;
		float  to = 1.0F;
	};

	/// What one part wears: each side of a limb has its own.
	struct DressedPart {
		std::vector<PartLayer>	 layers; ///< the bare body first; where two are on one stretch, the later shows
		std::vector<PartStretch> stretches; ///< in order along the bone, without the skin that cloth hides
		std::vector<ClothLayer>	 cloth;		///< innermost first; all of it is painted, over the stretches
		/// The torso's: the cloth that hangs from it round the legs (`legs`), innermost first. Its stand-off runs from
		/// its top to its hem.
		std::vector<ClothLayer>	 hanging;
		/// Shells, each standing off whatever the bone wears along its stretch: their marks are drawn over the part. One
		/// that a garment over it covers isn't among these.
		std::vector<PartShell> shells;

		/// The largest stand-off any layer or cloth has between two fractions of the bone; 0 on the bare body.
		[[nodiscard]] float wornBetween(float from, float to) const;

		/// Whether a garment that lies over `inner` has a plate, or cloth drawn front and back, on all of the bone from
		/// `from` to `to`.
		[[nodiscard]] bool coveredOver(const GarmentDef& inner, float from, float to) const;
	};

	/// The fraction along the torso its root joint, the hips, is at.
	[[nodiscard]] float hipsOnTorso(const SkeletonDef& skeleton, const FigureBody& body);

	/// Every part's layers and visible stretches (SkeletonDef's part numbers) under `outfit` (innermost garment first),
	/// with the plates a level of `pixelsPerMeter` draws, but for the garments put by during `clip`
	/// (GarmentDef::wornDuring).
	[[nodiscard]] std::vector<DressedPart>
	dressFigure(const FigureDef& figure, const FigureBody& body, std::span<const FigureWorn> outfit, float pixelsPerMeter, const ClipDef& clip);

} // namespace assets
