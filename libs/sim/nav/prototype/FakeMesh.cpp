#include "FakeMesh.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace prototype {

	FakeMesh::FakeMesh(const VariantArgs& args)
		: map(args.map),
		  play(args.play),
		  budgets(args.budgets),
		  asks(args.map, args.play) {}

	std::int32_t FakeMesh::areaOf(const geometry::globe::Place& place) const {
		return metersToOther(place) >= 0.0 ? 0 : 1;
	}

	// How much nearer it is to the first building than to the second, so that each has an area of its own.
	double FakeMesh::metersToOther(const geometry::globe::Place& place) const {
		const std::vector<Building>& buildings = map.country().buildings;
		return groundDistanceMeters(play.planet, place, buildings.at(1).middle) - groundDistanceMeters(play.planet, place, buildings.at(0).middle);
	}

	// What a felled tree or a wall says of its place is a corner, so those near the line don't count.
	void FakeMesh::countStrays(std::int32_t area, const Batch& batch) {
		constexpr double kNearMeters = 8.0;
		for (const std::uint32_t each : batch.structures) {
			const Building& building = map.country().buildings[static_cast<std::size_t>(play.structures[each].building)];
			sights.strays += areaOf(building.middle) != area ? 1 : 0;
		}
		for (const OutlineId each : batch.removes) {
			const geometry::globe::Place& place = placeOf.at(each);
			sights.strays += areaOf(place) != area && std::abs(metersToOther(place)) > kNearMeters ? 1 : 0;
		}
	}

	void FakeMesh::prepare() {
		for (const std::uint32_t ground : play.groundsBefore) {
			asks.askBefore(ground);
		}
		settle();
		landings.clear();
		patches.clear();
		sights = {};
	}

	Counted FakeMesh::begin(std::int32_t area, const GatherArgs& budget) {
		GatherArgs args = budget;
		args.mayTake = [this, area](const geometry::globe::Place& place) { return areaOf(place) == area; };
		args.isCovered = [this](const GroundAsk& ask) { return asks.isCoveredByGrounds(ask); };
		args.coverVersion = newest;
		Out next{.batch = asks.gather(args), .record = {.startedAt = now, .area = area}};
		landings.insert(landings.end(), next.batch.done.begin(), next.batch.done.end());
		if (next.batch.token == 0) {
			return {};
		}
		const Counted taken = next.batch.counted;
		next.record.count(next.batch);
		for (const Batch::Add& each : next.batch.adds) {
			placeOf.emplace(each.id, each.outline->ring.front());
		}
		countStrays(area, next.batch);
		sights.removals += taken.removals;
		// Every third takes longer, so that others overtake it, but never one it holds up.
		next.record.dueAt = now + budgets.stepsFor(next.batch.counted) + (next.batch.token % 3 == 0 ? 9 : 0);
		for (const Out& each : out) {
			if (std::ranges::find(next.batch.restsOn, each.batch.token) != next.batch.restsOn.end()) {
				next.record.dueAt = std::max(next.record.dueAt, each.record.dueAt);
			}
		}
		sights.rested += next.batch.restsOn.empty() ? 0 : 1;
		out.push_back(std::move(next));

		std::array<std::int64_t, 2> inArea{};
		for (const Out& each : out) {
			++inArea[static_cast<std::size_t>(each.record.area)];
		}
		sights.mostOut = std::max(sights.mostOut, static_cast<std::int64_t>(out.size()));
		sights.mostOutInArea = std::max(sights.mostOutInArea, std::ranges::max(inArea));
		sights.mostAreas = std::max(sights.mostAreas, static_cast<std::int64_t>(std::ranges::count_if(inArea, [](auto each) { return each > 0; })));
		return taken;
	}

	void FakeMesh::land(std::size_t at) {
		const Batch& batch = out[at].batch;
		for (const Landing& landing : asks.landed(batch.token)) {
			landings.push_back(landing);
		}
		for (const Batch::Add& each : batch.adds) {
			outlines.insert(each.id);
		}
		for (const Batch::DoorAdd& each : batch.doorAdds) {
			outlines.insert(each.id);
		}
		for (const auto* removes : {&batch.removes, &batch.doorRemoves}) {
			for (const OutlineId each : *removes) {
				if (outlines.erase(each) == 0) {
					throw std::logic_error("an outline was taken out that isn't in");
				}
			}
		}
		++newest;
		++sights.landed;
		sights.landedEarly += at > 0 ? 1 : 0;
		patches.push_back(out[at].record);
		out.erase(out.begin() + static_cast<std::ptrdiff_t>(at));
	}

	void FakeMesh::beginStep(Step step, const Requests& requests) {
		now = step;
		// In the order they were begun, so that one lands after those it rests on.
		for (std::size_t at = 0; at < out.size();) {
			if (out[at].record.dueAt <= now) {
				land(at);
			} else {
				++at;
			}
		}
		asks.ask(requests);
		// One step's budget for both, and each of them first in turn.
		GatherArgs left{.grounds = budgets.grounds, .solids = budgets.solids, .removals = budgets.removals};
		for (const std::int32_t turn : {0, 1}) {
			const auto area = static_cast<std::int32_t>((step + static_cast<Step>(turn)) % 2U);
			if (std::ranges::count_if(out, [area](const Out& each) { return each.record.area == area; }) < 3) {
				const Counted taken = begin(area, left);
				left.grounds -= taken.grounds - taken.urgentGrounds;
				left.solids -= taken.solids - taken.urgentSolids;
				left.removals -= taken.removals;
			}
		}
	}

	void FakeMesh::askRoute(const RouteRequest& route) {
		waiting.push_back({.route = route.id, .dueAt = now + 6, .version = newest});
	}

	void FakeMesh::takeAnswers(std::vector<RouteReply>& answers) {
		std::erase_if(waiting, [&](const Answer& each) {
			if (each.dueAt > now) {
				return false;
			}
			answers.push_back({.id = each.route, .version = each.version, .begunOn = each.version});
			sights.oldAnswers += each.version < newest ? 1 : 0;
			return true;
		});
	}

	void FakeMesh::settle() {
		while (!out.empty()) {
			land(0);
		}
		while (asks.hasWork()) {
			begin(0, {});
			begin(1, {});
			while (!out.empty()) {
				land(0);
			}
		}
	}

	std::string FakeMesh::validate() const {
		geometry::globe::PatchEdits all;
		asks.appendAllIn(all);
		const std::size_t wanted = all.adds.size() + all.doorAdds.size();
		return outlines.size() == wanted ? "" : std::to_string(outlines.size()) + " outlines, not " + std::to_string(wanted);
	}

} // namespace prototype
