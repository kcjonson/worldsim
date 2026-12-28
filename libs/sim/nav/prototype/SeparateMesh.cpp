#include "SeparateMesh.h"

#include "KindSearch.h"
#include "Memory.h"
#include "WalkCheck.h"

#include <nav/NavInputBuilder.h>

#include <algorithm>
#include <iterator>
#include <set>
#include <stdexcept>
#include <thread>

namespace prototype {

	using geometry::globe::KindMesh;
	using geometry::globe::PatchEdits;
	using geometry::globe::PatchReport;
	using geometry::globe::Place;
	using geometry::globe::SpaceBox;
	using geometry::nav::BeliefFilter;

	namespace {

		// How near a solid may be to a gate and still change it, and then some.
		constexpr std::int64_t kSolidReachMillimeters = kMoverRadiusMillimeters + 100;

		void appendChunk(const CountryChunk& chunk, PatchEdits& edits) {
			edits.adds.push_back({.ring = chunk.border, .blocked = false, .provenanceId = nav::kProvenanceBorder});
			edits.adds.insert(edits.adds.end(), chunk.water.begin(), chunk.water.end());
		}

		// nav::globe::isInFord.
		bool isInFord(const KindMesh& mesh, std::int32_t triangle) {
			return std::ranges::count_if(
					   mesh.cover(triangle),
					   [&](geometry::nav::RingId ring) { return ring >= 0 && mesh.outline(ring).provenanceId == nav::kProvenanceFord; }
				   ) % 2 ==
				   1;
		}

		void appendFacts(const KindMesh& mesh, GroundKind kind, MeshFacts& facts) {
			for (std::int32_t triangle = 0; triangle < static_cast<std::int32_t>(mesh.triangles().size()); ++triangle) {
				if (!mesh.triangleLive(triangle)) {
					continue;
				}
				const auto&				 at = mesh.triangles()[static_cast<std::size_t>(triangle)];
				std::optional<SideFacts> here;
				for (std::size_t edge = 0; edge < 3; ++edge) {
					if (mesh.edgeSources(triangle, static_cast<int>(edge)).empty()) {
						continue;
					}
					if (!here) {
						here = SideFacts{
							.kind = kind, .blocker = at.faceBlocker, .opening = at.faceOpening, .isFord = isInFord(mesh, triangle)
						};
					}
					facts.push_back({mesh.vertices()[at.v[edge]], mesh.vertices()[at.v[(edge + 1) % 3]], *here});
				}
			}
		}

		MeshFacts factsOf(const KindMesh& sparse, const KindMesh& detailed) {
			MeshFacts facts;
			appendFacts(sparse, GroundKind::Sparse, facts);
			appendFacts(detailed, GroundKind::Detailed, facts);
			std::ranges::sort(facts);
			return facts;
		}

		std::vector<std::pair<Place, Footing>> gatesOf(const Seam& seam) {
			std::vector<std::pair<Place, Footing>> gates;
			seam.each([&](const Gate& gate) { gates.emplace_back(gate.place, gate.on); });
			std::ranges::sort(gates);
			return gates;
		}

	} // namespace

	SeparateMesh::SeparateMesh(const VariantArgs& args, const SeparateOptions& options)
		: map(args.map),
		  play(args.play),
		  waits(args.waits),
		  budgets(args.budgets),
		  keeps(args.keeps),
		  options(options),
		  detailed{KindMesh(args.map.country().planet), Solids(args.map.country().planet)},
		  sparse(args.map.country().planet),
		  seam(kMoverRadiusMillimeters),
		  asks(args.map, args.play),
		  routes(args.budgets.mostHeldSteps),
		  animals(args.budgets.mostHeldSteps),
		  firstWith{{detailed.mesh.epoch(), newest}} {}

	SeparateMesh::~SeparateMesh() {
		for (Worker& worker : patchWorkers) {
			worker.wait();
		}
		routeWorker.wait();
	}

	void SeparateMesh::prepare() {
		for (const std::int32_t chunk : std::set<std::int32_t>(play.chunksBefore.begin(), play.chunksBefore.end())) {
			chunkEvents.push_back({chunk, true});
		}
		constexpr std::size_t kTogether = 16;
		for (std::size_t at = 0; at < play.groundsBefore.size() || !chunkEvents.empty(); at += kTogether) {
			for (std::size_t each = at; each < std::min(at + kTogether, play.groundsBefore.size()); ++each) {
				asks.askBefore(play.groundsBefore[each]);
			}
			makeAndLand(kDetailed, gatherDetailed({}));
			makeAndLand(kSparse, gatherSparse(1));
		}
		seam.refresh(meshes(), animalsBelief());
		seam.takeMoved();
		landings.clear();
		patches.clear();
		reports.clear();
		changes = {};
		if (states.empty()) {
			keepState(kDetailed);
		}
	}

	// ---- Patches

	void SeparateMesh::noteChunks(const Requests& requests) {
		for (const std::int32_t chunk : requests.chunksOut) {
			const auto waiting =
				std::ranges::find_if(chunkEvents, [chunk](const ChunkEvent& each) { return each.chunk == chunk && each.isIn; });
			if (waiting != chunkEvents.end()) {
				chunkEvents.erase(waiting);
				landings.push_back({AskKind::ChunkIn, static_cast<std::uint32_t>(chunk)});
				landings.push_back({AskKind::ChunkOut, static_cast<std::uint32_t>(chunk)});
			} else {
				chunkEvents.push_back({chunk, false});
			}
		}
		for (const std::int32_t chunk : requests.chunksIn) {
			chunkEvents.push_back({chunk, true});
		}
	}

	SeparateMesh::Patch SeparateMesh::gatherDetailed(const GatherArgs& budget) {
		Patch	   change;
		GatherArgs args = budget;
		args.isCovered = [this](const GroundAsk& ask) {
			return detailed.mesh.groundCovers(ask.outline.ring);
		};
		args.coverVersion = detailed.mesh.epoch();
		change.batch = asks.gather(args);
		landings.insert(landings.end(), change.batch.done.begin(), change.batch.done.end());
		rings.appendEdits(change.batch, change.edits);
		change.record.startedAt = now;
		change.record.dueAt = now + budgets.stepsFor(change.batch.counted);
		change.record.count(change.batch);
		return change;
	}

	SeparateMesh::Patch SeparateMesh::gatherSparse(std::int64_t chunkBudget) {
		Patch change;
		for (std::int64_t count = 0; count < chunkBudget && !chunkEvents.empty(); ++count) {
			const ChunkEvent event = chunkEvents.front();
			chunkEvents.pop_front();
			if (event.isIn) {
				appendChunk(map.country().chunks[static_cast<std::size_t>(event.chunk)], change.edits);
				++change.record.chunksIn;
			} else {
				const auto held = chunkRings.find(event.chunk);
				change.edits.removes.insert(change.edits.removes.end(), held->second.begin(), held->second.end());
				chunkRings.erase(held);
				++change.record.chunksOut;
			}
			change.events.push_back(event);
		}
		change.record.startedAt = now;
		change.record.dueAt = now + budgets.stepsFor({.chunks = static_cast<std::int64_t>(change.events.size())});
		return change;
	}

	void SeparateMesh::make(Layer layer, Patch& change) {
		isChanged[layer] = true;
		if (isRead[layer]) {
			throw std::logic_error("a mesh is changed while a turn of the search reads it");
		}
		const WorkTimer			timer(change.record.time);
		const Clock::time_point begun = Clock::now();
		KindMesh&				mesh = layer == kDetailed ? detailed.mesh : sparse;
		change.patched = mesh.applyPatch(change.edits);
		if (layer == kDetailed) {
			detailed.solids.apply(change.batch, change.solidsChanged);
		}
		const Clock::time_point patched = Clock::now();
		change.widths = mesh.refreshWidths();
		change.record.meshSeconds = secondsBetween(begun, patched);
		change.record.widthsSeconds = secondsSince(patched);
		change.record.linesCut = change.patched.linesCut;
		change.record.trianglesChanged = static_cast<std::int64_t>(change.patched.changes.size());
		isChanged[layer] = false;
	}

	// Nothing on the route worker reads this mesh now: the patch waited for what did, and nothing that does begins before this.
	void SeparateMesh::join(Layer layer, Patch& change) {
		change.isJoined = true;
		change.version = ++newest;
		if (change.patched.added.size() != change.edits.adds.size()) {
			throw std::logic_error("a patch refused some of what was asked");
		}
		if (layer == kDetailed) {
			firstWith.emplace(detailed.mesh.epoch(), newest);
			rings.landed(change.batch, change.patched);
		} else {
			std::size_t next = 0;
			for (const ChunkEvent& event : change.events) {
				if (event.isIn) {
					const std::size_t count = 1 + map.country().chunks[static_cast<std::size_t>(event.chunk)].water.size();
					const auto		  first = change.patched.added.begin() + static_cast<std::ptrdiff_t>(next);
					chunkRings[event.chunk].assign(first, first + static_cast<std::ptrdiff_t>(count));
					next += count;
				}
			}
		}
		outlinesIn += static_cast<std::int64_t>(change.edits.adds.size() + change.edits.doorAdds.size()) -
					  static_cast<std::int64_t>(change.edits.removes.size() + change.edits.doorRemoves.size());

		std::vector<SpaceBox>& changed = changes.on[layer];
		const std::size_t	   before = changed.size();
		for (const PatchReport* report : {&change.patched, &change.widths}) {
			changed.insert(changed.end(), report->changedGround.begin(), report->changedGround.end());
		}
		for (const SpaceBox& box : change.solidsChanged) {
			changed.push_back(box.grown(kSolidReachMillimeters));
		}
		for (std::size_t at = before; at < changed.size(); ++at) {
			seam.note(changed[at]);
		}
		if (layer == kDetailed) {
			reports.push_back(std::move(change.patched));
			reports.push_back(std::move(change.widths));
		}
		keepState(layer);
	}

	void SeparateMesh::land(Patch& change) {
		if (change.batch.token != 0) {
			const std::vector<Landing> brought = asks.landed(change.batch.token);
			landings.insert(landings.end(), brought.begin(), brought.end());
		}
		for (const ChunkEvent& event : change.events) {
			landings.push_back({event.isIn ? AskKind::ChunkIn : AskKind::ChunkOut, static_cast<std::uint32_t>(event.chunk)});
		}
		patches.push_back(change.record);
		// The other mesh's may have been joined after this one and landed before it.
		landedVersion = std::max(landedVersion, change.version);
	}

	void SeparateMesh::makeAndLand(Layer layer, Patch change) {
		if (change.isEmpty()) {
			return;
		}
		make(layer, change);
		join(layer, change);
		land(change);
	}

	void SeparateMesh::joinPatch(Layer layer, WaitFor what) {
		if (sides[layer].isBeingMade()) {
			{
				const Waiting waiting(waits, what);
				patchWorkers[layer].wait();
			}
			join(layer, *sides[layer].patch);
		}
	}

	void SeparateMesh::startPatch(Layer layer) {
		Side& side = sides[layer];
		if (!side.gathered) {
			return;
		}
		side.patch = std::exchange(side.gathered, std::nullopt);
		const bool isRead = slice && (layer == kDetailed || isSliceOnBoth);
		patchWorkers[layer].start([this, layer, isRead] {
			Patch& change = *sides[layer].patch;
			if (isRead) {
				const Clock::time_point begun = Clock::now();
				routeWorker.wait();
				change.record.blockedSeconds = secondsSince(begun);
			}
			make(layer, change);
		});
	}

	// ---- Steps

	// As InPlaceMesh::isSearchDue.
	bool SeparateMesh::isSearchDue() {
		const auto stepsIn = static_cast<std::int64_t>(now - slice->startedAt);
		const auto isLater = [&] {
			return static_cast<std::int64_t>(budgets.stepsForSearch(workSoFar())) > stepsIn;
		};
		if (!routeWorker.isBusy()) {
			return !isLater();
		}
		if (isLater()) {
			return false;
		}
		{
			const Waiting waiting(waits, WaitFor::Due);
			while (routeWorker.isBusy() && !isLater()) {
				std::this_thread::yield();
			}
		}
		slice->isLate = !isLater();
		return slice->isLate;
	}

	void SeparateMesh::noteReports() {
		for (const PatchReport& report : std::exchange(reports, {})) {
			routes.note(report);
		}
		animals.note(std::exchange(changes, {}), map.country().planet);
	}

	void SeparateMesh::startSlice() {
		noteReports();
		const bool hasColonists = routes.admit(now);
		const bool hasAnimals = animals.admit(now) && !sides[kSparse].isBeingMade();
		if (sides[kDetailed].isBeingMade() || (!hasColonists && !hasAnimals)) {
			return;
		}
		collectAnswers(); // so that the tickets left are those with a search
		slice = SliceRecord{.startedAt = now};
		isSliceOnBoth = hasAnimals;
		isRead[kDetailed] = true;
		isRead[kSparse] = hasAnimals;
		if (isChanged[kDetailed] || (hasAnimals && isChanged[kSparse])) {
			throw std::logic_error("a turn of the search begins to read a mesh that is being changed");
		}
		routeWorker.start([this, on = ground(), colonists = colonistTickets.size(), hasAnimals] {
			{
				const WorkTimer timer(slice->time);
				slice->tally = runSlice(on, colonists, hasAnimals, budgets.search * budgets.searchTurn);
			}
			isRead[kDetailed] = false;
			isRead[kSparse] = false;
		});
	}

	// By turns, each kind for as many of a queue's quanta as it has searches: what they would have in one queue. Or colonists
	// first, but for a quarter that animals have for certain. The gates between the meshes are made anew out of the animals' share,
	// before any of them goes on, however many turns that takes.
	WorkTally SeparateMesh::runSlice(const JoinedGround& on, std::size_t colonists, bool hasAnimals, std::int64_t most) {
		const geometry::globe::KindView view = on.meshes.detailed.view();
		const std::int64_t				wholeBefore = seam.wholeTimes();
		const std::int64_t				seamBefore = seam.workDone();
		const auto						runAnimals = [&](std::int64_t share) {
			 std::int64_t spent = 0;
			 while (spent < share && !seam.isFresh(on.meshes)) {
				 const std::int64_t work =
					 seam.refresh(on.meshes, on.belief, std::min<std::int64_t>(share - spent, nav::kRouteQuantum));
				 animals.count(work);
				 spent += work;
				 if (seam.isFresh(on.meshes)) {
					 animals.noteGates(seam.takeMoved());
				 }
			 }
			 return spent < share ? spent + animals.runSlice(on, share - spent) : spent;
		};
		const auto tally = [&] {
			WorkTally done = animals.takeTally();
			done.add(WorkKind::Search, routes.workSoFar() * kPartsOfWork);
			done.add(WorkKind::Seam, (seam.workDone() - seamBefore) * kPartsOfWork);
			done.wholeSeams = seam.wholeTimes() - wholeBefore;
			return done;
		};
		std::int64_t left = most;
		if (options.isColonistsFirst) {
			left -= colonists > 0 ? routes.runSlice(view, hasAnimals ? most / 4 * 3 : most) : 0;
			if (hasAnimals) {
				runAnimals(left);
			}
			return tally();
		}
		constexpr std::int64_t kLeastWork = 2; // that KindRoutes begins a turn with
		bool				   hasColonists = colonists > 0;
		while (left >= kLeastWork && (hasColonists || hasAnimals)) {
			const bool		   isAnimals = hasAnimals && (isAnimalsTurn || !hasColonists);
			const std::size_t  searches = std::max<std::size_t>(1, isAnimals ? animals.runningCount() : colonists);
			const std::int64_t share = std::min<std::int64_t>(left, static_cast<std::int64_t>(searches) * nav::kRouteQuantum);
			const std::int64_t spent = isAnimals ? runAnimals(share) : routes.runSlice(view, share);
			left -= spent;
			isAnimalsTurn = !isAnimals;
			if (isAnimals) {
				hasAnimals = animals.runningCount() > 0;
			} else {
				hasColonists = share - spent < kLeastWork; // else it ran out of searches
			}
		}
		return tally();
	}

	void SeparateMesh::beginStep(Step step, const Requests& requests) {
		now = step;
		for (const Layer layer : {kDetailed, kSparse}) {
			Side& side = sides[layer];
			if (side.patch && side.patch->record.dueAt <= now) {
				side.patch->record.isLate = side.isBeingMade() && patchWorkers[layer].isBusy();
				joinPatch(layer, WaitFor::Due);
				land(*side.patch);
				side.patch.reset();
			}
		}
		if (slice && isSearchDue()) {
			slice->dueAt = now;
			slice->work = workSoFar();
			slices.push_back(*std::exchange(slice, std::nullopt));
		}
		if (!slice) {
			startSlice();
		}
		collectAnswers();
		asks.ask(requests);
		noteChunks(requests);
		if (!sides[kDetailed].patch) {
			const std::int64_t span = budgets.span;
			Patch			   next = gatherDetailed(
				 {.grounds = budgets.grounds * span,
							  .solids = budgets.solids * span,
							  .removals = budgets.removals * span,
							  .holdGrounds = routes.holdsGrounds() || animals.holdsGrounds()}
			 );
			if (!next.isEmpty()) {
				sides[kDetailed].gathered = std::move(next);
			}
			if (!sides[kSparse].patch && !chunkEvents.empty()) {
				sides[kSparse].gathered = gatherSparse(budgets.chunks * span);
			}
		}
	}

	void SeparateMesh::endStep() {
		for (const Layer layer : kLayers) {
			startPatch(layer);
		}
	}

	// ---- Routes

	bool SeparateMesh::isChunkComing(const Place& place) const {
		const auto isArriving = [chunk = map.chunkAt(place)](const ChunkEvent& event) {
			return event.isIn && event.chunk == chunk;
		};
		const auto& gathered = sides[kSparse].gathered;
		return std::ranges::any_of(chunkEvents, isArriving) || (gathered && std::ranges::any_of(gathered->events, isArriving));
	}

	void SeparateMesh::askRoute(const RouteRequest& route) {
		joinPatch(kDetailed, WaitFor::Another);
		if (route.who == Traveller::Colonist) {
			const RouteAsk ask{
				.isHopeless = route.isHopeless,
				.start = route.start,
				.goals = route.goals,
				.radiusMillimeters = kMoverRadiusMillimeters,
				.belief = {}
			};
			colonistTickets.emplace(routes.request(detailed.mesh, ask, [&](const Place& place) { return asks.isComing(place); }), route.id);
			return;
		}
		joinPatch(kSparse, WaitFor::Another);
		const JoinedArgs ask{
			.start = route.start,
			.goal = route.goals.front(),
			.radiusMillimeters = kMoverRadiusMillimeters,
			.within = options.within,
			.isFromStart = route.isHopeless,
			.spendsAsOneMesh = route.isHopeless
		};
		animalTickets.emplace(
			animals.request(ground(), ask, [&](const Place& place) { return asks.isComing(place) || isChunkComing(place); }), route.id
		);
	}

	std::uint64_t SeparateMesh::newestWith(std::uint64_t detailedEpoch) const {
		const auto next = firstWith.upper_bound(detailedEpoch);
		return next == firstWith.end() ? newest : next->second - 1;
	}

	void SeparateMesh::collectAnswers() {
		const auto collect = [this](auto& queue, std::map<nav::RouteTicket, std::uint32_t>& tickets, const auto& versionsOf) {
			for (auto at = tickets.begin(); at != tickets.end();) {
				std::optional<RouteAnswer> answer = queue.take(at->first);
				if (!answer) {
					++at;
					continue;
				}
				const auto [version, begunOn] = versionsOf(*answer);
				ready.push_back(
					{.id = at->second,
					 .outcome = answer->outcome,
					 .goal = answer->goalIndex,
					 .lengthMeters = answer->lengthMeters,
					 .version = version,
					 .begunOn = begunOn,
					 .restarts = answer->restarts,
					 .expansions = answer->expansions,
					 .waypoints = std::move(answer->waypoints)}
				);
				at = tickets.erase(at);
			}
		};
		collect(routes, colonistTickets, [this](const RouteAnswer& answer) {
			return std::pair(newestWith(answer.epochs.patches), firstWith.at(answer.begunOn));
		});
		collect(animals, animalTickets, [](const RouteAnswer& answer) { return std::pair(answer.epochs.patches, answer.begunOn); });
	}

	void SeparateMesh::takeAnswers(std::vector<RouteReply>& answers) {
		collectAnswers(); // those that needed no search
		std::ranges::sort(ready, {}, &RouteReply::id);
		std::ranges::move(std::exchange(ready, {}), std::back_inserter(answers));
	}

	bool SeparateMesh::isOpenGround(const Place& place) {
		if (sides[kDetailed].isBeingMade()) {
			// Without joining it, as InPlaceMesh does.
			const Waiting waiting(waits, WaitFor::Another);
			patchWorkers[kDetailed].wait();
		}
		const std::int32_t triangle = detailed.mesh.locateDetailed(place);
		return triangle >= 0 && geometry::nav::truthTraversable(detailed.mesh.triangles()[static_cast<std::size_t>(triangle)]);
	}

	bool SeparateMesh::isIdle() const {
		return !routeWorker.isBusy() && !patchWorkers[kSparse].isBusy() && !patchWorkers[kDetailed].isBusy();
	}

	void SeparateMesh::settle() {
		constexpr std::int64_t kEnough = 1'000'000'000;
		do {
			for (const Layer layer : {kDetailed, kSparse}) {
				if (sides[layer].patch) {
					joinPatch(layer, WaitFor::Another);
					land(*sides[layer].patch);
					sides[layer].patch.reset();
				}
			}
			routeWorker.wait();
			slice.reset();
			for (const Layer layer : {kDetailed, kSparse}) {
				if (sides[layer].gathered) {
					makeAndLand(layer, std::move(*std::exchange(sides[layer].gathered, std::nullopt)));
				}
			}
			while (asks.hasWork() || !chunkEvents.empty()) {
				makeAndLand(kDetailed, gatherDetailed({}));
				makeAndLand(kSparse, gatherSparse(1));
			}
			noteReports();
			const bool hasColonists = routes.admit(now);
			const bool hasAnimals = animals.admit(now);
			runSlice(ground(), hasColonists ? colonistTickets.size() : 0, hasAnimals, kEnough);
			collectAnswers();
		} while (!colonistTickets.empty() || !animalTickets.empty());
	}

	// ---- For the checks

	MeshFacts SeparateMesh::facts() const {
		return factsOf(sparse, detailed.mesh);
	}

	MeshFacts SeparateMesh::factsMadeFresh() const {
		PatchEdits detailedEdits;
		asks.appendAllIn(detailedEdits);
		KindMesh freshDetailed(map.country().planet);
		freshDetailed.applyPatch(detailedEdits);
		PatchEdits sparseEdits;
		for (const auto& [chunk, held] : chunkRings) {
			appendChunk(map.country().chunks[static_cast<std::size_t>(chunk)], sparseEdits);
		}
		KindMesh freshSparse(map.country().planet);
		freshSparse.applyPatch(sparseEdits);
		return factsOf(freshSparse, freshDetailed);
	}

	std::string SeparateMesh::validate() const {
		if (std::string wrong = detailed.mesh.validate(); !wrong.empty()) {
			return "the detailed mesh: " + wrong;
		}
		if (std::string wrong = sparse.validate(); !wrong.empty()) {
			return "the sparse mesh: " + wrong;
		}
		Seam kept = seam;
		kept.refresh(meshes(), animalsBelief());
		Seam fresh(kMoverRadiusMillimeters);
		fresh.refresh(meshes(), animalsBelief());
		if (gatesOf(kept) != gatesOf(fresh) || kept.gateCount() != gatesOf(kept).size()) {
			return "the gates are " + std::to_string(kept.gateCount()) + ", and made fresh " + std::to_string(fresh.gateCount()) +
				   ", or not the same ones";
		}
		return "";
	}

	MeshSize SeparateMesh::size() const {
		const CountAllocations counted;
		const DetailedGround   detailedCopy(detailed);
		const KindMesh		   sparseCopy(sparse);
		const Seam			   seamCopy(seam);
		return {
			.triangles = std::int64_t{detailed.mesh.liveTriangleCount()} + sparse.liveTriangleCount(),
			.vertices = static_cast<std::int64_t>(detailed.mesh.vertices().size() + sparse.vertices().size()),
			.outlines = outlinesIn,
			.bytes = counted.bytes()
		};
	}

	void SeparateMesh::keepState(Layer changed) {
		constexpr std::size_t kLeastKept = 16;
		if (keeps != Kept::Few) {
			return;
		}
		State next = states.empty() ? State{} : states.back();
		next.version = newest;
		if (changed == kDetailed || !next.detailed) {
			next.detailed = std::make_shared<const DetailedGround>(detailed);
		}
		if (changed == kSparse || !next.sparse) {
			next.sparse = std::make_shared<const KindMesh>(sparse);
		}
		states.push_back(std::move(next));
		// And whatever an animal's answer still to come may name.
		const std::uint64_t oldest = animals.oldestNamed();
		while (states.size() > kLeastKept && states.front().version < oldest) {
			states.pop_front();
		}
	}

	SeparateMesh::State SeparateMesh::stateNamed(std::uint64_t version) const {
		if (keeps == Kept::Newest && version == newest) {
			return {
				.version = version,
				.sparse = {std::shared_ptr<const void>(), &sparse},
				.detailed = {std::shared_ptr<const void>(), &detailed}
			};
		}
		const auto found = std::ranges::find(states, version, &State::version);
		if (found == states.end()) {
			throw std::logic_error("a version is asked for that nobody has kept");
		}
		return *found;
	}

	std::optional<FoundWay> SeparateMesh::searchAgain(std::uint64_t version, const RouteRequest& route, SearchWay way) const {
		const State	 on = stateNamed(version);
		const bool	 isBackwards = way == SearchWay::FromGoal;
		const bool	 isFromStart = way != SearchWay::AsAsked || route.isHopeless;
		const Place& start = isBackwards ? route.goals.front() : route.start;
		const Place& goal = isBackwards ? route.start : route.goals.front();
		if (route.who == Traveller::Colonist) {
			auto found = geometry::globe::pathThrough(
				on.detailed->mesh.view(),
				start,
				goal,
				kMoverRadiusMillimeters,
				BeliefFilter{},
				isFromStart ? 0 : geometry::nav::kGoalSidePhase
			);
			if (!found.reachable) {
				return std::nullopt;
			}
			return FoundWay{
				.lengthMeters = found.cost / static_cast<double>(geometry::kMillimetersPerMeter), .waypoints = std::move(found.points), .onSparse = {}
			};
		}
		const TwoMeshes both{.sparse = *on.sparse, .detailed = on.detailed->mesh, .solids = on.detailed->solids};
		// Its gates made fresh, so that an answer found by gates that were kept up is held to these.
		if (!freshSeam || freshSeam->first != version) {
			freshSeam.emplace(version, Seam(kMoverRadiusMillimeters));
			freshSeam->second.refresh(both, animalsBelief());
		}
		JoinedSearch search(
			{.start = start,
			 .goal = goal,
			 .radiusMillimeters = kMoverRadiusMillimeters,
			 .within = options.within,
			 .isFromStart = isFromStart}
		);
		while (!search.isEnded()) {
			search.step(
				{.version = version, .meshes = both, .seam = freshSeam->second, .belief = animalsBelief()}, nav::kRouteWorkPerSlice
			);
		}
		if (search.waypoints().empty()) {
			return std::nullopt;
		}
		FoundWay found{.lengthMeters = search.lengthMeters(), .waypoints = search.waypoints(), .onSparse = {}};
		for (const Layer layer : search.layers()) {
			found.onSparse.push_back(layer == kSparse);
		}
		return found;
	}

	Walk SeparateMesh::walkOf(const RouteReply& answer, const RouteRequest& route, std::uint64_t version) const {
		if (route.who != Traveller::Colonist) {
			throw std::logic_error("an animal's walk needs what is solid from somebody else than this variant");
		}
		return walkOver(stateNamed(version).detailed->mesh, answer.waypoints, kMoverRadiusMillimeters, true);
	}

	Walk SeparateMesh::walkPast(const RouteReply& answer, const RouteRequest& route, std::uint64_t version, const Outlines& solids) const {
		if (route.who == Traveller::Colonist) {
			return walkOf(answer, route, version);
		}
		const State on = stateNamed(version);
		return walkOverBoth(*on.sparse, on.detailed->mesh, solids, answer.waypoints, kMoverRadiusMillimeters);
	}

} // namespace prototype
