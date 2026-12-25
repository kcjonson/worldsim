#include "scenes/shared/LandingSiteSurvey.h"

#include <globe/Place.h>
#include <world/globe/GroundChunks.h>
#include <world/planet/LandingSearch.h>

#include <utility>

namespace world_sim {

	LandingSiteSurvey::~LandingSiteSurvey() {
		cancel();
	}

	void LandingSiteSurvey::start(
		std::shared_ptr<const worldgen::GeneratedWorld> world,
		worldgen::BiomeProvisionTable					provisions,
		worldgen::SuggestedSiteQuery					query
	) {
		cancel();
		{
			const std::scoped_lock lock(mutex);
			scanning = true;
		}
		worker = std::jthread([this, world = std::move(world), provisions = std::move(provisions), query = std::move(query)](
								  const std::stop_token& stop
							  ) mutable {
			const auto				  planet = geometry::globe::Planet::ofRadiusMeters(world->derived.planetRadiusMeters);
			const world::PlanetGround ground(world, std::make_shared<const world::globe::GroundChunks>(planet));
			run(stop, ground, provisions, std::move(query));
		});
	}

	bool LandingSiteSurvey::surveying() const {
		const std::scoped_lock lock(mutex);
		return scanning;
	}

	std::optional<std::vector<worldgen::globe::Landing>> LandingSiteSurvey::takeSites() {
		const std::scoped_lock lock(mutex);
		return std::exchange(sites, std::nullopt);
	}

	void LandingSiteSurvey::resolve(worldgen::LatLon pick) {
		if (!worker.joinable()) {
			return;
		}
		{
			const std::scoped_lock lock(mutex);
			waitingPick = pick;
			resolved.reset();
		}
		pickWaiting.notify_one();
	}

	bool LandingSiteSurvey::resolving() const {
		const std::scoped_lock lock(mutex);
		return waitingPick.has_value() || pickInProgress;
	}

	std::optional<LandingSiteSurvey::ResolvedPick> LandingSiteSurvey::takeResolved() {
		const std::scoped_lock lock(mutex);
		return std::exchange(resolved, std::nullopt);
	}

	void LandingSiteSurvey::cancel() {
		if (worker.joinable()) {
			worker.request_stop();
			worker.join();
		}
		const std::scoped_lock lock(mutex);
		scanning = false;
		sites.reset();
		waitingPick.reset();
		pickInProgress = false;
		resolved.reset();
	}

	void LandingSiteSurvey::run(
		const std::stop_token&				 stop,
		const world::PlanetGround&			 ground,
		const worldgen::BiomeProvisionTable& provisions,
		worldgen::SuggestedSiteQuery		 query
	) {
		query.stopToken = stop;
		query.checkpoint = [&] {
			resolveWaitingPick(stop, ground, provisions);
		};
		std::vector<worldgen::globe::Landing> found = world::findSuggestedLandings(ground, provisions, query);
		{
			const std::scoped_lock lock(mutex);
			if (!stop.stop_requested()) {
				sites = std::move(found);
			}
			scanning = false;
		}

		while (true) {
			{
				std::unique_lock lock(mutex);
				if (!pickWaiting.wait(lock, stop, [this] { return waitingPick.has_value(); })) {
					return;
				}
			}
			resolveWaitingPick(stop, ground, provisions);
		}
	}

	void LandingSiteSurvey::resolveWaitingPick(
		const std::stop_token&				 stop,
		const world::PlanetGround&			 ground,
		const worldgen::BiomeProvisionTable& provisions
	) {
		worldgen::LatLon pick;
		{
			const std::scoped_lock lock(mutex);
			if (!waitingPick) {
				return;
			}
			pick = *waitingPick;
			waitingPick.reset();
			pickInProgress = true;
		}
		worldgen::globe::Landing landing = world::resolveLanding(
			ground, provisions, geometry::globe::placeAtLatitudeLongitude(ground.water().planet(), pick.latDeg, pick.lonDeg), stop
		);
		const std::scoped_lock lock(mutex);
		pickInProgress = false;
		if (!waitingPick) {
			resolved = ResolvedPick{pick, std::move(landing)};
		}
	}

} // namespace world_sim
