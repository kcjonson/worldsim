#pragma once

// What GarmentPicture.cpp puts a garment's picture together from.

#include "assets/ConvexFill.h"
#include "assets/ViewConfig.h"
#include "assets/ViewProjection.h"
#include "assets/figure/FigureGarments.h"
#include "assets/figure/FigureLoft.h"
#include "assets/figure/FigurePose.h"
#include "assets/figure/FigureRings.h"

#include <cedar/graphics/Color.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace assets {

	/// In painting order.
	enum class PictureLayer : uint8_t { Leg, Skirt, Trunk, Arm, Hand, Foot, Head, Over };

	/// One piece of a garment in its picture. Every piece's rims are painted first, then the inside of every piece, then the
	/// pieces by layer: a sleeve runs on into a shirt with no line across it, and what shows in a collar is the back's inside.
	struct PicturePiece {
		PictureLayer	  layer = PictureLayer::Trunk;
		size_t			  side = kLeftSide;
		std::vector<Ring> rims;
		TriangleWork	  inside;
		TriangleWork	  outside;
	};

	/// The nobody a garment is on.
	struct PictureStand {
		const FigureDef&				figure; ///< cut for the picture's one level
		const FigureBody&				body;
		const FigureWorn&				worn;
		const FigurePose&				pose;
		std::span<const FigurePartSpan> spans;
		std::span<const LoftSpec>		specs; ///< by part, with every key a bone has
		std::span<const DressedPart>	dressed;
		const FigureGarments&			garments;
		const ClipDef&					clip;
		ViewProjection					projection;
		const ViewConfig&				view;
		float							pixelsPerMeter = 0.0F;
		float							rimWidth = 0.0F;
		float							hollow = 0.0F; ///< metres: an edge this far off on average is not seen to be
		RingShares&						ringShares;
		float							insideShade = 1.0F; ///< the inside of a back, of its colour

		[[nodiscard]] LoftDetail loftDetail() const {
			return {
				.roundEndRings = figure.tessellation.roundEndRings.front(),
				.midStations = figure.tessellation.midStations.front(),
			};
		}
	};

	/// Joins a convex ring to one it is beside, when what that takes in between them is no deeper than `hollow` on average,
	/// and leaves out the corners that are nearer than that to the line past them. False when it is deeper.
	[[nodiscard]] bool joinRing(std::vector<glm::vec2>& ring, std::span<const glm::vec2> next, float hollow);

	/// Gives a piece the outlines round `hulls`.
	void addRims(std::span<const std::vector<glm::vec2>> hulls, const PictureStand& stand, PicturePiece& piece);

	/// Paints a stretch of a loft in one colour.
	void addLoft(PicturePiece& piece, const PictureStand& stand, const LoftSpec& spec, float from, float to, const StandOff& standOff, cedar::Color color);

	/// Paints marks on a loft. One in the skin's colour is a hole in the cloth, so it shows the inside of the back.
	void addDecals(
		PicturePiece& piece, const PictureStand& stand, const LoftSpec& spec, const StandOff& standOff, std::span<const GarmentDecalDef> decals, float from, float to
	);

	/// The cloth of a garment that isn't drawn on slots (<piece>, <hang>, <shell>, <cover>).
	void addMeasuredPieces(const PictureStand& stand, std::vector<PicturePiece>& pieces);

} // namespace assets
