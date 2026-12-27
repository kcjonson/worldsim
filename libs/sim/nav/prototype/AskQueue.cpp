#include "AskQueue.h"

#include <nav/globe/NavOutlines.h>

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace prototype {

	using geometry::globe::groundDistanceMeters;
	using geometry::globe::NavOutline;
	using geometry::globe::PatchableMesh;
	using geometry::globe::PatchEdits;
	using geometry::globe::PatchReport;
	using geometry::globe::Place;
	using geometry::nav::DoorId;
	using geometry::nav::kNoRing;
	using geometry::nav::RingId;
	using nav::globe::StructureOutlines;

	namespace {

		constexpr std::uint64_t kNeverCompared = std::numeric_limits<std::uint64_t>::max();

		auto contentOf(const NavOutline& wall) {
			return std::tie(wall.ring, wall.provenanceId, wall.openingId, wall.blocked, wall.holeCapable, wall.coverOnly, wall.blockerGroup);
		}
		auto contentOf(const geometry::globe::DoorPortal& door) {
			return std::tie(door.openingId, door.a, door.b, door.clearWidthMm);
		}

		// Moves what is the same in `before` over to `now`, and leaves in `idsBefore` what has to go.
		template <typename Item, typename Id, typename IsNew>
		void keepSame(
			const std::vector<Item>& before, std::vector<Id>& idsBefore, const std::vector<Item>& now, std::vector<Id>& ids, Id none,
			const IsNew& isNew
		) {
			std::vector<bool> isTaken(before.size(), false);
			for (std::size_t at = 0; at < now.size(); ++at) {
				std::size_t same = 0;
				while (same < before.size() && (isTaken[same] || contentOf(before[same]) != contentOf(now[at]))) {
					++same;
				}
				if (same < before.size()) {
					isTaken[same] = true;
					ids.push_back(idsBefore[same]);
				} else {
					ids.push_back(none);
					isNew(at);
				}
			}
			std::vector<Id> rest;
			for (std::size_t at = 0; at < before.size(); ++at) {
				if (!isTaken[at]) {
					rest.push_back(idsBefore[at]);
				}
			}
			idsBefore = std::move(rest);
		}

	} // namespace

	AskQueue::AskQueue(const CountryMap& map, const Play& play)
		: map(map),
		  play(play),
		  movers(static_cast<std::size_t>(play.scenario.colonists)),
		  huts(map.country().buildings.size()) {}

	void AskQueue::ask(const TickRequests& requests) {
		for (const std::uint32_t ground : requests.grounds) {
			waiting.push_back({ground, kNeverCompared});
			Mover& mover = movers[static_cast<std::size_t>(play.grounds[ground].mover)];
			mover.asked = play.grounds[ground].number;
		}
		for (std::size_t at = 0; at < requests.movers.size(); ++at) {
			Mover& mover = movers[at];
			mover.isUrgent = !mover.served || groundDistanceMeters(map.country().planet, mover.served->centre, requests.movers[at]) >=
												  kGroundMeters - kSightMeters - kRetakeMeters;
		}
		structuresAsked.insert(structuresAsked.end(), requests.structures.begin(), requests.structures.end());
	}

	void AskQueue::askBefore(std::uint32_t ground) {
		waiting.push_back({ground, kNeverCompared});
		if (const std::int32_t mover = play.grounds[ground].mover; mover >= 0) {
			movers[static_cast<std::size_t>(mover)].asked = play.grounds[ground].number;
		}
	}

	void AskQueue::noteServed(const GroundAsk& ask) {
		if (ask.mover < 0) {
			return;
		}
		Mover& mover = movers[static_cast<std::size_t>(ask.mover)];
		if (!mover.served || ask.number > mover.served->number) {
			mover.served = {.centre = ask.centre, .number = ask.number};
		}
	}

	PatchEdits AskQueue::gather(const PatchableMesh& detailed, const AskBudget& budget) {
		PatchEdits edits;
		obstaclesComing = 0;
		// Before the removals, so that what a hut stands on goes with its first wall as far as the budget lets it.
		gatherStructures(edits);
		const auto going = static_cast<std::ptrdiff_t>(std::min(budget.removals, felled.size()));
		for (auto tree = felled.begin(); tree != felled.begin() + going; ++tree) {
			const auto found = obstacles.find(*tree);
			edits.removes.push_back(found->second);
			obstacles.erase(found);
		}
		felled.erase(felled.begin(), felled.begin() + going);

		std::size_t obstacleBudget = budget.obstacles;
		std::size_t served = 0;
		std::erase_if(waiting, [&](Waiting& each) {
			const GroundAsk& ask = play.grounds[each.ground];
			if (each.comparedWith != detailed.epoch()) {
				each.comparedWith = detailed.epoch();
				if (detailed.groundCovers(ask.outline.ring)) {
					noteServed(ask);
					covered.push_back(ask.id);
					return true;
				}
			}
			const Mover* mover = ask.mover < 0 ? nullptr : &movers[static_cast<std::size_t>(ask.mover)];
			if (mover == nullptr || (mover->isUrgent && ask.number == mover->asked)) {
				std::size_t all = std::numeric_limits<std::size_t>::max();
				return serve(ask, all, edits);
			}
			if (budget.holdGrounds && mover->served) {
				return false;
			}
			if (served == budget.grounds || obstacleBudget == 0 || !serve(ask, obstacleBudget, edits)) {
				return false;
			}
			++served;
			return true;
		});
		return edits;
	}

	void AskQueue::gatherStructures(PatchEdits& edits) {
		for (const std::uint32_t id : structuresAsked) {
			const StructureAsk& ask = play.structures[id];
			const Building&		building = map.country().buildings[static_cast<std::size_t>(ask.building)];
			Hut&				hut = huts[static_cast<std::size_t>(ask.building)];
			if (hut.stage < 0) {
				for (const nav::globe::ObstacleKey& key : building.cleared) {
					const Obstacle tree = map.obstacle(key);
					gone.insert(tree);
					if (obstacles.contains(tree)) {
						felled.push_back(tree);
					}
				}
			}
			const StructureOutlines	 nothing;
			const StructureOutlines& before = hut.stage < 0 ? nothing : building.stages[static_cast<std::size_t>(hut.stage)];
			const StructureOutlines& now = building.stages[static_cast<std::size_t>(ask.stage)];
			std::vector<RingId>		 rings;
			std::vector<DoorId>		 hutDoors;
			keepSame(before.walls, hut.rings, now.walls, rings, kNoRing, [&](std::size_t at) {
				edits.adds.push_back(now.walls[at]);
				outlines.emplace_back(HutWall{ask.building, at});
			});
			keepSame(before.doors, hut.doors, now.doors, hutDoors, DoorId{}, [&](std::size_t at) {
				edits.doorAdds.push_back(now.doors[at]);
				doors.push_back({ask.building, at});
			});
			edits.removes.insert(edits.removes.end(), hut.rings.begin(), hut.rings.end());
			edits.doorRemoves.insert(edits.doorRemoves.end(), hut.doors.begin(), hut.doors.end());
			hut = {.stage = ask.stage, .rings = std::move(rings), .doors = std::move(hutDoors)};
			for (const NavOutline& wall : now.walls) {
				if (wall.provenanceId > 0 && wall.blockerGroup.empty()) {
					wallTags.insert(static_cast<std::uint64_t>(wall.provenanceId));
				}
				for (const std::int64_t blocker : wall.blockerGroup) {
					wallTags.insert(static_cast<std::uint64_t>(blocker));
				}
				if (wall.openingId != geometry::nav::kNoOpening) {
					openingTags.insert(static_cast<std::uint64_t>(wall.openingId));
				}
			}
			structuresComing.push_back(id);
		}
		structuresAsked.clear();
	}

	bool AskQueue::serve(const GroundAsk& ask, std::size_t& obstacleBudget, PatchEdits& edits) {
		const geometry::globe::Planet& planet = map.country().planet;
		const double				   reach = nav::globe::reachOfGroundRound(kGroundMeters);
		std::vector<Obstacle>		   found;
		map.eachObstacleNear(map.frame().toMeters(ask.centre), reach + map.country().obstacleReachMeters, [&](const nav::globe::Obstacle& each) {
			if (!obstacles.contains(&each) && !gone.contains(&each) &&
				groundDistanceMeters(planet, ask.centre, each.key.place) <= reach + map.country().obstacleReachMeters) {
				found.push_back(&each);
			}
		});
		std::ranges::sort(found, {}, [](Obstacle each) { return each->key; });
		for (const Obstacle obstacle : found) {
			double extent = 0.0;
			for (const Place& corner : obstacle->outline.ring) {
				extent = std::max(extent, groundDistanceMeters(planet, obstacle->key.place, corner));
			}
			if (groundDistanceMeters(planet, ask.centre, obstacle->key.place) > reach + extent) {
				continue;
			}
			if (obstacleBudget == 0) {
				return false;
			}
			--obstacleBudget;
			++obstaclesComing;
			obstacles.insert_or_assign(obstacle, kNoRing);
			outlines.emplace_back(obstacle);
			edits.adds.push_back(obstacle->outline);
		}
		for (const std::int32_t chunk : ask.chunks) {
			Water& each = water[chunk];
			if (!each.forDetailed && !each.forSparse) {
				addWater(chunk, edits);
			}
			each.forDetailed = true;
		}
		edits.adds.push_back(ask.outline);
		outlines.emplace_back(ask.id);
		coming.push_back(ask.id);
		return true;
	}

	void AskQueue::addWater(std::int32_t chunk, PatchEdits& edits) {
		water[chunk].rings.clear();
		for (const NavOutline& ring : map.country().chunks[static_cast<std::size_t>(chunk)].water) {
			edits.adds.push_back(ring);
			outlines.emplace_back(chunk);
		}
	}

	void AskQueue::addSparseWater(std::int32_t chunk, PatchEdits& edits) {
		Water& each = water[chunk];
		if (!each.forDetailed) {
			addWater(chunk, edits);
		}
		each.forSparse = true;
	}

	void AskQueue::dropSparseWater(std::int32_t chunk, PatchEdits& edits) {
		Water& each = water.at(chunk);
		each.forSparse = false;
		if (!each.forDetailed) {
			edits.removes.insert(edits.removes.end(), each.rings.begin(), each.rings.end());
			water.erase(chunk);
		}
	}

	std::vector<Landing> AskQueue::landed(const PatchReport& report) {
		if (report.added.size() != outlines.size() || report.refused != 0) {
			throw std::logic_error("a patch refused some of what was asked");
		}
		for (std::size_t at = 0; at < outlines.size(); ++at) {
			const RingId ring = report.added[at];
			if (const auto* obstacle = std::get_if<Obstacle>(&outlines[at])) {
				obstacles.at(*obstacle) = ring;
			} else if (const auto* chunk = std::get_if<std::int32_t>(&outlines[at])) {
				water.at(*chunk).rings.push_back(ring);
			} else if (const auto* wall = std::get_if<HutWall>(&outlines[at])) {
				huts[static_cast<std::size_t>(wall->hut)].rings[wall->index] = ring;
			}
		}
		for (std::size_t at = 0; at < doors.size(); ++at) {
			huts[static_cast<std::size_t>(doors[at].hut)].doors[doors[at].index] = report.doorsAdded[at];
		}
		std::vector<Landing> landings;
		for (const std::uint32_t ground : coming) {
			noteServed(play.grounds[ground]);
			landings.push_back({AskKind::Ground, ground});
			in.push_back(ground);
		}
		for (const std::uint32_t ground : covered) {
			landings.push_back({AskKind::Ground, ground});
		}
		for (const std::uint32_t structure : structuresComing) {
			landings.push_back({AskKind::Structure, structure});
		}
		outlines.clear();
		doors.clear();
		coming.clear();
		covered.clear();
		structuresComing.clear();
		return landings;
	}

	void AskQueue::appendAllIn(PatchEdits& edits) const {
		for (const auto& [obstacle, ring] : obstacles) {
			edits.adds.push_back(obstacle->outline);
		}
		for (const auto& [chunk, each] : water) {
			const std::vector<NavOutline>& rings = map.country().chunks[static_cast<std::size_t>(chunk)].water;
			edits.adds.insert(edits.adds.end(), rings.begin(), rings.end());
		}
		for (std::size_t hut = 0; hut < huts.size(); ++hut) {
			if (huts[hut].stage >= 0) {
				const StructureOutlines& now = map.country().buildings[hut].stages[static_cast<std::size_t>(huts[hut].stage)];
				edits.adds.insert(edits.adds.end(), now.walls.begin(), now.walls.end());
				edits.doorAdds.insert(edits.doorAdds.end(), now.doors.begin(), now.doors.end());
			}
		}
		for (const std::uint32_t ground : in) {
			edits.adds.push_back(play.grounds[ground].outline);
		}
	}

	bool AskQueue::isComing(const Place& place) const {
		const auto holds = [&](std::uint32_t ground) {
			return groundDistanceMeters(map.country().planet, play.grounds[ground].centre, place) <= kGroundMeters;
		};
		return std::ranges::any_of(waiting, [&](const Waiting& each) { return holds(each.ground); }) || std::ranges::any_of(coming, holds);
	}

} // namespace prototype
