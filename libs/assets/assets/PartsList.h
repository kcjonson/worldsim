#pragma once

// The asset manager's parts list (docs/technical/rendering/rotatable-placed-items.md, section 16): a parts def as its
// data model holds it, part by part, each with its footprint, its heights, where it is placed, and what its top and
// each of its faces draws. Every length is in metres. Built from the resolved item alone, so it shows what loading
// kept: a part the loader left out has no size and no faces, and a drawing it refused is named with its face. The
// row picked in the list is held by what it names, and found again in the rows a reload gives.

#include "assets/PartsAsset.h"

#include <cedar/graphics/Color.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <optional>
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
		cedar::Color color;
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

		/// Whether picking it, or a placement of it, marks anything: the item was built with it and places it somewhere.
		[[nodiscard]] bool canBePicked() const { return !leftOut && !placements.empty(); }
	};

	/// A parts item's rows, in part order.
	[[nodiscard]] std::vector<PartRow> partsList(const PartsAsset& asset);

	// ─── The pick ─────────────────────────────────────────────────────────────────────────────────────────

	/// A row picked in the list as it stands: a part, which stands for every placement of it, or one placement.
	struct PartsListPick {
		uint32_t				part = 0;  ///< into PartsAsset::parts
		std::optional<uint32_t> placement; ///< into PartsAsset::placements

		bool operator==(const PartsListPick&) const = default;
	};

	/// A pick held by what it names, not by where that sits, so it names the same thing after a reload changed the item's
	/// parts and placements: a part by its name, and one placement of it by its offset and turn as well.
	struct PartsPickIdentity {
		struct Place {
			glm::vec2 offsetMeters{0.0F};
			float	  turnDegrees = 0.0F;

			bool operator==(const Place&) const = default;
		};
		std::string			 partName;
		std::optional<Place> place;

		bool operator==(const PartsPickIdentity&) const = default;
	};

	/// What a row is held by; nothing for a row the list doesn't have, or one that can't be picked.
	[[nodiscard]] std::optional<PartsPickIdentity> pickIdentity(const std::vector<PartRow>& rows, const PartsListPick& pick);

	/// The row an identity names in `rows`: the part of that name, and for a placement the one of that part with the same
	/// offset and turn, the first of them when several are the same (they mark one region). Nothing when no part has the
	/// name, the part can't be picked (left out, or placed nowhere), or none of its placements matches. Part names are
	/// unique in a valid def; where two parts share one, loading gives every placement of that name to the first, so
	/// the first is the part the name stands for here too.
	[[nodiscard]] std::optional<PartsListPick> resolvePick(const std::vector<PartRow>& rows, const PartsPickIdentity& identity);

} // namespace assets
