#include "NavFeed.h"

#include "NavOutlines.h"

#include <cedar/utils/Log.h>
#include <globe/Frame.h>
#include <world/globe/ChunksNear.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <utility>

namespace nav::globe {

	using geometry::globe::groundDistanceMeters;
	using geometry::globe::NavOutline;
	using geometry::globe::PatchableMesh;
	using geometry::globe::PatchEdits;
	using geometry::globe::PatchReport;
	using geometry::globe::Place;
	using geometry::nav::kNoRing;
	using geometry::nav::RingId;
	using world::HoldKind;
	using world::globe::ChunkName;

	namespace {

		constexpr std::uint64_t kNeverCompared = std::numeric_limits<std::uint64_t>::max();

	} // namespace

	NavFeed::NavFeed(NavFeedArgs args)
		: args(std::move(args)) {}

	double NavFeed::holdMeters(double sightMeters) const {
		return reachOfGroundRound(sightMeters + kSightBufferMeters) + args.obstacleReachMeters + kRetakeStepMeters;
	}

	NavFeed::Ground NavFeed::groundAt(const Place& centre, double meters) const {
		const world::globe::GroundChunks& chunks = args.loader.chunks();
		Ground							  out{
									   .mover = std::nullopt,
									   .centre = centre,
									   .meters = meters,
									   .outline = groundRound(chunks.mesh().planet(), centre, meters),
									   .chunks = {},
									   .comparedWith = kNeverCompared,
		   };
		for (const world::globe::ChunkNear& chunk :
			 chunksNear(chunks, std::span(&centre, 1), reachOfGroundRound(meters) + args.obstacleReachMeters)) {
			out.chunks.push_back(chunk.name);
		}
		return out;
	}

	void NavFeed::move(MoverId id, const Place& place, double sightMeters) {
		const geometry::globe::Planet& planet = args.loader.chunks().mesh().planet();
		const auto [found, isNew] = movers.try_emplace(id);
		Mover& mover = found->second;
		if (isNew || mover.sightMeters != sightMeters || groundDistanceMeters(planet, mover.askedAt, place) >= kRetakeStepMeters) {
			mover.askedAt = place;
			mover.sightMeters = sightMeters;
			Ground ground = groundAt(place, sightMeters + kSightBufferMeters);
			ground.mover = id;
			ground.number = ++mover.asked;
			waiting.push_back(std::move(ground));
		}
		mover.isUrgent = !mover.served || groundDistanceMeters(planet, mover.served->centre, place) >=
											  mover.served->meters - mover.sightMeters - kRetakeStepMeters;
	}

	void NavFeed::remove(MoverId id) {
		movers.erase(id);
		std::erase_if(waiting, [id](const Ground& ground) { return ground.mover == id; });
		for (auto& add : coming) {
			if (auto* ground = std::get_if<Ground>(&add); ground != nullptr && ground->mover == id) {
				ground->mover.reset();
			}
		}
	}

	void NavFeed::land(const Place& drop, double meters) {
		waiting.push_front(groundAt(drop, meters));
	}

	void NavFeed::put(Obstacle obstacle) {
		changed.insert_or_assign(obstacle.key, std::move(obstacle.outline));
	}

	void NavFeed::take(const ObstacleKey& key) {
		changed.insert_or_assign(key, std::nullopt);
	}

	void NavFeed::renewWater(ChunkName name) {
		if (water.contains(name)) {
			toRenew.insert(name);
		}
	}

	bool NavFeed::isReady(const Ground& ground) const {
		return std::ranges::all_of(ground.chunks, [&](ChunkName name) {
			return args.loader.ground(name) != nullptr && args.isPlaced(name) &&
				   (!ground.mover || args.loader.isHeldBy(name, HoldKind::Mover));
		});
	}

	bool NavFeed::isStranded(const Ground& ground) const {
		if (!ground.mover) {
			return false;
		}
		// The newest waits for its chunks however long it takes, since he may have to stand until it is in.
		return ground.number != movers.at(*ground.mover).asked &&
			   !std::ranges::all_of(ground.chunks, [&](ChunkName name) { return args.loader.isHeldBy(name, HoldKind::Mover); });
	}

	bool NavFeed::isUrgent(const Ground& ground) const {
		if (!ground.mover) {
			return true;
		}
		const Mover& mover = movers.at(*ground.mover);
		return mover.isUrgent && ground.number == mover.asked;
	}

	void NavFeed::noteServed(const Ground& ground) {
		if (!ground.mover) {
			return;
		}
		Mover& mover = movers.at(*ground.mover);
		// An older one may land after a newer that couldn't wait.
		if (!mover.served || ground.number > mover.served->number) {
			mover.served = {.centre = ground.centre, .meters = ground.meters, .number = ground.number};
		}
	}

	PatchEdits NavFeed::gather(const PatchableMesh& mesh, const NavFeedBudget& budget) {
		assert(!isGathered && "the last patch hasn't landed");
		isGathered = true;
		PatchEdits edits;
		gatherChanges(budget.removals, edits);
		gatherWater(edits);
		gatherGrounds(mesh, budget, edits);
		assert(coming.size() == edits.adds.size());
		return edits;
	}

	void NavFeed::gatherChanges(std::size_t budget, PatchEdits& edits) {
		for (auto& [key, outline] : std::exchange(changed, {})) {
			const auto found = obstacles.find(key);
			if (outline) {
				// One that is there already gives way in this same patch.
				if (found != obstacles.end()) {
					edits.removes.push_back(found->second);
				}
				addObstacle(key, std::move(*outline), edits);
			} else if (found != obstacles.end()) {
				removals.push_back(found->second);
				obstacles.erase(found);
			}
		}
		const auto count = static_cast<std::ptrdiff_t>(std::min(budget, removals.size()));
		edits.removes.insert(edits.removes.end(), removals.begin(), removals.begin() + count);
		removals.erase(removals.begin(), removals.begin() + count);
	}

	void NavFeed::gatherWater(PatchEdits& edits) {
		std::erase_if(toRenew, [&](ChunkName name) {
			if (args.loader.ground(name) == nullptr) {
				return false;
			}
			std::vector<RingId>& rings = water.at(name);
			edits.removes.insert(edits.removes.end(), rings.begin(), rings.end());
			addWater(name, edits);
			return true;
		});
	}

	void NavFeed::gatherGrounds(const PatchableMesh& mesh, const NavFeedBudget& budget, PatchEdits& edits) {
		std::size_t obstacleBudget = budget.obstacles;
		std::size_t served = 0;
		std::erase_if(waiting, [&](Ground& ground) {
			if (isStranded(ground)) {
				return true;
			}
			if (ground.comparedWith != mesh.epoch()) {
				ground.comparedWith = mesh.epoch();
				if (mesh.groundCovers(ground.outline.ring)) {
					noteServed(ground);
					return true;
				}
			}
			if (!isReady(ground)) {
				return false;
			}
			if (isUrgent(ground)) {
				std::size_t all = std::numeric_limits<std::size_t>::max();
				return serve(ground, all, edits);
			}
			if (served == budget.grounds || obstacleBudget == 0 || !serve(ground, obstacleBudget, edits)) {
				return false;
			}
			++served;
			return true;
		});
	}

	bool NavFeed::serve(const Ground& ground, std::size_t& obstacleBudget, PatchEdits& edits) {
		const geometry::globe::Planet& planet = args.loader.chunks().mesh().planet();
		const double				   reach = reachOfGroundRound(ground.meters);
		std::vector<ObstacleKey>	   found;
		args.obstaclesNear(ground.centre, reach + args.obstacleReachMeters, found);
		std::erase_if(found, [&](const ObstacleKey& key) { return isIn(key); });
		std::ranges::sort(found);
		for (const ObstacleKey& key : found) {
			NavOutline outline = args.outlineOf(key);
			double	   extent = 0.0;
			for (const Place& corner : outline.ring) {
				extent = std::max(extent, groundDistanceMeters(planet, key.place, corner));
			}
			assert(extent <= args.obstacleReachMeters);
			if (groundDistanceMeters(planet, ground.centre, key.place) > reach + extent) {
				continue;
			}
			if (obstacleBudget == 0) {
				return false;
			}
			--obstacleBudget;
			addObstacle(key, std::move(outline), edits);
		}
		for (const ChunkName& name : ground.chunks) {
			if (!water.contains(name)) {
				addWater(name, edits);
			}
		}
		edits.adds.push_back(ground.outline);
		coming.emplace_back(ground);
		return true;
	}

	void NavFeed::addObstacle(const ObstacleKey& key, NavOutline outline, PatchEdits& edits) {
		obstacles.insert_or_assign(key, kNoRing);
		coming.emplace_back(key);
		edits.adds.push_back(std::move(outline));
	}

	void NavFeed::addWater(ChunkName name, PatchEdits& edits) {
		water[name].clear();
		appendChunkWater(*args.loader.ground(name), edits.adds);
		coming.resize(edits.adds.size(), name);
	}

	void NavFeed::landed(const PatchReport& report) {
		assert(isGathered && report.added.size() == coming.size());
		isGathered = false;
		for (std::size_t i = 0; i < coming.size(); ++i) {
			const RingId ring = report.added[i];
			if (const auto* key = std::get_if<ObstacleKey>(&coming[i])) {
				if (ring == kNoRing) {
					LOG_ERROR(Engine, "Nav: something solid is too wide for the mesh and isn't in it");
					obstacles.erase(*key);
				} else {
					obstacles.at(*key) = ring;
				}
			} else if (const auto* chunk = std::get_if<ChunkName>(&coming[i])) {
				if (ring == kNoRing) {
					LOG_ERROR(Engine, "Nav: water of chunk %d, %d is too wide for the mesh and isn't in it", chunk->band, chunk->number);
				} else {
					water.at(*chunk).push_back(ring);
				}
			} else if (ring == kNoRing) {
				LOG_ERROR(Engine, "Nav: a mover's ground is too wide for the mesh and isn't in it");
			} else {
				noteServed(std::get<Ground>(coming[i]));
			}
		}
		if (!report.kept.empty()) {
			LOG_ERROR(Engine, "Nav: %zu outlines couldn't be taken out of the mesh", report.kept.size());
		}
		coming.clear();
	}

	bool NavFeed::hasWork() const {
		return !changed.empty() || !removals.empty() ||
			   std::ranges::any_of(toRenew, [&](ChunkName name) { return args.loader.ground(name) != nullptr; }) ||
			   std::ranges::any_of(waiting, [&](const Ground& ground) { return isReady(ground); });
	}

	double NavFeed::shareOfStep(MoverId id, const Place& from, const Place& to) const {
		const auto mover = movers.find(id);
		if (mover == movers.end() || !mover->second.served) {
			return 0.0;
		}
		const Mover::Served&		 served = *mover->second.served;
		const geometry::globe::Frame frame(args.loader.chunks().mesh().planet(), served.centre);
		const double				 reach = std::max(0.0, served.meters - mover->second.sightMeters);
		const glm::dvec2			 start = frame.toMeters(from);
		const glm::dvec2			 end = frame.toMeters(to);
		if (glm::length(end) <= reach) {
			return 1.0;
		}
		if (glm::length(start) >= reach) {
			return glm::length(end) <= glm::length(start) ? 1.0 : 0.0;
		}
		// Where start + share * (end - start) is `reach` from the centre.
		const glm::dvec2 step = end - start;
		const double	 along = glm::dot(start, step);
		const double	 square = glm::dot(step, step);
		return (-along + std::sqrt(along * along - square * (glm::dot(start, start) - reach * reach))) / square;
	}

	bool NavFeed::isComing(const Place& place) const {
		const geometry::globe::Planet& planet = args.loader.chunks().mesh().planet();
		const auto					   holds = [&](const Ground& ground) {
			return groundDistanceMeters(planet, ground.centre, place) <= ground.meters;
		};
		return std::ranges::any_of(waiting, [&](const Ground& ground) { return !isStranded(ground) && holds(ground); }) ||
			   std::ranges::any_of(coming, [&](const auto& add) {
				   const auto* ground = std::get_if<Ground>(&add);
				   return ground != nullptr && holds(*ground);
			   });
	}

} // namespace nav::globe
