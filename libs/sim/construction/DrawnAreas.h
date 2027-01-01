#pragma once

// Every area a player has drawn, whatever it is of, in one list: no two of different kinds share ground, and no field
// shares any with a field (docs/technical/fields-architecture.md, What overlaps what). How foundations lie beside each
// other is ConstructionValidator's, which judges them with the ones they would join.

#include <polygon/Region.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace fields {
	class FieldStore;
}

namespace construction {

	class ConstructionWorld;

	enum class AreaKind : std::uint8_t { Foundation, Field };

	struct DrawnArea {
		AreaKind			  kind = AreaKind::Foundation;
		std::uint64_t		  id = 0;
		std::string			  name; // as "overlaps" goes on: "Field 2"
		const world::Frame*	  frame = nullptr;
		geometry::RegionRings rings; // in that frame; a foundation's courtyards are its holes
	};

	/// Main thread only: the list is made again by the first question after either store has changed.
	class DrawnAreas {
	  public:
		/// Both must outlive this.
		DrawnAreas(const ConstructionWorld& construction, const fields::FieldStore& fieldStore)
			: construction(construction),
			  fieldStore(fieldStore) {}

		/// Moves whenever an area comes, goes, or changes.
		[[nodiscard]] std::uint64_t version() const;

		/// The areas whose box, in any frame, may come within `reachMeters` of `at`, and perhaps some a little farther off,
		/// foundations before fields and each in its store's order. Good until version() moves.
		[[nodiscard]] std::vector<const DrawnArea*> areasNear(const world::WorldPoint& at, double reachMeters) const;

		/// The first area that `region`, millimetres in `frame`, shares ground with (sharesGround: edges and corners that only
		/// touch don't). `ignoring` leaves out one kind. Null when there is none; good until version() moves.
		[[nodiscard]] const DrawnArea*
		conflictWith(const world::Frame& frame, const geometry::RegionRings& region, std::optional<AreaKind> ignoring = std::nullopt) const;

		/// conflictWith in the player's words, "overlaps Field 2"; empty when there is none.
		[[nodiscard]] std::string overlapRefusal(
			const world::Frame&			 frame,
			const geometry::RegionRings& region,
			std::optional<AreaKind>		 ignoring = std::nullopt
		) const;

		/// The same words for the first area whose edge or corner `ring` only touches, within kFoundationTouchToleranceMm.
		[[nodiscard]] std::string touchRefusal(const world::Frame& frame, const geometry::Ring& ring) const;

	  private:
		struct Listed {
			DrawnArea		  area;
			world::WorldPoint corner;			 // its first
			double			  reachMeters = 0.0; // from there, holding its box in any frame
		};
		const std::vector<Listed>& listed() const;

		const ConstructionWorld&  construction;
		const fields::FieldStore& fieldStore;

		mutable std::vector<Listed> list;
		/// The two stores' versions it was made at; none before the first.
		mutable std::optional<std::pair<std::uint64_t, std::uint64_t>> listedAt;
	};

} // namespace construction
