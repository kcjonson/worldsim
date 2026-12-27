#include "JoinedSearch.h"

#include <globe/Spots.h>
#include <nav/RouteQueue.h>

#include <glm/vec3.hpp>

#include <cmath>
#include <functional>
#include <iterator>
#include <set>
#include <span>
#include <unordered_map>
#include <utility>

namespace prototype {

	using geometry::globe::KindSearch;
	using geometry::globe::Place;
	using geometry::globe::Planet;
	using geometry::globe::PlainVector3;
	using geometry::globe::SearchArgs;
	using geometry::globe::SpaceBox;
	using geometry::globe::SpotLine;
	using geometry::nav::SearchProgress;

	namespace {

		// What work is counted in: one is an expansion of the path search, about 0.44 us. What the rest costs by it are guesses, to
		// be measured.
		constexpr std::int64_t kParts = 16;
		constexpr std::int64_t kPartsForSolidEdge = 4;
		constexpr std::int64_t kPartsForGate = 8;
		constexpr std::int64_t kPartsForEntry = 4;
		constexpr std::int64_t kPartsForLookup = 2;

		constexpr double	  kBesideMillimeters = 8'000.0; // how far from the way over sparse ground a gate is tried first
		constexpr double	  kReachMillimeters = 10'000.0;
		constexpr double	  kWidening = 4.0;
		constexpr std::size_t kOffersAtOnce = 64;

		constexpr int	 kMostBendTries = 5;
		constexpr double kLeastCutMillimeters = 250.0;
		constexpr double kStraightMillimeters = 5.0;

		bool holds(const std::vector<std::int32_t>& ascending, std::int32_t id) {
			return std::ranges::binary_search(ascending, id);
		}

		// So much of the way from one place to another.
		Place along(const Planet& planet, const PlainVector3& from, const PlainVector3& to, double millimeters) {
			const PlainVector3 way = to - from;
			const PlainVector3 spot = from + way * (millimeters / lengthOf(way));
			return placeToward(planet, glm::dvec3(spot.x, spot.y, spot.z));
		}

		std::vector<PlainVector3> spotsOf(const Planet& planet, const std::vector<Place>& places) {
			std::vector<PlainVector3> spots;
			spots.reserve(places.size());
			for (const Place& place : places) {
				spots.push_back(spotOf(planet, place));
			}
			return spots;
		}

		bool meetsAny(const SpaceBox& box, const std::vector<SpaceBox>& others) {
			return std::ranges::any_of(others, [&](const SpaceBox& other) { return other.meets(box); });
		}

	} // namespace

	// ---- What it has read

	void JoinedSearch::readBox(Layer layer, const SpaceBox& box) {
		std::optional<SpaceBox>& all = state.readIn[layer];
		all = all ? all->with(box) : box;
	}

	bool JoinedSearch::hasRead(const GroundChanges& changes) const {
		return std::ranges::any_of(kLayers, [&](Layer layer) {
			return state.readIn[layer] && meetsAny(*state.readIn[layer], changes.on[layer]);
		});
	}

	bool JoinedSearch::isCrossedBy(const GroundChanges& changes, const Planet& planet) const {
		if (state.way.empty()) {
			return hasRead(changes);
		}
		bool isCrossed = false;
		for (std::size_t place = 1; place < state.way.size() && !isCrossed; ++place) {
			const SpotLine line{spotOf(planet, state.way[place - 1]), spotOf(planet, state.way[place])};
			forEachBoxAlong(line, static_cast<double>(args.radiusMillimeters), [&](const SpaceBox& box) {
				isCrossed = isCrossed || meetsAny(box, changes.on[kSparse]) || meetsAny(box, changes.on[kDetailed]);
			});
		}
		return isCrossed;
	}

	void JoinedSearch::restart() {
		const std::int64_t owed = state.owed;
		state = State{};
		state.owed = owed;
		++restartCount;
	}

	// ---- Nodes: the start, the goal, and the gates it has taken in

	void JoinedSearch::addNode(const JoinedGround& ground, const Place& place, const Footing& on) {
		const PlainVector3 spot = spotOf(ground.meshes.detailed.globe(), place);
		for (const Layer layer : kLayers) {
			readBox(layer, boxAt(ground.meshes.detailed.globe(), directionOf(place)));
			if (on[layer] >= 0) {
				readBox(layer, ground.meshes.on(layer).boxOf(on[layer]));
			}
		}
		state.nodes.push_back({.place = place, .spot = spot, .on = on});
	}

	void JoinedSearch::addGates(const JoinedGround& ground, std::vector<Gate> gates) {
		std::set<Place> taken;
		for (const Node& node : state.nodes) {
			taken.insert(node.place);
		}
		// The order of the seam hangs on how it came about.
		std::ranges::sort(gates, {}, &Gate::place);
		for (const Gate& gate : gates) {
			if (taken.insert(gate.place).second) {
				addNode(ground, gate.place, gate.on);
				state.nodes.back().toGoal = lengthOf(gate.spot - at(kGoal).spot);
			}
		}
		owe(static_cast<std::int64_t>(gates.size()) * kPartsForGate);
		state.groups = groupsOf(ground.meshes);
	}

	// Which nodes can reach which on each mesh, by its labels, whatever numbers those have.
	std::vector<std::int32_t> JoinedSearch::groupsOf(const TwoMeshes& meshes) const {
		std::vector<std::int32_t> groups;
		for (const Layer layer : kLayers) {
			std::unordered_map<geometry::nav::ComponentLabel, std::int32_t> firstWith;
			for (std::size_t node = 0; node < state.nodes.size(); ++node) {
				const std::int32_t triangle = state.nodes[node].on[layer];
				groups.push_back(
					triangle < 0 ? -1 : firstWith.emplace(meshes.on(layer).components().label(triangle), static_cast<std::int32_t>(node)).first->second
				);
			}
		}
		return groups;
	}

	// ---- Steps

	std::int64_t JoinedSearch::step(const JoinedGround& ground, std::int64_t most) {
		if (state.isBegun && state.seen != ground.version) {
			// Labels are of whole meshes, so ground far from all it has read can change them.
			owe(static_cast<std::int64_t>(state.nodes.size()) * kPartsForLookup);
			if (groupsOf(ground.meshes) != state.groups) {
				restart();
			}
		}
		state.seen = ground.version;
		std::int64_t left = most;
		while (!state.isEnded) {
			const std::int64_t paid = std::min(state.owed / kParts, left);
			state.owed -= paid * kParts;
			left -= paid;
			if (state.owed >= kParts) {
				break;
			}
			if (state.isDone) {
				state.isEnded = true;
			} else if (left <= 0) {
				break;
			} else if (state.isBegun) {
				advance(ground, left);
			} else {
				begin(ground);
			}
		}
		return most - left;
	}

	void JoinedSearch::begin(const JoinedGround& ground) {
		state.isBegun = true;
		state.begunOn = ground.version;
		for (const Place& place : {args.start, args.goal}) {
			addNode(ground, place, footingOf(ground.meshes, place, ground.belief));
			owe(kParts);
		}
		at(kStart).toGoal = lengthOf(at(kStart).spot - at(kGoal).spot);
		state.groups = groupsOf(ground.meshes);
		if (!ground.seam.mayReach(ground.meshes, at(kStart).on, at(kGoal).on)) {
			state.isDone = true;
		} else if (mayTry(ground.meshes, kStart, kGoal, kSparse)) {
			startLeg(ground, Purpose::Direct, kSparse, kStart, kGoal);
		} else {
			widen(ground);
		}
	}

	void JoinedSearch::advance(const JoinedGround& ground, std::int64_t most) {
		if (state.running) {
			runLeg(ground, most);
		} else if (state.isBending) {
			advanceBends(ground);
		} else {
			advanceRound(ground);
		}
	}

	// ---- Legs

	void JoinedSearch::startLeg(const JoinedGround& ground, Purpose purpose, Layer layer, std::int32_t from, std::int32_t to) {
		SearchArgs search{.start = at(from).place, .goals = {at(to).place}, .agentRadiusMm = args.radiusMillimeters};
		if (purpose == Purpose::Pocket || (args.isFromStart && to == kGoal)) {
			search.goalSidePhase = 0;
		}
		if (layer == kDetailed) {
			search.belief = geometry::nav::copyBelief(ground.belief);
		}
		const std::int64_t goalSidePhase = search.goalSidePhase;
		state.running.emplace(
			Running{.search = KindSearch(std::move(search)), .purpose = purpose, .layer = layer, .from = from, .to = to, .goalSidePhase = goalSidePhase}
		);
	}

	void JoinedSearch::runLeg(const JoinedGround& ground, std::int64_t most) {
		Running&					   leg = *state.running;
		const geometry::globe::KindMesh& mesh = ground.meshes.on(leg.layer);
		const std::int64_t			   before = leg.search.work();
		const SearchProgress		   progress =
			leg.search.step(mesh.view(), static_cast<std::uint32_t>(std::min<std::int64_t>(most, nav::kRouteQuantum)));
		owe((leg.search.work() - before) * kParts);
		// Now, while the mesh is as it was read.
		const std::span<const std::int32_t> read = leg.search.touchedTriangles();
		for (; leg.boxed < read.size(); ++leg.boxed) {
			readBox(leg.layer, mesh.boxOf(read[leg.boxed]));
		}
		if (progress != SearchProgress::Running) {
			endLeg(ground);
		}
	}

	void JoinedSearch::endLeg(const JoinedGround& ground) {
		const Running leg = std::move(*std::exchange(state.running, std::nullopt));
		state.expansions += leg.search.expansions();
		const bool isFound = leg.search.progress() == SearchProgress::Found;
		Leg		   made;
		if (isFound) {
			auto result = leg.search.result();
			made.length = result.cost;
			made.points = std::move(result.points);
			made.isUsable = true;
		}
		if (isFound && leg.layer == kSparse) {
			const std::vector<PlainVector3> spots = spotsOf(ground.meshes.sparse.globe(), made.points);
			std::int64_t					looked = 0;
			made.isUsable = ground.meshes.solids.isClear(spots, static_cast<double>(args.radiusMillimeters), looked);
			owe(looked * kPartsForSolidEdge);
			for (std::size_t place = 1; place < spots.size(); ++place) {
				forEachBoxAlong(SpotLine{spots[place - 1], spots[place]}, static_cast<double>(args.radiusMillimeters), [&](const SpaceBox& box) {
					readBox(kDetailed, box);
				});
			}
		}
		if (leg.purpose == Purpose::Bend) {
			endBend(made.isUsable, made.points);
			return;
		}
		if (leg.purpose == Purpose::Pocket) {
			// Where it did get out, by squeezing out of the triangle the goal is in, nothing is learnt.
			if (!isFound) {
				learnPocket(leg, leg.from);
			}
			if (isShutIn(ground, kGoal)) {
				conclude();
			}
			return;
		}

		const std::vector<Place> way = made.points;
		if (leg.from > leg.to) {
			std::ranges::reverse(made.points);
		}
		const Leg& kept = state.legs.insert_or_assign(nameOf(leg.from, leg.to, leg.layer), std::move(made)).first->second;
		if (leg.purpose == Purpose::Direct) {
			if (kept.isUsable) {
				// No way is shorter: solids only make them longer.
				state.bestLength = kept.length;
				state.best.assign(1, Stretch{.from = kStart, .to = kGoal, .by = kSparse});
				conclude();
			} else if (isFound) {
				state.leastLength = kept.length;
				lookAlong(ground, way);
			} else {
				widen(ground);
			}
			return;
		}

		if (!isFound) {
			const bool isGoalSideDry = leg.search.expansions() < leg.goalSidePhase;
			learnPocket(leg, isGoalSideDry ? leg.to : leg.from);
			const std::int32_t dry = isGoalSideDry ? leg.to : leg.from;
			if ((dry == kStart || dry == kGoal) && isShutIn(ground, dry)) {
				conclude();
				return;
			}
			if (leg.to == kGoal && leg.layer == kDetailed && !at(kGoal).pocket[kDetailed]) {
				// Or every gate that is no nearer would be tried.
				startLeg(ground, Purpose::Pocket, kDetailed, kGoal, leg.from);
			}
		}
		follow(ground, leg.from, leg.to, leg.layer);
	}

	void JoinedSearch::learnPocket(const Running& leg, std::int32_t node) {
		const std::span<const std::int32_t> read = leg.search.touchedTriangles();
		std::vector<std::int32_t>			pocket(read.begin(), read.end());
		std::ranges::sort(pocket);
		// Every search reads the triangles of both its ends first, and this one never got to the other.
		std::erase(pocket, at(node == leg.from ? leg.to : leg.from).on[leg.layer]);
		owe(static_cast<std::int64_t>(pocket.size()) * kPartsForLookup);
		at(node).pocket[leg.layer] = std::move(pocket);
	}

	// Whether the start or the goal is on detailed ground that a walker can't get off by any gate, nor to the other end.
	bool JoinedSearch::isShutIn(const JoinedGround& ground, std::int32_t node) {
		const auto& pocket = at(node).pocket[kDetailed];
		const Node& other = at(node == kStart ? kGoal : kStart);
		if (!pocket || (other.on[kDetailed] >= 0 && holds(*pocket, other.on[kDetailed]))) {
			return false;
		}
		bool hasGate = false;
		ground.seam.each([&](const Gate& gate) { hasGate = hasGate || holds(*pocket, gate.on[kDetailed]); });
		owe(static_cast<std::int64_t>(ground.seam.gateCount()) * kPartsForLookup);
		return !hasGate;
	}

	// ---- Which gates

	void JoinedSearch::lookAlong(const JoinedGround& ground, const std::vector<Place>& way) {
		std::vector<Gate>				beside;
		const std::vector<PlainVector3> spots = spotsOf(ground.meshes.sparse.globe(), way);
		for (std::size_t place = 1; place < spots.size(); ++place) {
			const SpotLine line{spots[place - 1], spots[place]};
			forEachBoxAlong(line, kBesideMillimeters, [&](const SpaceBox& box) {
				readBox(kDetailed, box);
				ground.seam.eachNear(box, [&](const Gate& gate) {
					if (line.distanceTo(gate.spot) <= kBesideMillimeters) {
						beside.push_back(gate);
					}
				});
			});
		}
		addGates(ground, std::move(beside));
		state.gatesIn = state.nodes.size() - 2;
		beginRound();
	}

	// Takes in the gates of a longer way, or ends with what there is once it has them all.
	void JoinedSearch::widen(const JoinedGround& ground) {
		if (state.gatesIn == ground.seam.gateCount() && state.reach > 0.0) {
			conclude();
			return;
		}
		const double straight = at(kStart).toGoal;
		if (state.bestLength < kFar) {
			state.reach = std::max(state.reach, state.bestLength / kWithin + 1'000.0);
		} else if (state.reach == 0.0) {
			state.reach = std::max(straight, state.leastLength) * kWithin + kReachMillimeters;
		} else {
			state.reach = straight + (state.reach - straight) * kWidening;
		}
		const PlainVector3 middle = (at(kStart).spot + at(kGoal).spot) * 0.5;
		const double	   half = state.reach / 2.0 + 1.0;
		const SpaceBox	   box{wholeOf(middle - half - 1.0), wholeOf(middle + half + 1.0)};
		readBox(kDetailed, box);
		std::vector<Gate> within;
		std::int64_t	  looked = 0;
		ground.seam.eachNear(box, [&](const Gate& gate) {
			++looked;
			if (lengthOf(gate.spot - at(kStart).spot) + lengthOf(gate.spot - at(kGoal).spot) <= state.reach) {
				within.push_back(gate);
			}
		});
		owe(looked);
		state.gatesIn = within.size();
		addGates(ground, std::move(within));
		beginRound();
	}

	// ---- A round of the search over the gates it has, which keeps the legs of the rounds before

	void JoinedSearch::beginRound() {
		for (Node& node : state.nodes) {
			node.best = kFar;
			node.from = -1;
		}
		state.queue.clear();
		push({.key = 0.0, .what = Entry::What::Arrive, .node = kStart, .length = 0.0});
	}

	void JoinedSearch::push(const Entry& entry) {
		state.queue.push_back(entry);
		std::ranges::push_heap(state.queue, std::greater<>());
	}

	void JoinedSearch::advanceRound(const JoinedGround& ground) {
		// What is left leads to no way shorter than one kWithin-th of the least key.
		if (state.queue.empty() || state.queue.front().key >= state.bestLength) {
			endRound(ground);
			return;
		}
		owe(kPartsForEntry);
		std::ranges::pop_heap(state.queue, std::greater<>());
		const Entry entry = state.queue.back();
		state.queue.pop_back();
		if (entry.what == Entry::What::Arrive) {
			arrive(entry);
			return;
		}
		Node& node = at(entry.node);
		if (entry.length != node.best) {
			return; // it has been reached by a shorter way since, and all of this was asked again
		}
		if (entry.what == Entry::What::Detailed) {
			tryLeg(ground, entry.node, entry.other, kDetailed);
			return;
		}
		const std::int32_t target = node.offers[node.nextOffer++].target;
		pushOffer(entry.node);
		for (const Layer layer : kLayers) {
			if (mayTry(ground.meshes, entry.node, target, layer)) {
				tryLeg(ground, entry.node, target, layer);
				return;
			}
		}
	}

	void JoinedSearch::arrive(const Entry& entry) {
		Node& node = at(entry.node);
		if (entry.length >= node.best) {
			return;
		}
		node.best = entry.length;
		node.from = entry.other;
		node.by = entry.by;
		if (entry.node == kGoal) {
			if (node.best < state.bestLength) {
				state.bestLength = node.best;
				state.best.clear();
				for (std::int32_t to = kGoal; to != kStart; to = at(to).from) {
					state.best.push_back({.from = at(to).from, .to = to, .by = at(to).by});
				}
				std::ranges::reverse(state.best);
			}
			return;
		}
		node.offers.clear();
		node.nextOffer = 0;
		node.lastOffered.reset();
		node.isAllOffered = false;
		pushOffer(entry.node);
	}

	void JoinedSearch::pushOffer(std::int32_t of) {
		Node& node = at(of);
		if (node.nextOffer == node.offers.size() && !node.isAllOffered) {
			refill(of);
		}
		if (node.nextOffer < node.offers.size() && node.best + node.offers[node.nextOffer].through < state.bestLength) {
			push(
				{.key = node.best + kWithin * node.offers[node.nextOffer].through, .what = Entry::What::Offer, .node = of, .length = node.best}
			);
		}
	}

	void JoinedSearch::refill(std::int32_t of) {
		Node&			   node = at(of);
		std::vector<Offer> all;
		for (std::int32_t target = 0; target < static_cast<std::int32_t>(state.nodes.size()); ++target) {
			if (target == of || target == kStart) {
				continue;
			}
			const Offer offer{.through = lengthOf(at(target).spot - node.spot) + at(target).toGoal, .target = target};
			if (!node.lastOffered || *node.lastOffered < offer) {
				all.push_back(offer);
			}
		}
		owe(static_cast<std::int64_t>(state.nodes.size()));
		node.isAllOffered = all.size() <= kOffersAtOnce;
		const std::size_t count = std::min(all.size(), kOffersAtOnce);
		std::ranges::partial_sort(all, all.begin() + static_cast<std::ptrdiff_t>(count));
		all.resize(count);
		if (!all.empty()) {
			node.lastOffered = all.back();
		}
		node.offers = std::move(all);
		node.nextOffer = 0;
	}

	bool JoinedSearch::mayTry(const TwoMeshes& meshes, std::int32_t from, std::int32_t to, Layer layer) const {
		const Node&		   one = at(from);
		const Node&		   other = at(to);
		const std::int32_t here = one.on[layer];
		const std::int32_t there = other.on[layer];
		return here >= 0 && there >= 0 && meshes.on(layer).components().sameComponent(here, there) &&
			   (!one.pocket[layer] || holds(*one.pocket[layer], there)) && (!other.pocket[layer] || holds(*other.pocket[layer], here));
	}

	void JoinedSearch::tryLeg(const JoinedGround& ground, std::int32_t from, std::int32_t to, Layer layer) {
		if (at(from).best + lengthOf(at(to).spot - at(from).spot) >= at(to).best) {
			return;
		}
		if (state.legs.contains(nameOf(from, to, layer))) {
			follow(ground, from, to, layer);
		} else if (mayTry(ground.meshes, from, to, layer)) {
			startLeg(ground, Purpose::Between, layer, from, to);
		}
	}

	// Goes on from a leg that has been tried.
	void JoinedSearch::follow(const JoinedGround& ground, std::int32_t from, std::int32_t to, Layer layer) {
		const Leg&	 leg = state.legs.at(nameOf(from, to, layer));
		const double before = at(from).best;
		if (leg.isUsable) {
			const double length = before + leg.length;
			if (length < at(to).best) {
				push({.key = length + kWithin * at(to).toGoal, .what = Entry::What::Arrive, .node = to, .other = from, .length = length, .by = layer});
			}
		} else if (layer == kSparse && mayTry(ground.meshes, from, to, kDetailed)) {
			const double least = std::max(lengthOf(at(to).spot - at(from).spot), leg.length);
			push({.key = before + kWithin * (least + at(to).toGoal), .what = Entry::What::Detailed, .node = from, .other = to, .length = before});
		}
	}

	void JoinedSearch::endRound(const JoinedGround& ground) {
		if (state.bestLength <= kWithin * std::max(state.leastLength, state.reach)) {
			conclude();
		} else {
			widen(ground);
		}
	}

	// ---- The end of it

	void JoinedSearch::conclude() {
		state.queue.clear();
		if (state.bestLength == kFar) {
			state.isDone = true;
			return;
		}
		for (const Stretch& stretch : state.best) {
			std::vector<Place> points = state.legs.at(nameOf(stretch.from, stretch.to, stretch.by)).points;
			if (stretch.from > stretch.to) {
				std::ranges::reverse(points);
			}
			for (const Place& point : points) {
				if (state.way.empty() || state.way.back() != point) {
					state.way.push_back(point);
				}
			}
			state.bends.push_back(state.way.size() - 1);
		}
		state.bends.pop_back(); // the goal
		state.isBending = true;
	}

	void JoinedSearch::advanceBends(const JoinedGround& ground) {
		const Planet& planet = ground.meshes.sparse.globe();
		if (state.nextBend == state.bends.size()) {
			for (std::size_t place = 1; place < state.way.size(); ++place) {
				state.lengthMeters += groundDistanceMeters(planet, state.way[place - 1], state.way[place]);
			}
			state.isDone = true;
			return;
		}
		owe(kParts);
		const std::size_t bend = state.bends[state.nextBend];
		const auto		  goOn = [&] {
			 ++state.nextBend;
			 state.bendTry = 0;
		};
		if (bend == 0 || bend + 1 >= state.way.size()) {
			goOn();
			return;
		}
		const PlainVector3 gate = spotOf(planet, state.way[bend]);
		const PlainVector3 before = spotOf(planet, state.way[bend - 1]);
		const PlainVector3 after = spotOf(planet, state.way[bend + 1]);
		const double	   toGate = lengthOf(gate - before);
		const double	   fromGate = lengthOf(after - gate);
		const double	   cut = std::ldexp(std::min(toGate, fromGate), -state.bendTry);
		if (toGate + fromGate - lengthOf(after - before) < kStraightMillimeters || state.bendTry == kMostBendTries || cut < kLeastCutMillimeters) {
			goOn();
			return;
		}
		// The whole of the bend first, and then less and less of it.
		const bool	isWhole = state.bendTry == 0;
		const Place start = isWhole ? state.way[bend - 1] : along(planet, gate, before, cut);
		const Place end = isWhole ? state.way[bend + 1] : along(planet, gate, after, cut);
		SearchArgs	search{.start = start, .goals = {end}, .agentRadiusMm = args.radiusMillimeters};
		search.maxCost = isWhole ? toGate + fromGate - 1.0 : 2.0 * cut - 1.0;
		state.running.emplace(Running{.search = KindSearch(std::move(search)), .purpose = Purpose::Bend});
	}

	void JoinedSearch::endBend(bool isShorter, const std::vector<Place>& points) {
		if (!isShorter || points.size() < 2) {
			++state.bendTry;
			return;
		}
		const std::size_t bend = state.bends[state.nextBend];
		// Instead of the gate: all of the way past it, but for ends that are there already.
		const std::ptrdiff_t	 kept = state.bendTry == 0 ? 1 : 0;
		const std::vector<Place> instead(points.begin() + kept, points.end() - kept);
		const auto				 gate = state.way.erase(state.way.begin() + static_cast<std::ptrdiff_t>(bend));
		state.way.insert(gate, instead.begin(), instead.end());
		++state.nextBend;
		state.bendTry = 0;
		for (std::size_t later = state.nextBend; later < state.bends.size(); ++later) {
			state.bends[later] += instead.size();
			--state.bends[later];
		}
	}

} // namespace prototype
