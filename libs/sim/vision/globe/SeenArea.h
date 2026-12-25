#pragma once

#include "../SeenRules.h"
#include "LegHull.h"

#include <globe/Frame.h>
#include <globe/Place.h>
#include <globe/SeenGround.h>
#include <globe/SpaceGrid.h>
#include <polygon/Polygon.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <vector>

// What the colonists have seen of a round planet, and how it grows as they walk (docs/design/player-visibility.md 3.3,
// docs/technical/sight-softening.md 6, docs/technical/world-coordinates.md section 6). The rules and the budgets are
// those of SeenRules.h.
//
// A look comes in as a ring round zero in the frame at the eye. What it has by side is told by that frame's axes (SightTurn.h).

namespace vision::globe {

	// The way from the shape before, for the sweep: that shape's eye, then every turn since. Empty for no sweep.
	struct Walk {
		std::vector<geometry::globe::Place> corners;
		SightRanges							startRanges{}; // the rim of the shape before, by side in the frame at its eye
	};

	class SeenArea {
	  public:
		using LegId = std::uint64_t;
		using Frame = geometry::globe::Frame;
		using Place = geometry::globe::Place;
		using Ring = geometry::Ring;
		using SeenShape = geometry::globe::SeenShape;
		using SpaceBox = geometry::globe::SpaceBox;

		// A look with the bodies standing now, cut to its rim.
		struct BuiltSight {
			Ring		shape;
			SightRanges rimRanges{};
		};
		// The look from the frame's origin. Its rim is on each side the lesser of `rimRanges` and what the forest there allows.
		using SightBuilder = std::function<BuiltSight(const Frame& eye, std::int64_t sightRadiusMm, const SightRanges& rimRanges)>;

		// The rim of some ranges as it lies on the ground, round a place that need not be the eye they were worked out at.
		struct Rim {
			const Frame&	   eye; // whose sides the ranges are told by
			const Place&	   middle;
			const SightRanges& ranges;
		};

		struct Pending {
			std::size_t openLegs = 0;
			std::size_t shapesWaiting = 0;
			std::size_t piecesWaiting = 0;

			std::size_t total() const { return openLegs + shapesWaiting + piecesWaiting; }
		};

		// Where a registered piece came from.
		enum class Origin : std::uint8_t { Other, Leg, Polygon, Sweep, Count };

		// What an update did, and the legs joined since the one before it.
		struct TickWork {
			std::size_t legJoins = 0;
			std::size_t legVerticesJoined = 0;
			std::size_t shapesTested = 0;
			std::size_t shapesCut = 0;
			std::size_t sweepFrontierTests = 0;
			std::size_t verticesCut = 0;
			std::size_t piecesRegistered = 0;
			std::size_t verticesRegistered = 0;
			std::size_t sweepPointsBuilt = 0;
			std::size_t sweepPointsDropped = 0;
		};

		// The steps of update(), for a bench that times them.
		enum class TickPhase : std::uint8_t { Tests, Cuts, Patch, Sweeps, End };
		struct TickPhaseListener {
			virtual ~TickPhaseListener() = default;
			virtual void phaseBegins(TickPhase phase) = 0;
		};
		void setPhaseListener(TickPhaseListener* listener) { phaseListener = listener; }

		explicit SeenArea(const geometry::globe::Planet& planet);
		SeenArea(const SeenArea&) = delete;
		SeenArea& operator=(const SeenArea&) = delete;

		const geometry::globe::Planet& globe() const { return planet; }

		// All at once, outside the budget: the landing, before there is a crew.
		void commitNow(const Frame& eye, Ring shape);
		// A shape that waits its turn. It goes once round zero (geometry::simpleAround).
		void queue(const Frame& eye, Ring shape);

		// A look with something in its way, cut to its rim.
		struct Look {
			std::int64_t sightRadiusMm = 0;
			SightRanges	 rimRanges{};
			Walk		 walk;
		};
		void queueSightPolygon(const Frame& eye, Ring polygon, Look look);
		// The same for a look built now: where a walk comes to rest, or ends, away from vision's own.
		void queueSightAt(const Frame& eye, Look look);

		// How far from its start a leg can be held: further, the start's flat ground would stretch a rim by more than a
		// millimetre on the smallest planet.
		static constexpr std::int64_t kLegReachMillimeters = 3'000'000;

		// The open leg `leg`, with him at the rim's middle. The call that opens it joins `inherited` to it as well. False, with the
		// leg as it was, when it would be too long or have too many corners.
		[[nodiscard]] bool setOpenLeg(LegId leg, const Frame& start, const Rim& rim, const std::optional<Rim>& inherited);
		void			   closeLeg(LegId leg);
		// Without one nothing is swept.
		void setSightBuilder(SightBuilder builder) { sightBuilder = std::move(builder); }

		void update();

		bool isSeen(const Place& place) const { return ground.isSeen(place, pendingShapes); }
		// The whole of an outline, as nearly as SeenGround::isSeen can tell.
		bool				 covers(std::span<const Place> outline) const { return ground.isSeen(outline, pendingShapes); }
		std::optional<Place> lastSeenToward(const Place& from, const Place& to) const {
			return ground.lastSeenToward(from, to, pendingShapes);
		}
		void appendSeenBoxes(const SpaceBox& box, std::vector<SpaceBox>& out) const { ground.appendSeenBoxes(box, pendingShapes, out); }
		// What is pending reaches the box. It can change without a new epoch.
		bool anyPendingBox(const SpaceBox& box) const {
			return std::ranges::any_of(pendingShapes, [&box](const SeenShape* shape) { return shape->box.meets(box); });
		}

		// What is in the record alone, without what is pending.
		const geometry::globe::SeenGround& record() const { return ground; }
		// Moves whenever the record does.
		std::uint64_t epoch() const { return ground.mesh().epoch(); }
		// Where the record has changed since the last call. For one reader.
		void takeChangedBoxes(std::vector<SpaceBox>& out);
		// The open legs by id, then what is queued, in order, then the pieces that wait. Until the next call that changes anything.
		std::span<const SeenShape* const> pendingInOrder() const { return pendingShapes; }

		std::size_t		ringsRegistered() const { return registered; }
		Pending			pending() const;
		std::size_t		shapesPending() const { return pending().total(); }
		std::size_t		shapesDropped() const { return dropped; }
		std::size_t		registrations(Origin origin) const { return registeredFrom[static_cast<std::size_t>(origin)]; }
		std::size_t		mostTicksToTest() const { return mostTestWait; }
		std::size_t		mostTicksToCut() const { return mostCutWait; }
		const TickWork& lastTickWork() const { return lastWork; }
		// Sweep shapes that were not simple and so never went in, and looks that went in without their skirt for the same reason.
		std::size_t shapesSkipped() const { return skipped; }
		std::size_t sweepsBuilt() const { return swept; }
		std::size_t sweepsWaiting() const { return sweeps.size(); }
		std::size_t sweepPointsDropped() const { return sweepsDropped; }
		std::size_t sweepRunsDroppedWhole() const { return sweepRunsDropped; }

	  private:
		struct PendingShape {
			SeenShape			seen;
			Origin				origin = Origin::Other;
			std::size_t			queuedTick = 0;
			std::optional<Look> look;
		};

		// In the frame at its start.
		struct OpenLeg {
			PendingShape	  shape;
			Ring			  held; // before the stretch of its present ranges
			Ring			  rim;	// of those, round zero
			Frame			  rimEye;
			SightRanges		  ranges{};
			geometry::Vec2i64 middle;
		};

		struct SweepPoint {
			Place		  eye;
			std::int64_t  sightRadiusMm = 0;
			SightRanges	  rimRanges{};
			std::uint64_t run = 0;
		};

		// A rim as a convex ring round zero, in `frame`.
		static Ring rimIn(const Frame& frame, const Rim& rim);
		SpaceBox	boxOfLeg(const Frame& start, const Ring& ring) const;
		void		join(const Ring& first, const Ring& second, Ring& out);
		bool		covered(const PendingShape& shape);
		void		enter(const PendingShape& shape);
		void		registerPiece(std::deque<PendingShape>& from);
		void		thinSweeps();
		void		commitSweep(const SweepPoint& point);
		void		queueSweep(const Frame& eye, const Look& look);
		void		listPending();
		void		markPhase(TickPhase phase) const;

		geometry::globe::Planet		  planet;
		geometry::globe::SeenGround	  ground;
		SightBuilder				  sightBuilder;
		TickPhaseListener*			  phaseListener = nullptr;
		std::map<LegId, OpenLeg>	  openLegs;
		std::deque<PendingShape>	  waiting;
		std::deque<PendingShape>	  uncovered; // tested and adding ground, to be cut
		std::deque<PendingShape>	  entering;
		std::deque<PendingShape>	  sweepEntering;
		std::deque<SweepPoint>		  sweeps;
		std::vector<const SeenShape*> pendingShapes;
		std::vector<SpaceBox>		  changedBoxes;
		std::vector<Ring>			  pieces;
		HullJoiner					  hull;
		Ring						  moved;
		Ring						  grownLeg;

		std::size_t														 skipped = 0;
		std::size_t														 swept = 0;
		std::size_t														 sweepsDropped = 0;
		std::size_t														 sweepRunsDropped = 0;
		std::uint64_t													 sweepRuns = 0;
		std::size_t														 registered = 0;
		std::size_t														 dropped = 0;
		std::array<std::size_t, static_cast<std::size_t>(Origin::Count)> registeredFrom{};
		std::size_t														 ticks = 0;
		std::size_t														 mostTestWait = 0;
		std::size_t														 mostCutWait = 0;
		TickWork														 work;
		TickWork														 lastWork;
	};

} // namespace vision::globe
