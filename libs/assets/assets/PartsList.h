#pragma once

// The asset manager's parts list (docs/technical/rendering/rotatable-placed-items.md, section 16): a parts def as its
// data model holds it, part by part, each with its footprint, its heights, where it is placed, and what its top and
// each of its faces draws. Every length is in metres. Built from the resolved item alone, so it shows what loading
// kept: a part the loader left out has no size and no faces, and a drawing it refused is named with its face.

#include "assets/PartsAsset.h"

#include <graphics/Color.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace assets {

	/// A top, or a side face, and what it draws.
	struct PartSurfaceRow {
		enum class Art : uint8_t {
			Plain,	 ///< no drawing named: a fill of `color`
			Drawn,	 ///< `file`, mapped onto it
			Refused, ///< `file` named and refused at load (PartsAsset::drawingChecks says why), so it draws plain
		};
		/// "top"; a rect's "back", "right", "front", or "left"; or a round's faces as one row, "24 faces", since they have
		/// no names and all draw the same.
		std::string name;
		/// How many faces the row stands for: 1, or every face of a round, each of `sizeMeters`.
		uint32_t count = 1;
		/// What a drawing on it covers: a top's footprint box, one face's length by the part's height.
		glm::vec2	sizeMeters{0.0F};
		Art			art = Art::Plain;
		std::string file; ///< empty when Plain
		/// The top's colour or the sides': what a Plain surface is filled with.
		Foundation::Color color;
	};

	/// One <place> of a part.
	struct PartPlacementRow {
		uint32_t  placement = 0; ///< into PartsAsset::placements
		glm::vec2 offsetMeters{0.0F};
		/// Clockwise, as loading keeps it: the XML's turnDegrees taken modulo 360, so 450 reads 90 and -30 reads -30.
		float turnDegrees = 0.0F;
	};

	struct PartRow {
		uint32_t		  part = 0; ///< into PartsAsset::parts
		std::string		  name;
		AuthoredFootprint footprint;		///< as written
		glm::vec2		  sizeMeters{0.0F}; ///< the footprint's box
		float			  bottomMeters = 0.0F;
		float			  topMeters = 0.0F;
		bool			  flat = false;
		bool			  outlined = true;
		/// Its footprint or its height failed a rule, so the item is built without it (the validation list says which).
		bool leftOut = false;
		/// In placement order; none for a part placed nowhere.
		std::vector<PartPlacementRow> placements;
		PartSurfaceRow				  top;
		/// In the footprint's edge order (a rect's back, right, front, left); none for a flat part or one left out.
		std::vector<PartSurfaceRow> faces;
	};

	/// A parts item's rows, in part order.
	[[nodiscard]] std::vector<PartRow> partsList(const PartsAsset& asset);

} // namespace assets
