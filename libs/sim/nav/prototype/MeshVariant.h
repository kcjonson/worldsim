#pragma once

#include "AskQueue.h"
#include "Play.h"

#include <globe/Place.h>
#include <nav/RouteQueue.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

// What one way of keeping the nav mesh has to do to be played (Runner.h). Everything here is called on one thread, which
// stands for the simulation's. What else runs is the variant's own, and it must have ended when it is destroyed.
//
// A tick is: beginTick, askRoute for each route asked in it, takeAnswers, endTick. Between endTick and the next beginTick
// comes any number of isOpenGround. The next tick begins when its time has come, or as soon as isIdle, whichever is first.

namespace prototype {

	using Clock = std::chrono::steady_clock;
	inline double secondsSince(Clock::time_point begun) {
		return std::chrono::duration<double>(Clock::now() - begun).count();
	}

	// Counts the time a call spends blocked on other threads. A variant holds a Waiting round every place it may block on the
	// calling thread, and the runner reads and clears `seconds` round each call.
	struct WaitClock {
		double seconds = 0.0;
	};
	class Waiting {
	  public:
		explicit Waiting(WaitClock& clock)
			: clock(clock) {}
		~Waiting() { clock.seconds += secondsSince(begun); }
		Waiting(const Waiting&) = delete;
		Waiting& operator=(const Waiting&) = delete;

	  private:
		WaitClock&		  clock;
		Clock::time_point begun = Clock::now();
	};

	struct RouteReply {
		std::uint32_t					  id = 0; // of the RouteRequest
		nav::RouteOutcome				  outcome = nav::RouteOutcome::NoKnownWay;
		std::int32_t					  goal = -1;
		double							  lengthMeters = 0.0;
		std::uint32_t					  restarts = 0;
		std::int64_t					  expansions = 0;
		std::vector<geometry::globe::Place> waypoints;
	};

	// One change to the mesh, however a variant makes it.
	struct PatchRecord {
		Tick		 startedAt = 0; // the tick whose requests it holds
		std::int32_t grounds = 0;
		std::int32_t obstacles = 0;
		std::int32_t structures = 0;
		std::int32_t chunksIn = 0;
		std::int32_t chunksOut = 0;
		double		 meshSeconds = 0.0;	   // changing triangles
		double		 widthsSeconds = 0.0;  // room to pass, worked out again
		double		 sparseSeconds = 0.0;  // what only sparse ground makes needed, apart from its triangles
		double		 copySeconds = 0.0;	   // copying what readers still hold
		double		 blockedSeconds = 0.0; // the job waiting for others before it could begin
		std::int64_t copiedBytes = 0;
		std::int64_t linesCut = 0;
		std::int64_t trianglesChanged = 0;

		double workSeconds() const { return meshSeconds + widthsSeconds + sparseSeconds + copySeconds; }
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
	};

	class MeshVariant {
	  public:
		virtual ~MeshVariant() = default;

		// What was there before the first tick. Untimed, and all of it is in when this returns.
		virtual void prepare() = 0;

		// Lands what a finished job made ready, by the variant's own rule of when, takes the tick's requests, and starts what
		// can start.
		virtual void beginTick(Tick tick, const TickRequests& requests) = 0;
		// An answer that comes at once is among the next takeAnswers' as well. AwaitingMesh is asked again by the runner.
		virtual void askRoute(const RouteRequest& route) = 0;
		virtual void takeAnswers(std::vector<RouteReply>& answers) = 0;
		virtual void endTick() = 0;

		// Whether a place is detailed ground that nothing solid stands on, by the newest state a player may be shown.
		virtual bool isOpenGround(const geometry::globe::Place& place) = 0;

		// Whether nothing runs that the next tick could have to wait for.
		virtual bool isIdle() const = 0;

		// Finishes everything asked so far, the routes too. Untimed.
		virtual void settle() = 0;

		// Since the last call. A landing counts from the tick whose beginTick made it readable.
		virtual std::vector<Landing>	 takeLandings() = 0;
		virtual std::vector<PatchRecord> takePatches() = 0;

		// For the checks, on a settled mesh.
		virtual MeshFacts				   facts() const = 0;
		virtual MeshFacts				   factsMadeFresh() const = 0; // of a mesh given all it holds now, in one go
		virtual std::vector<std::uint32_t> groundsIn() const = 0;	   // the ground asks that are in it as outlines of their own
		virtual std::string				   validate() const = 0;	   // the first thing wrong, or nothing
		virtual MeshSize				   size() const = 0;
	};

	struct VariantArgs {
		const CountryMap& map;
		const Play&		  play;
		WaitClock&		  waits;
	};

	// By name; a new variant is added to the list in Runner.cpp.
	struct VariantEntry {
		const char*					 name;
		const char*					 holds;
		bool						 hasSparseGround = false;
		// How much longer or shorter a colonist's way may be for each bend than with no sparse ground. Nothing, for a variant
		// that can keep an edge between the two kinds of ground.
		double						 bendSlackMeters = 0.0;
		std::unique_ptr<MeshVariant> (*make)(const VariantArgs& args);
	};
	const std::vector<VariantEntry>& allVariants();

} // namespace prototype
