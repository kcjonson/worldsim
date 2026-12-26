#include "NavFeed.h"

#include "NavOutlines.h"

#include <cedar/utils/Log.h>
#include <globe/Frame.h>
#include <globe/PathQuery.h>
#include <world/globe/ChunksNear.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <tuple>
#include <utility>

namespace nav::globe {

	using geometry::globe::DoorPortal;
	using geometry::globe::groundDistanceMeters;
	using geometry::globe::NavOutline;
	using geometry::globe::PatchableMesh;
	using geometry::globe::PatchEdits;
	using geometry::globe::PatchReport;
	using geometry::globe::Place;
	using geometry::globe::SpaceBox;
	using geometry::nav::DoorId;
	using geometry::nav::kNoRing;
	using geometry::nav::RingId;
	using world::HoldKind;
	using world::globe::ChunkName;

	namespace {

		constexpr std::uint64_t kNeverCompared = std::numeric_limits<std::uint64_t>::max();

		// All that tells one wall from another. It is the one that points to it that must last.
		auto contentOf(const NavOutline& wall) {
			return std::tie(
				wall.ring, wall.provenanceId, wall.openingId, wall.blocked, wall.holeCapable, wall.coverOnly, wall.blockerGroup
			);
		}
		auto contentOf(const DoorPortal& door) {
			return std::tie(door.openingId, door.a, door.b, door.clearWidthMm);
		}

		// What is in the mesh by what it is, to be had back by whatever is the same.
		template <typename Item, typename Id>
		class Kept {
		  public:
			struct Entry {
				const Item* item;
				Id			id;
			};

			void add(const Item& item, Id id) { entries.emplace(contentOf(item), Entry{&item, id}); }

			std::optional<Id> take(const Item& item) {
				const auto found = entries.find(contentOf(item));
				if (found == entries.end()) {
					return std::nullopt;
				}
				const Id id = found->second.id;
				entries.erase(found);
				return id;
			}

			const auto& rest() const { return entries; }

		  private:
			std::multimap<decltype(contentOf(std::declval<const Item&>())), Entry> entries;
		};

	} // namespace

	NavFeed::NavFeed(NavFeedArgs args)
		: args(std::move(args)) {}

	double NavFeed::holdMeters(double sightMeters) const {
		return reachOfGroundRound(sightMeters + kSightBufferMeters) + args.obstacleReachMeters() + kRetakeStepMeters;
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
			 chunksNear(chunks, std::span(&centre, 1), reachOfGroundRound(meters) + args.obstacleReachMeters())) {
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
		changed.insert_or_assign(obstacle.key, ObstacleChange{.outline = std::move(obstacle.outline)});
	}

	void NavFeed::take(const ObstacleKey& key) {
		changed.insert_or_assign(key, ObstacleChange{});
	}

	void NavFeed::takeAtOnce(const ObstacleKey& key) {
		changed.insert_or_assign(key, ObstacleChange{.isAtOnce = true});
	}

	void NavFeed::putStructure(StructureId structure, StructureOutlines outlines) {
		changedStructures.insert_or_assign(structure, std::move(outlines));
	}

	void NavFeed::takeStructure(StructureId structure) {
		changedStructures.insert_or_assign(structure, StructureOutlines{});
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
		gatherStructures(edits);
		gatherWater(edits);
		gatherGrounds(mesh, budget, edits);
		assert(coming.size() == edits.adds.size() && comingDoors.size() == edits.doorAdds.size());
		noteClosed(mesh, edits);
		return edits;
	}

	void NavFeed::gatherStructures(PatchEdits& edits) {
		std::map<StructureId, Structure> before;
		Kept<NavOutline, RingId>		 walls;
		Kept<DoorPortal, DoorId>		 doors;
		for (const auto& [id, outlines] : changedStructures) {
			auto found = structures.extract(id);
			if (found.empty()) {
				continue;
			}
			const Structure& old = before.insert(std::move(found)).position->second;
			for (std::size_t at = 0; at < old.rings.size(); ++at) {
				if (old.rings[at] != kNoRing) {
					walls.add(old.outlines.walls[at], old.rings[at]);
				}
			}
			for (std::size_t at = 0; at < old.doors.size(); ++at) {
				doors.add(old.outlines.doors[at], old.doors[at]);
			}
		}
		for (auto& [id, outlines] : std::exchange(changedStructures, {})) {
			if (outlines.walls.empty() && outlines.doors.empty()) {
				continue;
			}
			Structure& now = structures[id];
			now.outlines = std::move(outlines);
			for (const NavOutline& wall : now.outlines.walls) {
				const std::optional<RingId> same = walls.take(wall);
				if (!same) {
					coming.emplace_back(Wall{id, now.rings.size()});
					edits.adds.push_back(wall);
				}
				now.rings.push_back(same.value_or(kNoRing));
			}
			for (const DoorPortal& door : now.outlines.doors) {
				const std::optional<DoorId> same = doors.take(door);
				if (!same) {
					comingDoors.push_back({id, now.doors.size()});
					edits.doorAdds.push_back(door);
				}
				now.doors.push_back(same.value_or(DoorId{}));
			}
		}
		for (const auto& [content, wall] : walls.rest()) {
			edits.removes.push_back(wall.id);
		}
		for (const auto& [content, door] : doors.rest()) {
			edits.doorRemoves.push_back(door.id);
			// Whoever went by it may not fit what is there now.
			closing.push_back({door.item->a, door.item->b});
		}
		matters = matters || !walls.rest().empty() || !doors.rest().empty() || !edits.doorAdds.empty();
	}

	void NavFeed::noteClosed(const PatchableMesh& mesh, const PatchEdits& edits) {
		for (std::size_t at = 0; at < edits.adds.size(); ++at) {
			const NavOutline& outline = edits.adds[at];
			// Ground comes with things on it that close nothing.
			const bool isClosing =
				outline.blocked && !outline.coverOnly && !mesh.trianglesNear(boxRound(mesh.globe(), outline.ring)).empty();
			if (isClosing) {
				closing.push_back(outline.ring);
			}
			matters = matters || isClosing || !std::holds_alternative<ObstacleKey>(coming[at]);
		}
	}

	void NavFeed::gatherChanges(std::size_t budget, PatchEdits& edits) {
		for (auto& [key, change] : std::exchange(changed, {})) {
			const auto found = obstacles.find(key);
			if (change.outline) {
				// One that is there already gives way in this same patch.
				if (found != obstacles.end()) {
					edits.removes.push_back(found->second);
				}
				addObstacle(key, std::move(*change.outline), edits);
			} else if (found != obstacles.end()) {
				(change.isAtOnce ? edits.removes : removals).push_back(found->second);
				obstacles.erase(found);
				obstacleChanges[key] = false;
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
			matters = true;
			return true;
		});
	}

	void NavFeed::gatherGrounds(const PatchableMesh& mesh, const NavFeedBudget& budget, PatchEdits& edits) {
		std::size_t obstacleBudget = budget.obstacles;
		std::size_t served = 0;
		std::erase_if(waiting, [&](Ground& ground) {
			if (isStranded(ground)) {
				++groundsDropped;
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
			// Nobody's first ground waits.
			if (budget.holdGrounds && movers.at(*ground.mover).served) {
				return false;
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
		const double				   obstacleReach = args.obstacleReachMeters();
		std::vector<ObstacleKey>	   found;
		args.obstaclesNear(ground.centre, reach + obstacleReach, found);
		std::erase_if(found, [&](const ObstacleKey& key) { return isIn(key); });
		std::ranges::sort(found);
		for (const ObstacleKey& key : found) {
			NavOutline outline = args.outlineOf(key);
			double	   extent = 0.0;
			for (const Place& corner : outline.ring) {
				extent = std::max(extent, groundDistanceMeters(planet, key.place, corner));
			}
			assert(extent <= obstacleReach);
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
				obstacleChanges[*key] = ring != kNoRing;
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
			} else if (const auto* wall = std::get_if<Wall>(&coming[i])) {
				if (ring == kNoRing) {
					LOG_ERROR(Engine, "Nav: a wall is too wide for the mesh and isn't in it");
				}
				structures.at(wall->structure).rings[wall->index] = ring;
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
		for (std::size_t i = 0; i < comingDoors.size(); ++i) {
			structures.at(comingDoors[i].structure).doors[comingDoors[i].index] = report.doorsAdded[i];
		}
		comingDoors.clear();

		if (std::exchange(matters, false)) {
			++patchesThatMatter;
			closed = std::move(closing);
		}
		closing.clear();
		landedBoxes.insert(landedBoxes.end(), report.changedGround.begin(), report.changedGround.end());
		if (landedBoxes.size() > kMostLandedBoxes) {
			SpaceBox all = landedBoxes.front();
			for (const SpaceBox& box : landedBoxes) {
				all = all.with(box);
			}
			landedBoxes.assign(1, all);
		}
	}

	std::optional<RingId> NavFeed::ringOf(const ObstacleKey& key) const {
		const auto found = obstacles.find(key);
		return found != obstacles.end() && found->second != kNoRing ? std::optional(found->second) : std::nullopt;
	}

	std::optional<RingId> NavFeed::ringAt(const Place& place) const {
		const auto first = obstacles.lower_bound({place, std::numeric_limits<std::int64_t>::min()});
		return first != obstacles.end() && first->first.place == place && first->second != kNoRing ? std::optional(first->second)
																								   : std::nullopt;
	}

	bool NavFeed::staysOpen(std::span<const Place> restOfRoute, double radiusMeters) const {
		return std::ranges::none_of(closed, [&](const std::vector<Place>& outline) {
			return passesWithin(args.loader.chunks().mesh().planet(), restOfRoute, outline, radiusMeters);
		});
	}

	bool NavFeed::hasWork() const {
		return !changed.empty() || !removals.empty() || !changedStructures.empty() ||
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

	bool NavFeed::isServed(const Place& place) const {
		const geometry::globe::Planet& planet = args.loader.chunks().mesh().planet();
		return std::ranges::any_of(movers, [&](const auto& each) {
			const std::optional<Mover::Served>& served = each.second.served;
			return served && groundDistanceMeters(planet, served->centre, place) <= served->meters;
		});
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
