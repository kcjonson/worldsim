#include "ChunkMaker.h"

#include <cedar/utils/Log.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <exception>
#include <optional>
#include <utility>

namespace world_sim::walk {

	namespace {

		constexpr int kThreads = 3;

		// How near a chunk comes to the middle of the view, or nothing when none of it is in view. A few points of its border
		// are enough to tell.
		std::optional<double> metersFromMiddle(
			const world::globe::GroundChunks&	  chunks,
			world::globe::ChunkName				  name,
			const worldview::globe::GroundCamera& camera
		) {
			constexpr int	 kPoints = 8;
			constexpr double kSlackMeters = 4.0;
			const auto		 west = chunks.westSide(name);
			const auto		 east = chunks.eastSide(name);
			glm::dvec2		 low(1e18);
			glm::dvec2		 high(-1e18);
			for (const std::int64_t row : {chunks.firstRow(name.band), chunks.lastRow(name.band)}) {
				const auto		   line = chunks.mesh().row(row);
				const std::int64_t first = west.nearestPoint(line.points());
				const std::int64_t last = east.nearestPoint(line.points());
				for (int i = 0; i <= kPoints; ++i) {
					const glm::dvec2 at = camera.metersTo(line.spot(line.wrapped(first + (last - first) * i / kPoints)));
					low = glm::min(low, at);
					high = glm::max(high, at);
				}
			}
			const glm::dvec2 half = camera.viewport() / (2.0 * camera.pixelsPerMeter()) + kSlackMeters;
			if (low.x >= half.x || low.y >= half.y || high.x <= -half.x || high.y <= -half.y) {
				return std::nullopt;
			}
			return glm::length(glm::max(glm::max(low, -high), 0.0));
		}

	} // namespace

	ChunkMaker::ChunkMaker(WalkPlanet planet, const world::grove::CanopyCover& canopy)
		: ground(std::move(planet)),
		  canopy(canopy) {
		for (int i = 0; i < kThreads; ++i) {
			threads.emplace_back([this](const std::stop_token& stop) { work(stop); });
		}
	}

	ChunkMaker::~ChunkMaker() {
		for (std::jthread& thread : threads) {
			thread.request_stop();
		}
	}

	std::vector<world::globe::ChunkName> ChunkMaker::inView(const worldview::globe::GroundCamera& camera) const {
		const world::globe::GroundChunks& chunks = *ground.chunks;
		struct Seen {
			ChunkName name;
			double	  meters = 0.0;
		};
		std::vector<Seen> seen{{.name = chunks.chunkAt(geometry::globe::placeToward(ground.planet(), camera.up()))}};
		// Outward from the middle, through chunks that are in view themselves.
		for (std::size_t i = 0; i < seen.size(); ++i) {
			for (const ChunkName& next : chunks.neighbours(seen[i].name)) {
				if (std::ranges::find(seen, next, &Seen::name) != seen.end()) {
					continue;
				}
				if (const std::optional<double> meters = metersFromMiddle(chunks, next, camera)) {
					seen.push_back({.name = next, .meters = *meters});
				}
			}
		}
		std::ranges::stable_sort(seen, {}, &Seen::meters);
		std::vector<ChunkName> out;
		for (const Seen& each : seen) {
			out.push_back(each.name);
		}
		return out;
	}

	std::vector<std::shared_ptr<const worldview::globe::ChunkPicture>> ChunkMaker::pictures(const std::vector<ChunkName>& now) {
		std::vector<Picture>  out;
		const std::lock_guard lock(guard);
		if (now != wanted) {
			wanted = now;
			std::map<ChunkName, std::vector<ChunkName>> beside;
			std::set<ChunkName>							near(now.begin(), now.end());
			for (const ChunkName& name : now) {
				const auto known = neighbours.find(name);
				beside[name] = known != neighbours.end() ? known->second : ground.chunks->neighbours(name);
				near.insert(beside[name].begin(), beside[name].end());
			}
			neighbours = std::move(beside);
			std::erase_if(grounds, [&](const auto& entry) { return !near.contains(entry.first); });
			std::erase_if(made, [&](const auto& entry) { return !near.contains(entry.first); });
			wake.notify_all();
		}
		for (const ChunkName& name : now) {
			if (const auto found = made.find(name); found != made.end()) {
				out.push_back(found->second);
			}
		}
		return out;
	}

	std::map<world::globe::ChunkName, std::string> ChunkMaker::failures() {
		const std::lock_guard lock(guard);
		return failed;
	}

	bool ChunkMaker::takeTask(Task& task) {
		for (const ChunkName& name : wanted) {
			if (made.contains(name) || picturesInHand.contains(name)) {
				continue;
			}
			std::vector<ChunkName> needed = neighbours[name];
			needed.insert(needed.begin(), name);
			std::vector<Ground> ready;
			for (const ChunkName& each : needed) {
				if (const auto found = grounds.find(each); found != grounds.end()) {
					ready.push_back(found->second);
				} else if (!groundsInHand.contains(each)) {
					groundsInHand.insert(each);
					task = {.name = each};
					return true;
				}
			}
			if (ready.size() == needed.size()) {
				picturesInHand.insert(name);
				task = {.name = name, .isPicture = true, .grounds = std::move(ready)};
				return true;
			}
		}
		return false;
	}

	void ChunkMaker::work(const std::stop_token& stop) {
		std::unique_lock lock(guard);
		while (!stop.stop_requested()) {
			Task task;
			if (!wake.wait(lock, stop, [&] { return takeTask(task); })) {
				return;
			}
			lock.unlock();
			Ground		newGround;
			Picture		newPicture;
			std::string failure;
			try {
				if (task.isPicture) {
					std::vector<const world::globe::ChunkGround*> beside;
					for (std::size_t i = 1; i < task.grounds.size(); ++i) {
						beside.push_back(task.grounds[i].get());
					}
					newPicture = std::make_shared<worldview::globe::ChunkPicture>(worldview::globe::makeChunkPicture(
						{.chunks = *ground.chunks,
						 .planet = *ground.biomes,
						 .ground = *task.grounds.front(),
						 .neighbours = beside,
						 .rivers = ground.rivers,
						 .canopy = canopy}
					));
				} else {
					newGround = std::make_shared<world::globe::ChunkGround>(world::globe::makeChunkGround(
						{.chunks = *ground.chunks, .planet = *ground.biomes, .water = ground.water, .name = task.name}
					));
				}
			} catch (const std::exception& error) {
				failure = error.what();
				LOG_ERROR(World, "Walk: chunk %d, %d can't be made: %s", task.name.band, task.name.number, failure.c_str());
			}
			lock.lock();
			if (newPicture) {
				picturesInHand.erase(task.name);
				made[task.name] = std::move(newPicture);
			} else if (newGround) {
				groundsInHand.erase(task.name);
				grounds[task.name] = std::move(newGround);
			} else {
				failed[task.name] = std::move(failure); // and left in hand, so that it isn't tried over and over
			}
			wake.notify_all();
		}
	}

} // namespace world_sim::walk
