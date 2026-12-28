#pragma once

#include "AskQueue.h"
#include "Budgets.h"
#include "Clock.h"
#include "Play.h"
#include "WalkCheck.h"
#include "WorkTally.h"

#include <globe/Place.h>
#include <nav/RouteQueue.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// What one way of keeping the nav mesh has to do to be played (Runner.h). Everything here is called on one thread, which
// stands for the simulation's. What else runs is the variant's own, and it must have ended when it is destroyed.
//
// A step is: beginStep, askRoute for each route asked in it, takeAnswers, endStep. Between endStep and the next beginStep
// comes any number of isOpenGround.
//
// Nothing becomes readable because a thread happened to finish. A patch gets its due step when it begins (Budgets::stepsFor),
// a search once its work is counted (Budgets::stepsForSearch), and what isn't done by then is waited for, in a Waiting with
// WaitFor::Due. So two runs of a play give the same answers at the same steps, however fast the machine is.

namespace prototype {

	// The time a call spends blocked on other threads. A variant holds a Waiting round every place it may block on the calling
	// thread, and the runner reads and clears them round each call.
	enum class WaitFor : std::uint8_t {
		Due,	 // something isn't done at the step it was to land: play waits
		Another, // somebody else has what is asked for: a mesh being changed in place, say
	};
	struct WaitClock {
		double dueSeconds = 0.0;
		double anotherSeconds = 0.0;
	};
	class Waiting {
	  public:
		Waiting(WaitClock& clock, WaitFor what)
			: seconds(what == WaitFor::Due ? clock.dueSeconds : clock.anotherSeconds) {}
		~Waiting() { seconds += secondsSince(begun); }
		Waiting(const Waiting&) = delete;
		Waiting& operator=(const Waiting&) = delete;

	  private:
		double&			  seconds;
		Clock::time_point begun = Clock::now();
	};

	struct RouteReply {
		std::uint32_t						id = 0; // of the RouteRequest
		nav::RouteOutcome					outcome = nav::RouteOutcome::NoKnownWay;
		std::int32_t						goal = -1;
		double								lengthMeters = 0.0;
		std::uint64_t						version = 0; // of the mesh it is an answer on, for searchAgain and walkOf
		// The version its search began on, or began again: the same one, but for a mesh changed under its searches.
		std::uint64_t						begunOn = 0;
		std::uint32_t						restarts = 0;
		std::int64_t						expansions = 0;
		std::vector<geometry::globe::Place> waypoints;
	};

	// One change to the mesh, however a variant makes it.
	struct PatchRecord {
		Step		 startedAt = 0; // the step whose requests it holds
		Step		 dueAt = 0;
		Step		 landedAt = 0;	 // filled in by whoever plays the variant: the step it handed this out at
		bool		 isLate = false; // it wasn't done when it was due
		std::int32_t area = 0;		 // for a variant that has them
		std::int32_t grounds = 0;
		std::int32_t solids = 0;
		std::int32_t urgentGrounds = 0; // of the grounds
		std::int32_t urgentSolids = 0;	// of the solids
		std::int32_t removals = 0;
		std::int32_t structures = 0;
		std::int32_t chunksIn = 0;
		std::int32_t chunksOut = 0;
		WorkTime	 time;					// without waiting for others before it could begin
		double		 blockedSeconds = 0.0;	// that waiting
		double		 meshSeconds = 0.0;		// of the time: changing triangles
		double		 widthsSeconds = 0.0;	// room to pass, worked out again
		double		 copySeconds = 0.0;		// copying what readers still hold
		std::int64_t copiedBytes = 0;		// by CountAllocations round the copying
		std::int64_t linesCut = 0;
		std::int64_t trianglesChanged = 0;

		// Takes the counts of what is in the batch. Chunks' own ground isn't, so those are the variant's to count.
		void count(const Batch& batch) {
			grounds = static_cast<std::int32_t>(batch.counted.grounds);
			solids = static_cast<std::int32_t>(batch.counted.solids);
			urgentGrounds = static_cast<std::int32_t>(batch.counted.urgentGrounds);
			urgentSolids = static_cast<std::int32_t>(batch.counted.urgentSolids);
			removals = static_cast<std::int32_t>(batch.counted.removals);
			structures = static_cast<std::int32_t>(batch.structures.size());
		}
	};

	// One turn of the path search.
	struct SliceRecord {
		Step		 startedAt = 0;
		Step		 dueAt = 0;
		Step		 landedAt = 0; // as a patch's
		bool		 isLate = false;
		std::int64_t work = 0;
		WorkTime	 time;
		WorkTally	 tally; // for a variant that keeps one. Some of it is paid for in a later turn's `work`.
	};

	// An edge the mesh has to keep, and what is on each side. Two meshes of the same ground have the same ones.
	enum class GroundKind : std::uint8_t { None, Sparse, Detailed };
	struct SideFacts {
		GroundKind	 kind = GroundKind::None;
		std::int64_t blocker = 0;
		std::int64_t opening = 0;
		bool		 isFord = false;

		auto operator<=>(const SideFacts&) const = default;
	};
	struct EdgeFacts {
		geometry::globe::Place from{0, 0, 0};
		geometry::globe::Place to{0, 0, 0};
		SideFacts			   left;

		auto operator<=>(const EdgeFacts&) const = default;
	};
	using MeshFacts = std::vector<EdgeFacts>; // each edge from each side that has ground, sorted

	struct MeshSize {
		std::int64_t triangles = 0;
		std::int64_t vertices = 0;
		// Put in and not taken out, doors too, and whatever sparse ground needs. One left lying where there is no ground makes no
		// triangle, so nothing but this count shows it.
		std::int64_t outlines = 0;
		std::int64_t bytes = 0; // of the newest state, all meshes of a variant together
	};

	// How the checks search again.
	enum class SearchWay : std::uint8_t {
		AsAsked, // as KindRoutes does: from the goal first, and a hopeless one from the start
		FromStart,
		FromGoal,
	};
	struct FoundWay {
		double								lengthMeters = 0.0;
		std::vector<geometry::globe::Place> waypoints; // from whichever end it was searched from
		std::vector<bool>					onSparse;  // each leg, for a way put together over two meshes
	};

	class MeshVariant {
	  public:
		virtual ~MeshVariant() = default;

		// What was there before the first step. Untimed, and all of it is in when this returns.
		virtual void prepare() = 0;

		// Lands what is due, takes the step's requests, and starts what can start.
		virtual void beginStep(Step step, const Requests& requests) = 0;
		// An answer that comes at once is among the next takeAnswers' as well. AwaitingMesh is asked again by the runner, at each
		// step something lands.
		virtual void askRoute(const RouteRequest& route) = 0;
		virtual void takeAnswers(std::vector<RouteReply>& answers) = 0;
		virtual void endStep() = 0;

		// Whether a place is detailed ground that nothing solid stands on, by the newest state a player may be shown.
		virtual bool isOpenGround(const geometry::globe::Place& place) = 0;

		// Whether nothing runs.
		virtual bool isIdle() const = 0;

		// Finishes everything asked so far, the routes too, whenever it is due. Untimed.
		virtual void settle() = 0;

		// Since the last call. A landing belongs to the step whose beginStep made it readable.
		virtual std::vector<Landing>	 takeLandings() = 0;
		virtual std::vector<PatchRecord> takePatches() = 0;
		virtual std::vector<SliceRecord> takeSlices() = 0;
		virtual AskQueue::CoverTests	 coverTests() const = 0;

		// For the checks, on a settled mesh.
		virtual MeshFacts				   facts() const = 0;
		virtual MeshFacts				   factsMadeFresh() const = 0; // of a mesh given all it holds now, in one go
		virtual std::vector<std::uint32_t> groundsIn() const = 0;	   // the ground asks that are in it as outlines of their own
		virtual std::string				   validate() const = 0;	   // the first thing wrong, or nothing
		virtual MeshSize				   size() const = 0;

		// What only readers of older versions still hold, now. Asked after every step of a timed play, so a count the variant
		// keeps and not a walk over them.
		virtual std::int64_t bytesForOld() const = 0;

		// The newest that has landed. Later ones have greater numbers. It changes in beginStep and settle alone, so an answer may
		// name a later one only where the mesh is changed before a patch is due.
		virtual std::uint64_t version() const = 0;

		// For the checks, at any time, with VariantArgs::keeps. The way by a search of its own on a version, or nothing where it finds
		// none. The route may be one nobody asked for.
		virtual std::optional<FoundWay> searchAgain(std::uint64_t version, const RouteRequest& route, SearchWay way) const = 0;
		// An answer's walk on a version, its own or another.
		virtual Walk walkOf(const RouteReply& answer, const RouteRequest& route, std::uint64_t version) const = 0;

		// For a variant with ground that isn't told what solid things stick out over it: the outlines near the way, by the
		// recorded country (KnownSolids.h), and those the variant keeps itself, to be held against all of them.
		using Outlines = std::vector<const geometry::globe::NavOutline*>;
		virtual Walk walkPast(
			const RouteReply& answer, const RouteRequest& route, std::uint64_t version, const Outlines& /*solids*/
		) const {
			return walkOf(answer, route, version);
		}
		virtual std::optional<Outlines> solidsKept() const { return std::nullopt; }
	};

	// Which states of the mesh the checks can still search, by RouteReply::version.
	enum class Kept : std::uint8_t {
		None,
		Newest, // the mesh itself, for whoever settles it before each question
		Few,	// while more is changed: each an answer may still name, and the newest
	};

	struct VariantArgs {
		const CountryMap& map;
		const Play&		  play;
		WaitClock&		  waits;
		Budgets			  budgets = Budgets::ofPlay();
		Kept			  keeps = Kept::None;
	};

	// By name; a new variant is added to the list in Runner.cpp.
	struct VariantEntry {
		const char* name;
		const char* holds;
		bool		hasSparseGround = false;
		bool		keepsKindsApart = true; // its colonists keep to detailed ground
		bool		changesInPlace = false; // under its searches, so an answer may name a later version than its search began on
		std::unique_ptr<MeshVariant> (*make)(const VariantArgs& args);
		// For one whose animals' ways are put together over two meshes: how many times the best of those it can make one may be, and
		// AnimalWays.h's checks hold it to that. 0 for one mesh, where they are the search's own and as long as any other's.
		double waysWithin = 0.0;
	};
	const std::vector<VariantEntry>& allVariants();
	const VariantEntry&				 variantNamed(const std::string& name); // throws std::runtime_error

} // namespace prototype
