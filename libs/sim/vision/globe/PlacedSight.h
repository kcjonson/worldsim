#pragma once

#include "../SightBody.h"
#include "../SightTunables.h"

#include <nav/globe/NavFeed.h>

#include <core/Int128.h>
#include <globe/Frame.h>
#include <globe/Place.h>
#include <globe/SightBodies.h>
#include <globe/SpaceGrid.h>
#include <polygon/Polygon.h>
#include <visibility/ForestDepth.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace vision::globe {

	// One outline of a tree or of something else placed: what a look reads of each in reach.
	struct PlacedRing {
		std::uint64_t		   serial = 0;	// never used again
		geometry::globe::Place centre;		// the mean of its corners
		std::int64_t		   reachMm = 0; // from there to its farthest corner, or a little more
		std::int64_t		   perimeterMm = 0;
		std::int64_t		   diameterMm = 0;
		std::int64_t		   arrivedMs = 0;
		BodyKind			   kind = BodyKind::Soft;
	};

	// The rest of it, kept apart so that a search through hundreds reads little.
	struct PlacedShape {
		std::vector<geometry::globe::Place> outline; // counter-clockwise by the flat tests
		// Of the whole body it is one outline of, so that no body is half opaque. A soft body's silhouette needs an eye outside its
		// hull, so a concave one is opaque whatever its size.
		geometry::Int128 bodyDiameterSquared;
		bool			 isBodyConcave = false;
		std::string		 defName;
		std::int32_t	 body = -1; // in SightBodies, when it is opaque
	};

	// One found in reach of an eye.
	struct RingInReach {
		std::uint64_t	  serial = 0;
		std::int32_t	  slot = 0;
		geometry::Vec2i64 centre{0, 0};			 // in the eye's millimetres
		double			  distanceSquared = 0.0; // to the centre before it was rounded
	};

	// Every placed thing in the nav mesh that is tall enough to matter to sight, by the name nav has for it
	// (docs/technical/sight-softening.md 2.4). The opaque ones stand in SightBodies with the walls; what thins sight is read
	// from here.
	class PlacedSight {
	  public:
		using Key = nav::globe::ObstacleKey;

		// `bodies` outlives this.
		PlacedSight(const geometry::globe::Planet& planet, geometry::globe::SightBodies& bodies);

		// The outlines, wound either way, are in whole millimetres of the frame at the thing's place: what it is doesn't hang on
		// where it stands. One already there under the key goes first.
		void add(const Key& key, std::span<const geometry::Ring> outlines, const std::string& defName, std::int64_t clockMs);
		void remove(const Key& key);
		void setOpaqueLeastDiameterMm(std::int64_t leastMm);

		// Those with some of their outline within the radius of the eye, in the order they came. Their slots are good until the
		// next change.
		void within(const geometry::globe::Frame& eye, std::int64_t radiusMm, std::vector<RingInReach>& out) const;

		// Whether some of that one's outline is within another radius of the eye it was found from, or of another eye.
		bool isWithin(const RingInReach& found, const geometry::globe::Frame& eye, std::int64_t radiusMm) const;
		bool isWithin(std::int32_t slot, const geometry::globe::Frame& eye, std::int64_t radiusMm) const;

		const PlacedRing&  ring(std::int32_t slot) const { return rings[static_cast<std::size_t>(slot)]; }
		const PlacedShape& shape(std::int32_t slot) const { return shapes[static_cast<std::size_t>(slot)]; }

		// In the eye's millimetres, for the flat maths of a look. How far it has come in since it arrived is the caller's.
		SightBody			 sightBody(const RingInReach& found, const geometry::globe::Frame& eye, std::int64_t arrival) const;
		geometry::ForestBody forestBody(const RingInReach& found, std::int64_t arrival, const geometry::ForestTunables& forest) const;

		// The body of a soft ring that was found from this eye, whose storage `out` lends. One gone since still has its outline
		// until forgetGone, so that whoever draws a look has all of it for as long as the look lasts.
		void outlineOf(const SoftRing& soft, const geometry::globe::Frame& eye, SightBody& out) const;
		// Forgets those gone by version `seenTo`, once no look older than that is left.
		void forgetGone(std::uint64_t seenTo);

		std::size_t size() const { return count; }

		// Another once a ring has come, gone, or turned opaque or soft.
		std::uint64_t version() const { return changes; }

	  private:
		struct GoneRing {
			std::uint64_t						serial = 0;
			std::uint64_t						goneAt = 0; // the version that no longer had it
			std::vector<geometry::globe::Place> outline;
			std::string							defName;
		};

		BodyKind kindFor(const PlacedShape& shape) const;
		void	 stand(BodyKind kind, PlacedShape& shape);
		bool	 isWithin(std::int32_t slot, double distanceSquared, const geometry::globe::Frame& eye, std::int64_t radiusMm) const;

		geometry::globe::Planet					 planet;
		geometry::globe::SightBodies&			 bodies;
		std::int64_t							 opaqueLeastMm = SightTunables{}.placedOpaqueLeastDiameterMm;
		std::uint64_t							 nextSerial = 1;
		std::size_t								 count = 0;
		std::uint64_t							 changes = 1;
		std::map<Key, std::vector<std::int32_t>> slotsOf;
		// Both by slot; a free slot's serial is 0.
		std::vector<PlacedRing>	   rings;
		std::vector<PlacedShape>   shapes;
		std::vector<std::int32_t>  freeSlots;
		std::vector<GoneRing>	   gone;
		geometry::globe::SpaceGrid grid{16'000};
	};

} // namespace vision::globe
