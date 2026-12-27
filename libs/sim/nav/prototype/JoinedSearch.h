#pragma once

#include "KindSearch.h"
#include "Seam.h"

#include <globe/Place.h>
#include <globe/PlainVector.h>
#include <globe/SpaceGrid.h>
#include <nav/PathQuery.h>

#include <algorithm>
#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

// An animal's way over two meshes that share nothing: from its start to its goal by gates (Seam.h), with a leg on one mesh
// between each two. A leg is a way the game's own search finds. One on the sparse mesh counts only if it keeps clear of every
// solid the detailed mesh was given, and then it may as well run over detailed ground, so that open ground needs one leg and
// no gate.
//
// Which legs are worth a search is worked out as it goes, by a search over the gates that takes a straight line for a leg
// until it has tried it. That search is let off with a way at most JoinedArgs::within times as long as the best through any
// gates there are. It looks first at the gates near the way over sparse ground, then at all that a shorter way could go
// through, and says there is no way only when it has every gate there is. Then each bend at a gate is pulled in. "Gates" are
// the places to turn round solids too.

namespace prototype {

	struct JoinedArgs {
		geometry::globe::Place start;
		geometry::globe::Place goal;
		std::int64_t		   radiusMillimeters = 0;
		double				   within = 1.1;
		bool				   isFromStart = false; // legs into the goal are searched for from their start only
		// RouteRequest::isHopeless: the goal stands for one in a large pocket, and finding no way has to cost what it does on one
		// mesh, which floods all the ground there is. Here a look round the goal's own small pocket would end it.
		bool spendsAsOneMesh = false;
	};

	// What it reads. All of it has to stay as it is while a step runs, and the seam to be fresh.
	struct JoinedGround {
		std::uint64_t				version = 0;
		TwoMeshes					meshes;
		const Seam&					seam;
		geometry::nav::BeliefFilter belief; // an animal's, over detailed ground
	};

	// Where each mesh changed. Solids that came or went are among the detailed mesh's, on its ground or off it.
	struct GroundChanges {
		std::array<std::vector<geometry::globe::SpaceBox>, 2> on;

		bool isEmpty() const { return on[kSparse].empty() && on[kDetailed].empty(); }
	};

	class JoinedSearch {
	  public:
		explicit JoinedSearch(const JoinedArgs& args)
			: args(args) {}

		// Does no more than `most` work, as the path search counts it, and returns how much it did. However the work is divided, the
		// answer is the same.
		std::int64_t step(const JoinedGround& ground, std::int64_t most);

		bool isEnded() const { return state.isEnded; }
		// Whether its answer is settled, and only work is still to be paid for, and the version that settled it.
		bool		  isDone() const { return state.isDone; }
		std::uint64_t doneOn() const { return state.doneOn; }

		// Once it has ended. Nothing where there is no way.
		const std::vector<geometry::globe::Place>& waypoints() const { return state.way; }
		double									   lengthMeters() const { return state.lengthMeters; }

		std::int64_t  expansions() const { return state.expansions; }
		std::uint64_t begunOn() const { return state.begunOn; }
		std::uint32_t restarts() const { return restartCount; }

		// Whether something changed where it has read, or may have. While it runs, it has to start again then.
		bool hasRead(const GroundChanges& changes) const;
		// Whether something changed by the way it found.
		bool isCrossedBy(const GroundChanges& changes, const geometry::globe::Planet& planet) const;

		void restart();

	  private:
		static constexpr std::int32_t kStart = 0;
		static constexpr std::int32_t kGoal = 1;
		static constexpr double		  kFar = std::numeric_limits<double>::infinity();

		// The way from a place to the goal over another, by straight lines.
		struct Offer {
			double		 through = 0.0;
			std::int32_t target = -1;

			auto operator<=>(const Offer&) const = default;
		};
		struct Node {
			geometry::globe::Place		  place;
			geometry::globe::PlainVector3 spot;
			Footing						  on;
			double						  toGoal = 0.0;
			// The triangles its walker can reach and some beside them, ascending, once a search from here has run dry.
			std::array<std::optional<std::vector<std::int32_t>>, 2> pocket;

			// Of one round of the search over the gates.
			double				 best = kFar;
			std::int32_t		 from = -1;
			Layer				 by = kSparse;
			std::vector<Offer>	 offers; // the next few, the least first
			std::size_t			 nextOffer = 0;
			std::optional<Offer> lastOffered;
			bool				 isAllOffered = false;
		};

		struct LegName {
			std::int32_t lesser = -1;
			std::int32_t greater = -1;
			Layer		 layer = kSparse;

			auto operator<=>(const LegName&) const = default;
		};
		struct Leg {
			bool								isUsable = false;
			double								length = 0.0; // of a way a solid is in, too, and nothing where there is none
			std::vector<geometry::globe::Place> points;		  // from the lesser to the greater
		};

		enum class Purpose : std::uint8_t {
			Direct,	 // from start to goal over sparse ground, before anything else
			Between, // two gates, or a gate and an end
			Pocket,	 // from the goal, to learn what can be reached from there
			Bend,	 // past a gate, to pull the way in
			Flood,	 // again what is known to lead nowhere, for JoinedArgs::spendsAsOneMesh
		};
		struct Running {
			geometry::globe::KindSearch				 search;
			Purpose									 purpose = Purpose::Direct;
			Layer									 layer = kSparse;
			std::int32_t							 from = -1;
			std::int32_t							 to = -1;
			std::int64_t							 goalSidePhase = 0;
			std::optional<geometry::globe::SpaceBox> readIn;	// round the triangles it has read
			std::size_t								 boxed = 0; // how many of them so far
		};

		struct Entry {
			enum class What : std::uint8_t { Arrive, Offer, Detailed };

			double		 key = 0.0;
			What		 what = What::Arrive;
			std::int32_t node = -1;
			std::int32_t other = -1;   // where it arrives from, or what a detailed leg goes to
			double		 length = 0.0; // to the node, and an old one if that has changed since
			Layer		 by = kSparse;

			auto order() const { return std::tuple(key, what, node, other, length, by); }
			bool operator>(const Entry& entry) const { return order() > entry.order(); }
		};

		struct Stretch {
			std::int32_t from = -1;
			std::int32_t to = -1;
			Layer		 by = kSparse;
		};

		// A search from the start's side that ran dry.
		struct Flood {
			Layer		 layer = kSparse;
			std::int32_t from = -1;
			std::int64_t expansions = 0;
			std::int64_t triangles = 0;
		};

		struct State {
			bool		  isBegun = false;
			bool		  isDone = false; // and once its work is paid for, it has ended
			bool		  isEnded = false;
			std::uint64_t begunOn = 0;
			std::uint64_t doneOn = 0;
			std::uint64_t seen = 0; // the version its last step read
			std::int64_t  owed = 0; // work done and not paid for, in kParts to one
			std::int64_t  expansions = 0;

			// One for each leg, for each look for gates, and for each few metres along a leg that solids are looked for.
			std::array<std::vector<geometry::globe::SpaceBox>, 2>	readIn;
			std::array<std::optional<geometry::globe::SpaceBox>, 2> readRound; // all of those

			std::vector<Node>		  nodes;
			std::vector<std::int32_t> groups; // groupsOf the nodes
			std::map<LegName, Leg>	  legs;
			std::optional<Running>	  running;

			std::vector<Entry> queue;			  // a heap
			double			   leastLength = 0.0; // of any way: that over sparse ground with no solid in its way
			double			   reach = 0.0;		  // every gate by which a way could be no longer than this is among the nodes
			std::size_t		   gatesIn = 0;

			double				 bestLength = kFar;
			std::vector<Stretch> best;

			std::optional<Flood> flood;			  // the largest
			double				 floodsFor = 0.0; // so many expansions in all, once it is known that there is no way

			bool								isBending = false;
			std::vector<geometry::globe::Place> way;
			std::vector<std::size_t>			bends; // which of its places are gates, ascending
			std::size_t							nextBend = 0;
			int									bendTry = 0;
			double								lengthMeters = 0.0;
		};

		void begin(const JoinedGround& ground);
		void advance(const JoinedGround& ground, std::int64_t most);

		void owe(std::int64_t parts) { state.owed += parts; }
		void readBox(Layer layer, const geometry::globe::SpaceBox& box);
		void readAlong(Layer layer, const std::vector<geometry::globe::PlainVector3>& way);

		void					  addNode(const JoinedGround& ground, const geometry::globe::Place& place, const Footing& on);
		void					  addGates(const JoinedGround& ground, std::vector<Gate> gates);
		std::vector<std::int32_t> groupsOf(const TwoMeshes& meshes) const;

		void startLeg(const JoinedGround& ground, Purpose purpose, Layer layer, std::int32_t from, std::int32_t to);
		void runLeg(const JoinedGround& ground, std::int64_t most);
		void endLeg(const JoinedGround& ground);
		bool isUsable(const JoinedGround& ground, const Running& leg, const std::vector<geometry::globe::Place>& points);
		void learnPocket(const Running& leg, std::int32_t node);
		bool isShutIn(const JoinedGround& ground, std::int32_t node);
		bool comesByRim(const JoinedGround& ground, const std::vector<std::int32_t>& pocket);

		void lookAlong(const JoinedGround& ground, const std::vector<geometry::globe::Place>& way);
		void widen(const JoinedGround& ground);
		void beginRound();
		void push(const Entry& entry);
		void advanceRound(const JoinedGround& ground);
		void endRound(const JoinedGround& ground);
		void arrive(const Entry& entry);
		void pushOffer(std::int32_t node);
		void refill(std::int32_t node);
		bool mayTry(const TwoMeshes& meshes, std::int32_t from, std::int32_t to, Layer layer) const;
		void follow(const JoinedGround& ground, std::int32_t from, std::int32_t to, Layer layer);
		void tryLeg(const JoinedGround& ground, std::int32_t from, std::int32_t to, Layer layer);
		void conclude(const JoinedGround& ground);
		void advanceFloods(const JoinedGround& ground);
		void finish(const JoinedGround& ground);
		void advanceBends(const JoinedGround& ground);
		void endBend(bool isShorter, const std::vector<geometry::globe::Place>& points);

		static bool isGate(std::int32_t node) { return node > kGoal; }
		double		width() const { return 2.0 * static_cast<double>(args.radiusMillimeters); }

		Node&		at(std::int32_t node) { return state.nodes[static_cast<std::size_t>(node)]; }
		const Node& at(std::int32_t node) const { return state.nodes[static_cast<std::size_t>(node)]; }

		static LegName nameOf(std::int32_t from, std::int32_t to, Layer layer) { return {std::min(from, to), std::max(from, to), layer}; }

		JoinedArgs	  args;
		std::uint32_t restartCount = 0;
		State		  state;
	};

} // namespace prototype
