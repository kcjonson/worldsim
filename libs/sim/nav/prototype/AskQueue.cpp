#include "AskQueue.h"

#include "Clock.h"

#include <globe/Frame.h>
#include <nav/globe/NavOutlines.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <limits>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace prototype {

	using geometry::globe::groundDistanceMeters;
	using geometry::globe::NavOutline;
	using geometry::globe::PatchEdits;
	using geometry::globe::PatchReport;
	using geometry::globe::Place;
	using nav::globe::StructureOutlines;

	namespace {

		constexpr std::uint64_t kNeverCompared = std::numeric_limits<std::uint64_t>::max();

		auto contentOf(const NavOutline& wall) {
			return std::tie(wall.ring, wall.provenanceId, wall.openingId, wall.blocked, wall.holeCapable, wall.coverOnly, wall.blockerGroup);
		}
		auto contentOf(const geometry::globe::DoorPortal& door) {
			return std::tie(door.openingId, door.a, door.b, door.clearWidthMm);
		}

		// The part of a line, as shares of it, that is within a ring of convex corners made so much wider.
		std::optional<std::pair<double, double>> partInside(
			const std::vector<glm::dvec2>& ring, const glm::dvec2& from, const glm::dvec2& to, double wider
		) {
			glm::dvec2 middle(0.0);
			for (const glm::dvec2& corner : ring) {
				middle += corner / static_cast<double>(ring.size());
			}
			double begins = 0.0;
			double ends = 1.0;
			for (std::size_t at = 0; at < ring.size(); ++at) {
				const glm::dvec2 along = ring[(at + 1) % ring.size()] - ring[at];
				if (glm::length(along) == 0.0) {
					continue;
				}
				glm::dvec2 inward = glm::normalize(glm::dvec2(-along.y, along.x));
				inward = glm::dot(inward, middle - ring[at]) < 0.0 ? -inward : inward;
				const double first = glm::dot(inward, from - ring[at]) + wider;
				const double last = glm::dot(inward, to - ring[at]) + wider;
				if (first < 0.0 && last < 0.0) {
					return std::nullopt;
				}
				if (first < 0.0) {
					begins = std::max(begins, first / (first - last));
				} else if (last < 0.0) {
					ends = std::min(ends, first / (first - last));
				}
			}
			return begins < ends ? std::optional(std::pair{begins, ends}) : std::nullopt;
		}

		// The ids of what is there now: those of `before` for what is the same, and `makeNew`'s for the rest. Leaves in
		// `idsBefore` what has to go.
		template <typename Item, typename MakeNew>
		std::vector<OutlineId> keepSame(
			const std::vector<Item>& before, std::vector<OutlineId>& idsBefore, const std::vector<Item>& now, const MakeNew& makeNew
		) {
			std::vector<OutlineId> ids;
			std::vector<bool>	   isTaken(before.size(), false);
			for (const Item& item : now) {
				std::size_t same = 0;
				while (same < before.size() && (isTaken[same] || contentOf(before[same]) != contentOf(item))) {
					++same;
				}
				if (same < before.size()) {
					isTaken[same] = true;
				}
				ids.push_back(same < before.size() ? idsBefore[same] : makeNew(item));
			}
			std::vector<OutlineId> rest;
			for (std::size_t at = 0; at < before.size(); ++at) {
				if (!isTaken[at]) {
					rest.push_back(idsBefore[at]);
				}
			}
			idsBefore = std::move(rest);
			return ids;
		}

	} // namespace

	AskQueue::AskQueue(const CountryMap& map, const Play& play)
		: map(map),
		  play(play),
		  movers(play.walkers.size()),
		  heldByColonists(play.chunksBefore.begin(), play.chunksBefore.end()),
		  huts(map.country().buildings.size()) {
		for (const StructureAsk& ask : play.structures) {
			const StructureOutlines& stage = map.country().buildings[static_cast<std::size_t>(ask.building)].stages[static_cast<std::size_t>(ask.stage)];
			for (const NavOutline& wall : stage.walls) {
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
		}
	}

	void AskQueue::ask(const Requests& requests) {
		for (const std::int32_t chunk : requests.chunksForsaken) {
			heldByColonists.erase(chunk);
		}
		heldByColonists.insert(requests.chunksReached.begin(), requests.chunksReached.end());
		for (const std::uint32_t ground : requests.grounds) {
			waiting.push_back({ground, kNeverCompared});
			movers[static_cast<std::size_t>(play.grounds[ground].mover)].asked = play.grounds[ground].number;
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

	bool AskQueue::isStranded(const GroundAsk& ask) const {
		return ask.mover >= 0 && ask.number != movers[static_cast<std::size_t>(ask.mover)].asked &&
			   !std::ranges::all_of(ask.chunks, [this](std::int32_t chunk) { return heldByColonists.contains(chunk); });
	}

	void AskQueue::open(Batch& batch) {
		if (batch.token == 0) {
			batch.token = nextToken++;
		}
	}

	OutlineId AskQueue::add(const NavOutline& outline, Batch& batch) {
		open(batch);
		const OutlineId id = nextId++;
		batch.adds.push_back({id, &outline});
		flying.emplace(id, batch.token);
		return id;
	}

	void AskQueue::remove(OutlineId id, Batch& batch) {
		open(batch);
		restOn(id, batch);
		batch.removes.push_back(id);
	}

	void AskQueue::restOn(OutlineId id, Batch& batch) const {
		const auto found = flying.find(id);
		if (found != flying.end() && found->second != batch.token && std::ranges::find(batch.restsOn, found->second) == batch.restsOn.end()) {
			batch.restsOn.push_back(found->second);
		}
	}

	// Keeps what it needs to land the batch, as it is now.
	void AskQueue::close(const Batch& batch) {
		if (batch.token == 0) {
			return;
		}
		Flight& flight = flights[batch.token];
		flight = {.ids = {}, .grounds = batch.grounds, .structures = batch.structures, .restsOn = batch.restsOn};
		for (const Batch::Add& each : batch.adds) {
			flight.ids.push_back(each.id);
		}
		for (const Batch::DoorAdd& each : batch.doorAdds) {
			flight.ids.push_back(each.id);
		}
	}

	Batch AskQueue::gather(const GatherArgs& args) {
		Batch batch;
		// Before the removals, so that what a hut stands on goes with its first wall as far as the budget lets it.
		gatherStructures(args, batch);
		std::erase_if(felled, [&](Obstacle tree) {
			if (batch.counted.removals >= args.removals || (args.mayTake && !args.mayTake(tree->key.place))) {
				return false;
			}
			const auto found = obstacles.find(tree);
			remove(found->second, batch);
			obstacles.erase(found);
			++batch.counted.removals;
			return true;
		});

		std::int64_t solidBudget = args.solids;
		std::int64_t served = 0;
		std::erase_if(waiting, [&](Waiting& each) {
			const GroundAsk& ask = play.grounds[each.ground];
			if (isStranded(ask)) {
				batch.done.push_back({.kind = AskKind::Ground, .id = ask.id, .isDropped = true});
				return true;
			}
			// First, or areas with versions of their own would each have every ground tested again.
			if (args.mayTake && !args.mayTake(ask.centre)) {
				return false;
			}
			if (each.comparedWith != args.coverVersion) {
				each.comparedWith = args.coverVersion;
				const Clock::time_point begun = Clock::now();
				const bool				isCovered = args.isCovered(ask);
				tests.seconds += secondsSince(begun);
				++tests.count;
				if (isCovered) {
					noteServed(ask);
					batch.done.push_back({.kind = AskKind::Ground, .id = ask.id});
					return true;
				}
			}
			const Mover* mover = ask.mover < 0 ? nullptr : &movers[static_cast<std::size_t>(ask.mover)];
			if (mover == nullptr || (mover->isUrgent && ask.number == mover->asked)) {
				std::int64_t	   all = GatherArgs::kAll;
				const std::int64_t solidsBefore = batch.counted.solids;
				serve(ask, all, batch);
				++batch.counted.urgentGrounds;
				batch.counted.urgentSolids += batch.counted.solids - solidsBefore;
				return true;
			}
			if (args.holdGrounds && mover->served) {
				return false;
			}
			if (served == args.grounds || solidBudget == 0 || !serve(ask, solidBudget, batch)) {
				return false;
			}
			++served;
			return true;
		});
		batch.counted.grounds = static_cast<std::int64_t>(batch.grounds.size());
		batch.counted.hasStructure = !batch.structures.empty();
		close(batch);
		return batch;
	}

	void AskQueue::gatherStructures(const GatherArgs& args, Batch& batch) {
		std::erase_if(structuresAsked, [&](std::uint32_t id) {
			const StructureAsk& ask = play.structures[id];
			const Building&		building = map.country().buildings[static_cast<std::size_t>(ask.building)];
			if (args.mayTake && !args.mayTake(building.middle)) {
				return false;
			}
			open(batch);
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
			std::vector<OutlineId>	 rings =
				keepSame(before.walls, hut.rings, now.walls, [&](const NavOutline& wall) { return add(wall, batch); });
			std::vector<OutlineId> doors = keepSame(before.doors, hut.doors, now.doors, [&](const geometry::globe::DoorPortal& door) {
				const OutlineId doorId = nextId++;
				batch.doorAdds.push_back({doorId, &door});
				flying.emplace(doorId, batch.token);
				return doorId;
			});
			for (const OutlineId wall : hut.rings) {
				remove(wall, batch);
			}
			for (const OutlineId door : hut.doors) {
				restOn(door, batch);
				batch.doorRemoves.push_back(door);
			}
			hut = {.stage = ask.stage, .rings = std::move(rings), .doors = std::move(doors)};
			// This stage is there only once all of it is.
			for (const auto* ids : {&hut.rings, &hut.doors}) {
				for (const OutlineId each : *ids) {
					restOn(each, batch);
				}
			}
			batch.structures.push_back(id);
			return true;
		});
	}

	bool AskQueue::serve(const GroundAsk& ask, std::int64_t& solidBudget, Batch& batch) {
		const geometry::globe::Planet& planet = map.country().planet;
		const double				   reach = nav::globe::reachOfGroundRound(kGroundMeters);
		std::vector<Obstacle>		   found;
		map.eachObstacleNear(map.frame().toMeters(ask.centre), reach + map.country().obstacleReachMeters, [&](const nav::globe::Obstacle& each) {
			if (!gone.contains(&each) &&
				groundDistanceMeters(planet, ask.centre, each.key.place) <= reach + map.country().obstacleReachMeters) {
				if (const auto there = obstacles.find(&each); there == obstacles.end()) {
					found.push_back(&each);
				} else if (flying.contains(there->second)) {
					restOn(there->second, batch);
				}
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
			if (solidBudget == 0) {
				return false;
			}
			--solidBudget;
			++batch.counted.solids;
			obstacles.emplace(obstacle, add(obstacle->outline, batch));
		}
		for (const std::int32_t chunk : ask.chunks) {
			Water& each = water[chunk];
			if (!each.forDetailed && !each.forSparse) {
				addWater(chunk, batch);
			}
			each.forDetailed = true;
			for (const OutlineId ring : each.rings) {
				restOn(ring, batch);
			}
		}
		add(ask.outline, batch);
		batch.grounds.push_back(ask.id);
		return true;
	}

	void AskQueue::addWater(std::int32_t chunk, Batch& batch) {
		std::vector<OutlineId>& rings = water[chunk].rings;
		rings.clear();
		for (const NavOutline& ring : map.country().chunks[static_cast<std::size_t>(chunk)].water) {
			rings.push_back(add(ring, batch));
		}
	}

	void AskQueue::addSparseWater(std::int32_t chunk, Batch& batch) {
		open(batch);
		Water& each = water[chunk];
		if (!each.forDetailed) {
			addWater(chunk, batch);
		}
		each.forSparse = true;
		++batch.counted.chunks;
		close(batch);
	}

	void AskQueue::dropSparseWater(std::int32_t chunk, Batch& batch) {
		open(batch);
		Water& each = water.at(chunk);
		each.forSparse = false;
		if (!each.forDetailed) {
			for (const OutlineId ring : each.rings) {
				remove(ring, batch);
			}
			water.erase(chunk);
		}
		++batch.counted.chunks;
		close(batch);
	}

	bool AskQueue::isCoveredByGrounds(const GroundAsk& ask) const {
		constexpr double				  kSlackMeters = 0.004; // the mesh's own, kCoverSlackMillimeters
		constexpr double				  kRoundingMeters = 0.001;
		const geometry::globe::Frame	  frame(play.planet, ask.centre);
		std::vector<std::vector<glm::dvec2>> rings;
		const auto						  add = [&](const GroundAsk& ground) {
			   std::vector<glm::dvec2>& ring = rings.emplace_back();
			   for (const Place& corner : ground.outline.ring) {
				   ring.push_back(frame.toMeters(corner));
			   }
		};
		add(ask);
		double widest = 0.0;
		for (const glm::dvec2& corner : rings.front()) {
			widest = std::max(widest, glm::length(corner));
		}
		for (const std::uint32_t each : in) {
			if (groundDistanceMeters(play.planet, play.grounds[each].centre, ask.centre) < 2.0 * widest) {
				add(play.grounds[each]);
			}
		}
		// Covered if no edge, its own or another's inside it, has a part that none of the others cover.
		for (std::size_t of = 0; of < rings.size(); ++of) {
			for (std::size_t at = 0; at < rings[of].size(); ++at) {
				const glm::dvec2& from = rings[of][at];
				const glm::dvec2& to = rings[of][(at + 1) % rings[of].size()];
				const double	  length = glm::length(to - from);
				if (length == 0.0) {
					continue;
				}
				const auto own = of == 0 ? std::optional(std::pair{0.0, 1.0}) : partInside(rings.front(), from, to, -kSlackMeters);
				if (!own) {
					continue;
				}
				std::vector<std::pair<double, double>> covered;
				for (std::size_t other = 1; other < rings.size(); ++other) {
					if (other != of) {
						if (const auto part = partInside(rings[other], from, to, of == 0 ? kSlackMeters : kRoundingMeters)) {
							covered.push_back(*part);
						}
					}
				}
				std::ranges::sort(covered);
				double reached = own->first;
				for (const auto& [begins, ends] : covered) {
					if ((begins - reached) * length > kRoundingMeters) {
						break;
					}
					reached = std::max(reached, ends);
				}
				if ((own->second - reached) * length > kRoundingMeters) {
					return false;
				}
			}
		}
		return rings.size() > 1;
	}

	std::vector<Landing> AskQueue::landed(Token token) {
		const auto found = flights.find(token);
		if (found == flights.end()) {
			throw std::logic_error("a batch landed that isn't out");
		}
		const Flight& flight = found->second;
		if (std::ranges::any_of(flight.restsOn, [this](Token each) { return flights.contains(each); })) {
			throw std::logic_error("a batch landed before one it rests on");
		}
		for (const OutlineId id : flight.ids) {
			flying.erase(id);
		}
		std::vector<Landing> landings;
		for (const std::uint32_t ground : flight.grounds) {
			noteServed(play.grounds[ground]);
			landings.push_back({AskKind::Ground, ground});
			in.push_back(ground);
		}
		for (const std::uint32_t structure : flight.structures) {
			landings.push_back({AskKind::Structure, structure});
		}
		flights.erase(found);
		return landings;
	}

	void AskQueue::appendAllIn(PatchEdits& edits) const {
		for (const auto& [obstacle, id] : obstacles) {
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
		return std::ranges::any_of(waiting, [&](const Waiting& each) { return holds(each.ground); }) ||
			   std::ranges::any_of(flights, [&](const auto& each) { return std::ranges::any_of(each.second.grounds, holds); });
	}

	void RingBook::appendEdits(const Batch& batch, PatchEdits& edits) {
		for (const Batch::Add& each : batch.adds) {
			edits.adds.push_back(*each.outline);
		}
		for (const OutlineId id : batch.removes) {
			edits.removes.push_back(rings.at(id));
			rings.erase(id);
		}
		for (const Batch::DoorAdd& each : batch.doorAdds) {
			edits.doorAdds.push_back(*each.door);
		}
		for (const OutlineId id : batch.doorRemoves) {
			edits.doorRemoves.push_back(doors.at(id));
			doors.erase(id);
		}
	}

	void RingBook::landed(const Batch& batch, const PatchReport& report) {
		if (report.refused != 0 || report.added.size() < batch.adds.size() || report.doorsAdded.size() != batch.doorAdds.size()) {
			throw std::logic_error("a patch refused some of what was asked");
		}
		for (std::size_t at = 0; at < batch.adds.size(); ++at) {
			rings.emplace(batch.adds[at].id, report.added[at]);
		}
		for (std::size_t at = 0; at < batch.doorAdds.size(); ++at) {
			doors.emplace(batch.doorAdds[at].id, report.doorsAdded[at]);
		}
	}

} // namespace prototype
