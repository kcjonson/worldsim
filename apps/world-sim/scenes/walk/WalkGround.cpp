#include "WalkGround.h"

#include <cedar/utils/Log.h>
#include <world/chunk/ChunkHold.h>
#include <world/chunk/ChunkJobs.h>
#include <world/globe/ChunksNear.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <exception>
#include <utility>

namespace world_sim::walk {

	namespace {

		// A picture needs every neighbour of its chunk, and one that shows by a corner may have some a whole chunk away. The
		// largest, a third of a pole's band, is about 900 m across.
		constexpr double kTakeMeters = 900.0;
		constexpr double kKeepMeters = 1400.0;

		// Pictures are made and sent to the graphics card this far ahead of the view.
		constexpr double kPictureMeters = 60.0;
		constexpr double kPictureSeconds = 2.0;

		// Beside a pole, east and west turn the view about it, through all that is as near the pole as its corners. This is how
		// far those can be, or 0 for a view without a pole in it. It changes only with the zoom: a hold whose reach changed is
		// looked for again.
		double turnMeters(const worldview::globe::GroundCamera& camera) {
			const glm::dvec3 pole{0.0, 0.0, std::copysign(1.0, camera.directionAt({0.0, 0.0}).z)};
			const glm::dvec2 half = camera.viewport() / (2.0 * camera.pixelsPerMeter());
			const glm::dvec2 at = glm::abs(camera.metersTo(pole));
			return at.x < half.x && at.y < half.y ? std::hypot(half.x, 2.0 * half.y) : 0.0;
		}

		std::vector<geometry::globe::Place> cornersOf(const geometry::globe::Planet& planet, const worldview::globe::GroundCamera& camera) {
			const glm::dvec2					half = camera.viewport() / (2.0 * camera.pixelsPerMeter());
			std::vector<geometry::globe::Place> out;
			for (const glm::dvec2& corner : {glm::dvec2(-1.0, -1.0), glm::dvec2(1.0, -1.0), glm::dvec2(1.0, 1.0), glm::dvec2(-1.0, 1.0)}) {
				out.push_back(geometry::globe::placeToward(planet, camera.directionAt(corner * half)));
			}
			return out;
		}

	} // namespace

	WalkGround::WalkGround(WalkPlanet planet, const world::grove::CanopyCover& canopy)
		: ground(std::make_shared<const WalkPlanet>(std::move(planet))),
		  canopy(canopy),
		  chunks(ground->chunks, [planet = ground](ChunkName name) {
			  return world::globe::makeChunkGround(
				  {.chunks = *planet->chunks, .planet = *planet->biomes, .water = planet->water, .name = name}
			  );
		  }) {}

	WalkGround::~WalkGround() {
		for (const auto& [name, making] : made) {
			chunks.jobs().cancel(making.job);
		}
	}

	void WalkGround::look(const worldview::globe::GroundCamera& camera, const glm::dvec2& metersPerSecond) {
		corners = cornersOf(ground->planet(), camera);
		speed = metersPerSecond;
		pictureMeters = std::max(kPictureMeters, turnMeters(camera));
		world::globe::GroundAsk ask{
			.kind = world::HoldKind::View,
			.outline = corners,
			.takeMeters = kTakeMeters + pictureMeters,
			.keepMeters = kKeepMeters + pictureMeters,
			.metersPerSecond = metersPerSecond,
		};
		if (view) {
			chunks.move(*view, std::move(ask));
		} else {
			view = chunks.hold(std::move(ask));
		}
	}

	void WalkGround::update() {
		chunks.update();
		const auto near = world::globe::chunksNear(
			*ground->chunks, corners, pictureMeters, {.meters = speed * kPictureSeconds, .marginMeters = kPictureMeters}
		);
		// What it shows, before what it is about to.
		wanted.clear();
		for (const bool isShown : {true, false}) {
			for (const world::globe::ChunkNear& chunk : near) {
				if ((chunk.meters == 0.0) == isShown) {
					wanted.push_back(chunk.name);
				}
			}
		}
		std::erase_if(made, [&](auto& entry) {
			const bool isWanted = std::ranges::find(wanted, entry.first) != wanted.end();
			if (!isWanted) {
				chunks.jobs().cancel(entry.second.job);
			}
			return !isWanted;
		});
		for (const ChunkName& name : wanted) {
			askForPicture(name);
		}
	}

	void WalkGround::askForPicture(ChunkName name) {
		if (failed.contains(name)) {
			return;
		}
		const auto found = made.find(name);
		if (found != made.end()) {
			Making& making = found->second;
			if (making.picture == nullptr && making.job.done()) {
				try {
					making.picture = making.job.take();
				} catch (const std::exception& error) {
					LOG_ERROR(World, "Walk: chunk %d, %d can't be drawn: %s", name.band, name.number, error.what());
					failed[name] = error.what();
				}
				making.job = {};
			}
			return;
		}
		std::vector<std::shared_ptr<const world::globe::ChunkGround>> grounds{chunks.ground(name)};
		if (grounds.front() == nullptr) {
			return;
		}
		for (const ChunkName& beside : ground->chunks->neighbours(name)) {
			grounds.push_back(chunks.ground(beside));
			if (grounds.back() == nullptr) {
				return;
			}
		}
		made[name].job =
			chunks.jobs().submit<Picture>(world::ChunkJobPriority::View, [planet = ground, canopy = canopy, grounds = std::move(grounds)] {
				std::vector<const world::globe::ChunkGround*> beside;
				for (std::size_t i = 1; i < grounds.size(); ++i) {
					beside.push_back(grounds[i].get());
				}
				return std::make_shared<const worldview::globe::ChunkPicture>(worldview::globe::makeChunkPicture(
					{.chunks = *planet->chunks,
					 .planet = *planet->biomes,
					 .ground = *grounds.front(),
					 .neighbours = beside,
					 .rivers = planet->rivers,
					 .canopy = canopy}
				));
			});
	}

	std::vector<world::globe::ChunkName> WalkGround::inView(const worldview::globe::GroundCamera& camera) const {
		std::vector<ChunkName> out;
		for (const world::globe::ChunkNear& chunk : world::globe::chunksNear(*ground->chunks, cornersOf(ground->planet(), camera), 0.0)) {
			out.push_back(chunk.name);
		}
		return out;
	}

	std::vector<WalkGround::Picture> WalkGround::pictures(const std::vector<ChunkName>& names) const {
		std::vector<Picture> out;
		for (const ChunkName& name : names) {
			if (const auto found = made.find(name); found != made.end() && found->second.picture != nullptr) {
				out.push_back(found->second.picture);
			}
		}
		return out;
	}

	std::vector<WalkGround::Picture> WalkGround::pictures() const {
		return pictures(wanted);
	}

	std::map<world::globe::ChunkName, std::string> WalkGround::failures() const {
		std::map<ChunkName, std::string> out = chunks.failures();
		out.insert(failed.begin(), failed.end());
		return out;
	}

} // namespace world_sim::walk
