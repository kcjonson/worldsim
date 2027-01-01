#pragma once

#include "../SeenRules.h"
#include "SeenArea.h"

#include <construction/ConstructionWorld.h>
#include <globe/Frame.h>
#include <globe/Place.h>
#include <polygon/Polygon.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// One colonist's sight fed into the seen record each frame (docs/technical/sight-softening.md
// 6.2 to 6.4). What it remembers of him is places, and what is told by side goes with the eye it was worked out at.

namespace vision::globe {

	// What one of vision's builds hands the feed.
	struct SightBuild {
		std::uint64_t				  buildRevision = 0;
		std::uint64_t				  polygonRevision = 0;
		const geometry::globe::Frame* eye = nullptr;
		std::int64_t				  sightMm = 0;
		// The forest shape of his sight, by side in the frame at the eye: every range `sightMm` in the open.
		const SightRanges*	  ranges = nullptr;
		bool				  forest = true;			 // false only for a sight too long for forest depth
		const geometry::Ring* inSight = nullptr;		 // what he sees round zero in that frame, within `ranges`, or null with nothing in the way
		bool				  opaqueWallInReach = false; // only then is his walk swept
		// The doors he saw standing open, ascending.
		std::span<const construction::OpeningId> openDoors{};
	};

	class SightFeed {
	  public:
		// One frame, with him at the origin of `at`. True when a new look with something in its way went in.
		bool follow(
			SeenArea&					  seen,
			SeenArea::LegId				  id,
			const geometry::globe::Frame& at,
			const SightBuild&			  build,
			std::int64_t				  toleranceMm,
			std::int64_t				  rimEaseMm
		);
		// His sight is too small to hold a leg.
		void stop(SeenArea& seen, SeenArea::LegId id);
		// He is gone.
		void leave(SeenArea& seen, SeenArea::LegId id);

		// The rim drawn round him this frame, as the offsets of its sides in the frame at the eye of his newest build. None before
		// his first with ranges.
		std::optional<SideOffsets> drawnOffsets() const { return ease.has_value() ? std::optional(ease->drawn()) : std::nullopt; }
		bool					   holdsPolygon(std::uint64_t polygonRevision) const { return wallSight && polygonRevision == polygonSeen; }

		// The most any side's range changed by between his last two builds, and between any two.
		std::int64_t rangeChangeMm() const { return rangeChange; }
		std::int64_t greatestRangeChangeMm() const { return greatestRangeChange; }

		std::size_t legsOpened() const { return opened; }
		std::size_t legsEndedBy(LegEnd reason) const { return endedBy[static_cast<std::size_t>(reason)]; }

	  private:
		using Frame = geometry::globe::Frame;
		using Place = geometry::globe::Place;

		// Ranges, and the eye whose sides they are told by.
		struct Sides {
			Frame		eye;
			SightRanges ranges;

			SightRanges in(const Frame& other) const;
		};

		// A line he has walked, flat in the frame at its start: which ways it can still run and keep within kSeenSlackMm of
		// everywhere he stood, and the farthest he has been.
		struct Line {
			Frame				  start;
			Place				  end;
			bool				  hasWedge = false;
			std::array<double, 2> wedgeLow{};
			std::array<double, 2> wedgeHigh{};
			double				  farthestMm = 0.0;

			explicit Line(const Frame& at)
				: start(at),
				  end(at.origin()) {}

			bool holds(const Place& at) const;
			void hold(const Place& at);
		};

		struct Leg {
			Line		line;
			Sides		sides; // what it last took
			SightRanges least; // over its builds, by side in the frame at its start
			SightRanges most;

			Leg(const Frame& at, const Sides& sides)
				: line(at),
				  sides(sides),
				  least(sides.in(at)),
				  most(least) {}
		};

		// The side offsets drawn when the ease started, and those of the newest build, both by the sides of its eye.
		struct Ease {
			std::uint64_t buildRevision = 0;
			Frame		  eye;
			SideOffsets	  start{};
			std::int64_t  walkedMm = 0;
			std::int64_t  rimEaseMm = 1;
			SideOffsets	  newest{};

			SideOffsets drawn() const;
		};

		void followLeg(
			SeenArea&		seen,
			SeenArea::LegId id,
			const Frame&	at,
			const Sides&	sides,
			bool			jumped,
			bool			newBuild,
			std::int64_t	toleranceMm
		);
		void openLeg(
			SeenArea&					seen,
			SeenArea::LegId				id,
			const Frame&				start,
			const Place&				at,
			const Sides&				sides,
			const std::optional<Sides>& inherited
		);
		void closeLeg(SeenArea& seen, SeenArea::LegId id, LegEnd reason);
		void followStretch(const geometry::globe::Planet& planet, const Place& at);
		void dropWallSight();
		void enterPolygonAt(SeenArea& seen, const Frame& at);
		void registerPolygon(SeenArea& seen, const SightBuild& build);
		void followEase(const SightBuild& build, std::int64_t rimEaseMm, std::int64_t walkedMm);

		std::optional<Leg>	 leg;
		std::optional<Line>	 stretch;			// while something is in his way: where his walk turns
		std::vector<Place>	 walk;				// since the last look that went in, for the sweep
		SightRanges			 walkStartRanges{}; // by side in the frame at the walk's first place
		bool				 sweepWanted = false;

		std::vector<construction::OpeningId> openDoors; // at the last look that went in
		std::int64_t		 sightMm = 0;
		bool				 wallSight = false;
		std::uint64_t		 polygonSeen = 0;
		std::optional<Ease>	 ease;
		std::optional<Place> lastPosition;
		std::optional<Sides> lastBuild;
		std::uint64_t		 lastBuildRevision = 0;
		std::int64_t		 rangeChange = 0;
		std::int64_t		 greatestRangeChange = 0;
		std::size_t			 opened = 0;
		std::array<std::size_t, static_cast<std::size_t>(LegEnd::Count)> endedBy{};
	};

} // namespace vision::globe
