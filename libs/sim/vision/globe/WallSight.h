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
#include <map>
#include <optional>
#include <span>
#include <vector>

namespace vision::globe {

	// The walls as sight reads them: which wall an edge belongs to, which edge comes before it, and the faces and openings
	// (docs/technical/world-coordinates.md 13.6). Every set of walls that meet is one body, and so is each piece that joins two.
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
		// Smaller bodies than this only thin sight. A piece that joins two is opaque whatever its size.
		void setOpaqueLeastDiameterMm(std::int64_t leastMm);

		// Moves whenever any of it does.
		std::uint64_t generation() const { return changes; }

		// The bodies, opaque or not, with some of their outline within the radius, ascending, by their ids in SightBodies.
		std::vector<std::int32_t> within(const geometry::globe::Frame& eye, std::int64_t radiusMm) const;

		// One of those in the eye's millimetres, for the flat maths of a look.
		SightBody sightBody(std::int32_t body, const geometry::globe::Frame& eye) const;

		// The edges of `near`, sightBody's of one eye, within the radius of it and the wall each is of, a wall's together. The
		// pieces that join walls are none's.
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
		};
		std::vector<OpeningSeen> openingsWithin(const geometry::globe::Frame& eye, std::int64_t radiusMm) const;

		std::size_t edgeCount() const;

	  private:
		struct Face {
			geometry::globe::Place from;
			geometry::globe::Place to;
		};

		struct Body {
			std::vector<construction::SegmentId> wallOfEdge;
			std::vector<std::uint32_t>			 previousEdge;
			std::vector<Face>					 faces;
			geometry::globe::Place				 centre;
			geometry::Int128					 diameterSquared;
			std::int64_t						 diameterMm = 0;
			bool								 isJoin = false;
		};

		static constexpr std::int32_t kNoBody = -1;

		struct Structure {
			geometry::globe::Place	  origin;
			StructureOutline		  outline;
			std::vector<std::int32_t> bodies; // a graph's each, then a join's
			std::vector<std::int32_t> openings;
		};

		struct Opening {
			construction::OpeningId id = construction::kInvalidOpening;
			Face					left;
			Face					right;
		};

		std::int32_t addBody(const geometry::globe::Frame& frame, std::span<const StructureOutline::Edge> edges, bool isJoin);
		std::int32_t addOpening(const geometry::globe::Frame& frame, const StructureOutline::Opening& opening);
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
		geometry::globe::SpaceGrid			openingGrid{16'000};
	};

} // namespace vision::globe
