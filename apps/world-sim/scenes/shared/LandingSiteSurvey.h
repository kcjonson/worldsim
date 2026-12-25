#pragma once

// One worker per planet that finds its suggested landing sites and resolves the player's picks, so
// neither the scan nor a resolution's spawn searches, each one a visible hitch, runs on the main thread.
// The newest pick waiting is resolved next, ahead of the rest of the scan's verification; a pick replaced
// before its result is handed back is dropped. Results cross to the main thread only through take*; the
// worker reads the planet and its own copy of the provisions table, nothing else.
// docs/technical/landing-sites.md 4.3.

#include <world/planet/PlanetGround.h>
#include <worldgen/data/LatLon.h>
#include <worldgen/globe/PlanetLanding.h>

#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>
#include <vector>

namespace world_sim {

	class LandingSiteSurvey {
	  public:
		LandingSiteSurvey() = default;
		LandingSiteSurvey(const LandingSiteSurvey&) = delete;
		LandingSiteSurvey& operator=(const LandingSiteSurvey&) = delete;
		~LandingSiteSurvey();

		// Cancels any survey already running, then starts this planet's. The survey sets the query's stop
		// token and checkpoint.
		void start(
			std::shared_ptr<const worldgen::GeneratedWorld> world,
			worldgen::BiomeProvisionTable					provisions,
			worldgen::SuggestedSiteQuery					query
		);
		// True from start until the sites are ready (taken or not), and false once cancelled.
		[[nodiscard]] bool surveying() const;
		// The suggested sites, once, after the scan finishes.
		[[nodiscard]] std::optional<std::vector<worldgen::globe::Landing>> takeSites();

		// Replaces any pick not yet resolved. Ignored when no survey is running.
		void resolve(worldgen::LatLon pick);
		// True from resolve until that pick's landing is ready.
		[[nodiscard]] bool resolving() const;
		struct ResolvedPick {
			worldgen::LatLon		 pick;
			worldgen::globe::Landing landing;
		};
		// The newest pick's landing, once.
		[[nodiscard]] std::optional<ResolvedPick> takeResolved();

		// Requests stop and joins; the survey's results are dropped.
		void cancel();

	  private:
		void
		run(const std::stop_token&				 stop,
			const world::PlanetGround&			 ground,
			const worldgen::BiomeProvisionTable& provisions,
			worldgen::SuggestedSiteQuery		 query);
		void
		resolveWaitingPick(const std::stop_token& stop, const world::PlanetGround& ground, const worldgen::BiomeProvisionTable& provisions);

		mutable std::mutex									 mutex;
		std::condition_variable_any							 pickWaiting;
		bool												 scanning{false};
		std::optional<std::vector<worldgen::globe::Landing>> sites;
		std::optional<worldgen::LatLon>						 waitingPick;
		bool												 pickInProgress{false};
		std::optional<ResolvedPick>							 resolved;
		std::jthread										 worker;
	};

} // namespace world_sim
