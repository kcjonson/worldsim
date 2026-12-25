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
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace vision::globe {

	// One outline of a tree or of something else placed.
	struct PlacedOccluder {
		std::uint64_t						serial = 0;	 // never used again
		std::vector<geometry::globe::Place> outline;	 // counter-clockwise by the flat tests
		geometry::globe::Place				centre;		 // the mean of its corners
		std::int64_t						reachMm = 0; // from there to its farthest corner, or a little more
		std::int64_t						perimeterMm = 0;
		std::int64_t						diameterMm = 0;
		// Of the whole body it is one outline of, so that no body is half opaque. A soft body's silhouette needs an eye outside its
		// hull, so a concave one is opaque whatever its size.
		geometry::Int128 bodyDiameterSquared;
		bool			 isBodyConcave = false;
		BodyKind		 kind = BodyKind::Soft;
		std::int64_t	 arrivedMs = 0;
		std::string		 defName;
		std::int32_t	 body = -1; // in SightBodies, when it is opaque

		// In the eye's millimetres, for the flat maths of a look. How far it has come in since it arrived is the caller's.
		SightBody sightBody(const geometry::globe::Frame& eye, std::int64_t arrival) const;
		geometry::ForestBody
		forestBody(const geometry::globe::Frame& eye, std::int64_t arrival, const geometry::ForestTunables& forest) const;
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

		// Those with some of their outline within the radius of the eye, in the order they came. Until the next change.
		void within(const geometry::globe::Frame& eye, std::int64_t radiusMm, std::vector<const PlacedOccluder*>& out) const;

		// Whether some of that one's outline is.
		static bool isWithin(const PlacedOccluder& occluder, const geometry::globe::Frame& eye, std::int64_t radiusMm);

		std::size_t size() const { return count; }

	  private:
		BodyKind kindFor(const PlacedOccluder& occluder) const;
		void	 stand(PlacedOccluder& occluder);

		geometry::globe::Planet					   planet;
		geometry::globe::SightBodies&			   bodies;
		std::int64_t							   opaqueLeastMm = SightTunables{}.placedOpaqueLeastDiameterMm;
		std::uint64_t							   nextSerial = 1;
		std::size_t								   count = 0;
		std::map<Key, std::vector<std::int32_t>>   slotsOf;
		std::vector<std::optional<PlacedOccluder>> occluders;
		std::vector<std::int32_t>				   freeSlots;
		geometry::globe::SpaceGrid				   grid{16'000};
	};

} // namespace vision::globe
