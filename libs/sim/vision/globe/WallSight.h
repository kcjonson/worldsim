#pragma once

#include "../SightBody.h"
#include "../SightTunables.h"
#include "StructureOutline.h"

#include <construction/ConstructionWorld.h>
#include <core/Int128.h>
#include <globe/Frame.h>
#include <globe/Place.h>
#include <globe/SightBodies.h>
#include <globe/SpaceGrid.h>
#include <visibility/Visibility.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace vision::globe {

	// The walls as sight reads them: which wall an edge belongs to, which edge comes before it, and the faces and openings
	// (docs/technical/world-coordinates.md 13.6). Every set of walls that meet is one body, and so is each piece that joins two,
	// and the leaf of each shut door (docs/technical/doors.md section 4).
	// What only an eye asks, geometry::globe::SightBodies answers, which these stand in with whatever else is in the way.
	//
	// A body is measured in its structure's own millimetres, so what it is doesn't hang on where the structure stands.
	class WallSight {
	  public:
		using StructureKey = std::uint64_t; // the caller's own

		// `bodies` outlives this.
		WallSight(const geometry::globe::Planet& planet, geometry::globe::SightBodies& bodies);

		// Puts a structure in, or changes it. One that is the same as it was costs only the comparison.
		void set(StructureKey key, const geometry::globe::Frame& frame, StructureOutline outline);
		void remove(StructureKey key);
		// Smaller bodies than this only thin sight. A piece that joins two and a leaf are opaque whatever their size.
		void setOpaqueLeastDiameterMm(std::int64_t leastMm);

		// Takes the leaves of the open doors out and puts the others' in. `isOpen` is asked once of each door that has a leaf. A
		// door that is put in is shut until the next call, and one whose walls change may be.
		void setOpenDoors(const std::function<bool(construction::OpeningId)>& isOpen);

		// The same for one door. None with a leaf by that id: nothing.
		void setDoorOpen(construction::OpeningId door, bool isOpen);

		// Moves whenever any of it does, but for a door that opens or shuts.
		std::uint64_t generation() const { return changes; }

		// The bodies, opaque or not, with some of their outline within the radius, ascending, by their ids in SightBodies.
		std::vector<std::int32_t> within(const geometry::globe::Frame& eye, std::int64_t radiusMm) const;

		// One of those in the eye's millimetres, for the flat maths of a look.
		SightBody sightBody(std::int32_t body, const geometry::globe::Frame& eye) const;

		// The edges of `near`, sightBody's of one eye, within the radius of it and the wall each is of, a wall's together. The
		// pieces that join walls are none's, and neither are leaves. `near` was made since the walls last changed and a door
		// last opened or shut: it is by its bodies' ids, which others may have by now.
		struct WallEdge {
			construction::SegmentId	  wall = construction::kInvalidSegment;
			geometry::OccluderSegment edge;
		};
		std::vector<WallEdge> wallEdges(std::span<const SightBody> near, std::int64_t radiusMm) const;

		// The built openings with either face within the radius, by id, in the eye's millimetres.
		struct OpeningSeen {
			construction::OpeningId	  id = construction::kInvalidOpening;
			geometry::OccluderSegment left;
			geometry::OccluderSegment right;
			bool					  hasLeaf = false; // shut, it stops sight
			bool					  isShut = false;  // and it is
		};
		std::vector<OpeningSeen> openingsWithin(const geometry::globe::Frame& eye, std::int64_t radiusMm) const;

		// The leaves of those of `doors` that are shut, by their ids in SightBodies.
		std::vector<std::int32_t> leavesOf(std::span<const construction::OpeningId> doors) const;

		std::size_t edgeCount() const;

	  private:
		struct Face {
			geometry::globe::Place from;
			geometry::globe::Place to;
		};

		// A face runs from where its first edge starts to where its last ends.
		struct EdgeRun {
			std::uint32_t first = 0;
			std::uint32_t last = 0;
		};

		struct Body {
			std::vector<construction::SegmentId> wallOfEdge;
			std::vector<std::uint32_t>			 previousEdge;
			std::vector<EdgeRun>				 faces;
			geometry::globe::Place				 centre;
			geometry::Int128					 diameterSquared;
			std::int64_t						 diameterMm = 0;
			bool								 isFiller = false; // a join's or a leaf's: no wall's own
		};

		static constexpr std::int32_t kNoBody = -1;
		static constexpr std::int32_t kNoOpening = -1;

		struct Structure {
			geometry::globe::Place	  origin;
			StructureOutline		  outline;
			std::vector<std::int32_t> bodies;	// a graph's each, then a join's
			std::vector<std::int32_t> openings; // in the outline's order
		};

		struct Opening {
			construction::OpeningId id = construction::kInvalidOpening;
			Face					left;
			Face					right;
			bool					hasLeaf = false;
			std::int32_t			leaf = kNoBody; // its body while it is shut
			StructureKey			structure = 0;
			std::size_t				index = 0; // in its structure's outline
		};

		std::int32_t addBody(
			const geometry::globe::Frame&		   frame,
			std::span<const StructureOutline::Edge> edges,
			bool									isFiller,
			std::optional<std::int32_t>				letInto = std::nullopt
		);
		std::int32_t addFiller(const geometry::globe::Frame& frame, const geometry::Ring& ring, std::optional<std::int32_t> letInto = std::nullopt);
		std::int32_t addLeaf(const geometry::globe::Frame& frame, const Structure& structure, const StructureOutline::Opening& opening);
		void		 removeBody(std::int32_t body);
		std::int32_t addOpening(const geometry::globe::Frame& frame, const StructureOutline::Opening& opening, StructureKey key, std::size_t index);
		void		 setOpen(Opening& opening, bool isOpen);
		// Moves to a structure the openings that are as they were in it before, by the bodies it has kept.
		void		 keepOpenings(Structure& structure, Structure& before) const;
		void		 take(Structure& structure);
		const Body&	 bodyOf(std::int32_t id) const { return *wallBodies[static_cast<std::size_t>(id)]; }
		bool		 isWall(std::int32_t id) const {
			return static_cast<std::size_t>(id) < wallBodies.size() && wallBodies[static_cast<std::size_t>(id)].has_value();
		}

		geometry::globe::Planet				planet;
		geometry::globe::SightBodies&		bodies;
		std::int64_t						opaqueLeastMm = SightTunables{}.wallOpaqueLeastDiameterMm;
		std::uint64_t						changes = 0;
		std::map<StructureKey, Structure>	structures;
		std::vector<std::optional<Body>>	wallBodies; // by their ids in SightBodies
		std::vector<std::optional<Opening>> openings;
		std::vector<std::int32_t>			freeOpenings;
		std::unordered_map<construction::OpeningId, std::int32_t> slotOf; // into `openings`
		geometry::globe::SpaceGrid			openingGrid{16'000};
	};

} // namespace vision::globe
