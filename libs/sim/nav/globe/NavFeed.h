#pragma once

#include <globe/PatchableMesh.h>
#include <globe/Place.h>
#include <world/globe/ChunkLoader.h>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <variant>
#include <vector>

// Grows the round planet's nav mesh round its movers, from the chunks a ChunkLoader keeps (docs/technical/world-coordinates.md
// sections 6 and 9), by the rules NavigationSystem.h sets out for the flat one:
//   - Ground is where a mover has been, as far as he sees and a little more. Nothing else brings any in, but a landing.
//   - It goes in once every chunk it needs is made, has its things placed, and is held by a mover. With it, or before it,
//     go the water of those chunks and everything solid that stands on it.
//   - Nothing leaves but what leaves the world. A chunk that is dropped and made again is the same, and its water stays.
//
// It neither owns the mesh nor patches it. Each tick `gather` says what to change, and once PatchableMesh::applyPatch has
// done so, on whatever thread, `landed` tells what came of it. The two take turns.

namespace nav::globe {

	// What tells one thing on the ground from another, whichever chunk holds it and however often that is made. `kind` is
	// the caller's own number.
	struct ObstacleKey {
		geometry::globe::Place place;
		std::int64_t		   kind = 0;

		auto operator<=>(const ObstacleKey&) const = default;
	};

	// Something solid: an outline round its place, and the tag its triangles take.
	struct Obstacle {
		ObstacleKey					key;
		geometry::globe::NavOutline outline;
	};

	// How much goes in or out in a tick. What a mover can't wait for is outside all of it.
	struct NavFeedBudget {
		std::size_t grounds = 1;
		std::size_t obstacles = 32;
		std::size_t removals = 128;

		static constexpr NavFeedBudget unlimited() {
			constexpr std::size_t kAll = std::numeric_limits<std::size_t>::max();
			return {.grounds = kAll, .obstacles = kAll, .removals = kAll};
		}
	};

	struct NavFeedArgs {
		const world::globe::ChunkLoader& loader;

		// Adds the key of everything solid placed within `meters` of a place, in any order. More does no harm. Only asked where
		// every chunk is ready.
		using ObstaclesNear = std::function<void(const geometry::globe::Place& middle, double meters, std::vector<ObstacleKey>& out)>;
		ObstaclesNear obstaclesNear;

		// The outline of one of those. Never asked for one that is in the mesh.
		std::function<geometry::globe::NavOutline(const ObstacleKey&)> outlineOf;

		// Whether a made chunk's things have been placed.
		std::function<bool(world::globe::ChunkName)> isPlaced;

		// How far an obstacle's outline can be from its place.
		double obstacleReachMeters = 0.0;
	};

	class NavFeed {
	  public:
		using MoverId = std::uint64_t; // the caller's own

		// Ground is meshed this much further than a mover sees, and asked for again each time he has gone this far.
		static constexpr double kSightBufferMeters = 16.0;
		static constexpr double kRetakeStepMeters = 4.0;

		explicit NavFeed(NavFeedArgs args);

		// Where a mover is now and how far he sees, each tick. A new one is added.
		void move(MoverId mover, const geometry::globe::Place& place, double sightMeters);
		// Whoever is added under the same id later starts afresh.
		void remove(MoverId mover);

		// How far round himself a mover has to hold chunks for his ground to go in.
		double holdMeters(double sightMeters) const;

		// Ground for a crew that saw it as they came down, the once.
		void land(const geometry::globe::Place& drop, double meters);

		// Something that appeared, moved, or changed its shape, and something that went. What obstaclesNear finds needs no
		// `put`.
		void put(Obstacle obstacle);
		void take(const ObstacleKey& key);

		// The chunk's ground was made again and isn't what it was: its water is changed for the new, in one patch.
		void renewWater(world::globe::ChunkName name);

		geometry::globe::PatchEdits gather(const geometry::globe::PatchableMesh& mesh, const NavFeedBudget& budget = {});
		void						landed(const geometry::globe::PatchReport& report);

		// Whether another gather could bring something in as things are.
		bool hasWork() const;

		// How much of a mover's step from one place to another he may take without seeing past the mesh, from 0 to 1. One whose
		// first ground isn't in yet has to stand.
		double shareOfStep(MoverId mover, const geometry::globe::Place& from, const geometry::globe::Place& to) const;

		// Whether ground at a place is on its way in.
		bool isComing(const geometry::globe::Place& place) const;

		bool isIn(const ObstacleKey& key) const { return obstacles.contains(key); }

	  private:
		struct Ground {
			std::optional<MoverId>				 mover; // none for a landing, or once he is removed
			geometry::globe::Place				 centre{0, 0, 0};
			double								 meters = 0.0;
			std::uint64_t						 number = 0; // of all this mover's
			geometry::globe::NavOutline			 outline;
			std::vector<world::globe::ChunkName> chunks;		   // all it needs
			std::uint64_t						 comparedWith = 0; // the mesh's epoch when it was last found not to be ground already
		};

		struct Mover {
			geometry::globe::Place askedAt{0, 0, 0};
			double				   sightMeters = 0.0;
			std::uint64_t		   asked = 0;
			bool				   isUrgent = true; // what he sees is nearly at the end of what is meshed

			// The newest of his that is in the mesh.
			struct Served {
				geometry::globe::Place centre{0, 0, 0};
				double				   meters = 0.0;
				std::uint64_t		   number = 0;
			};
			std::optional<Served> served;
		};

		Ground groundAt(const geometry::globe::Place& centre, double meters) const;
		bool   isReady(const Ground& ground) const;
		bool   isStranded(const Ground& ground) const;
		bool   isUrgent(const Ground& ground) const;
		void   noteServed(const Ground& ground);

		void gatherChanges(std::size_t budget, geometry::globe::PatchEdits& edits);
		void gatherWater(geometry::globe::PatchEdits& edits);
		void gatherGrounds(const geometry::globe::PatchableMesh& mesh, const NavFeedBudget& budget, geometry::globe::PatchEdits& edits);
		// Whether all of it went. What doesn't fit the budget waits, and the ground goes with the last of it.
		bool serve(const Ground& ground, std::size_t& obstacleBudget, geometry::globe::PatchEdits& edits);
		void addObstacle(const ObstacleKey& key, geometry::globe::NavOutline outline, geometry::globe::PatchEdits& edits);
		void addWater(world::globe::ChunkName name, geometry::globe::PatchEdits& edits);

		NavFeedArgs args;

		std::map<MoverId, Mover> movers;
		std::deque<Ground>		 waiting; // in the order they were asked for

		// What is in the mesh, or in the patch that was gathered.
		std::map<world::globe::ChunkName, std::vector<geometry::nav::RingId>> water;
		std::map<ObstacleKey, geometry::nav::RingId>						  obstacles;

		std::map<ObstacleKey, std::optional<geometry::globe::NavOutline>> changed; // nothing for one that went
		std::vector<geometry::nav::RingId>								  removals;
		std::set<world::globe::ChunkName>								  toRenew;

		// What each outline of the gathered patch is, until it has landed.
		std::vector<std::variant<ObstacleKey, world::globe::ChunkName, Ground>> coming;
		bool																	isGathered = false;
	};

} // namespace nav::globe
