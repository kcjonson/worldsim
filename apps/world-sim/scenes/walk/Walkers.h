#pragma once

#include "WalkGround.h"
#include "WalkThings.h"

#include <assets/AssetDefinition.h>
#include <assets/figure/FigureLook.h>
#include <assets/figure/FigureMesh.h>
#include <globe/Frame.h>
#include <globe/PatchableMesh.h>
#include <globe/Place.h>
#include <nav/globe/NavFeed.h>
#include <world/rendering/FigureKey.h>
#include <world/rendering/globe/GroundCamera.h>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <future>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace world_sim::walk {

	// A colonist who only walks. His route is the nav mesh's; following it is a plain loop.
	struct Walker {
		std::string						  name;
		nav::globe::NavFeed::MoverId	  id = 0;
		world::globe::GroundKeeper::HoldId hold = 0;
		geometry::globe::MoverPosition	  at{.place = {0, 0, 0}};
		glm::dvec3						  heading{0.0}; // along the ground, on the planet's axes
		glm::dvec3						  facing{0.0};	// turning to his heading
		assets::FigureLook				  look;
		float							  legLength = 0.0F;
		float							  phase = 0.0F; // of his stride
		bool							  isWalking = false;

		std::deque<geometry::globe::Place>	goals; // to go to in turn
		std::vector<geometry::globe::Place> route;
		std::size_t							corner = 0;			   // of the route, that he is on his way to
		bool								isGoalOnRoute = false; // or it only goes as far as the ground is known
		std::uint64_t						plannedOn = 0;		   // the mesh's epoch

		// Since he was last sent off.
		geometry::globe::Place start{0, 0, 0};
		double				   walkedMeters = 0.0;
		double				   walkedSeconds = 0.0; // at the game's speed of 1
		double				   waitedSeconds = 0.0; // for ground
		double				   nearestPoleMeters = 0.0;
		double				   furthestPoleMeters = 0.0;
		std::optional<double>  lapMeters; // round the circle he was sent round, for a lap
		std::string			   stopped;	  // why he gave up, or nothing
	};

	class Walkers {
	  public:
		static constexpr double kSpeed = 2.0;  // metres a second, as in the game
		static constexpr double kSight = 30.0; // metres

		Walkers(WalkGround& ground, const std::vector<Thing>& things);
		~Walkers();
		Walkers(const Walkers&) = delete;
		Walkers& operator=(const Walkers&) = delete;

		const std::vector<Walker>& all() const { return walkers; }

		void setHouse(const House& house);

		void add(const std::string& name, const geometry::globe::Place& place);
		void bring(std::size_t who, const geometry::globe::Place& place);
		void send(std::size_t who, const geometry::globe::Place& goal);
		// Round the pole he is nearest, as far from it as he is, east about.
		void sendRoundPole(std::size_t who);

		// `seconds` of the game's time. The holds are asked for before the ground is updated, and the mesh after.
		void walk(double seconds);
		void growMesh();

		void draw(const worldview::globe::GroundCamera& camera, std::size_t who);

		// From where he was sent off to where he is: straight over the ground, or along the lap he was sent round.
		double trueMeters(const Walker& walker) const;

		std::int32_t meshTriangles() const { return triangles; }

	  private:
		void step(Walker& walker, double meters);
		void turn(Walker& walker, double seconds);
		void holdGround(Walker& walker, bool isNew);
		// Waits for the patch, if there is one: the mesh is another thread's meanwhile.
		const geometry::globe::PatchableMesh& meshNow();
		bool								  wantsPlan(const Walker& walker) const;
		void								  plan(Walker& walker);
		bool								  planTowards(Walker& walker, const geometry::globe::Place& goal);
		const assets::FigureMesh&			  meshOf(const Walker& walker, std::size_t who, float turnRadians, float pixelsPerMeter);

		WalkGround&				  ground;
		const std::vector<Thing>& things;
		geometry::globe::Planet	  planet;

		nav::globe::NavFeed						  feed;
		geometry::globe::PatchableMesh			  mesh;
		std::int32_t							  triangles = 0;
		std::future<geometry::globe::PatchReport> patch;

		std::vector<Walker>																	   walkers;
		std::uint64_t																		   ids = 0;
		const assets::AssetDefinition*														   human = nullptr;
		std::unordered_map<worldview::FigureKey, assets::FigureMesh, worldview::FigureKeyHash> figures;
	};

} // namespace world_sim::walk
