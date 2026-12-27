#include "InPlaceMesh.h"

#include "KindSearch.h"
#include "Memory.h"
#include "WalkCheck.h"

#include <nav/NavInputBuilder.h>

#include <algorithm>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace prototype {

	using geometry::globe::KindMesh;
	using geometry::globe::NavOutline;
	using geometry::globe::PatchEdits;
	using geometry::globe::PatchReport;
	using geometry::globe::Place;
	using geometry::nav::BeliefFilter;

	namespace {

		NavOutline borderOf(const CountryChunk& chunk, SparseGround sparse) {
			return {
				.ring = chunk.border,
				.blocked = false,
				.provenanceId = sparse == SparseGround::Apart ? geometry::globe::kSparseGround : nav::kProvenanceBorder
			};
		}

		// nav::globe::isInFord.
		bool isInFord(const KindMesh& mesh, std::int32_t triangle) {
			return std::ranges::count_if(
					   mesh.cover(triangle),
					   [&](geometry::nav::RingId ring) { return ring >= 0 && mesh.outline(ring).provenanceId == nav::kProvenanceFord; }
				   ) % 2 ==
				   1;
		}

		MeshFacts factsOf(const KindMesh& mesh) {
			MeshFacts facts;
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
							.kind = mesh.isDetailed(triangle) ? GroundKind::Detailed : GroundKind::Sparse,
							.blocker = at.faceBlocker,
							.opening = at.faceOpening,
							.isFord = isInFord(mesh, triangle)
						};
					}
					facts.push_back({mesh.vertices()[at.v[edge]], mesh.vertices()[at.v[(edge + 1) % 3]], *here});
				}
			}
			std::ranges::sort(facts);
			return facts;
		}

	} // namespace

	InPlaceMesh::InPlaceMesh(const VariantArgs& args, SparseGround sparse, ChunksAlong along)
		: map(args.map),
		  play(args.play),
		  waits(args.waits),
		  budgets(args.budgets),
		  keeps(args.keeps),
		  sparse(sparse),
		  along(along),
		  mesh(args.map.country().planet, {.componentOpenTags = {}, .hasSparseGround = sparse == SparseGround::Apart}),
		  asks(args.map, args.play),
		  routes(args.budgets.mostHeldSteps),
		  landedVersion(mesh.epoch()) {}

	InPlaceMesh::~InPlaceMesh() {
		patchWorker.wait();
		routeWorker.wait();
	}

	void InPlaceMesh::prepare() {
		if (sparse != SparseGround::None) {
			for (const std::int32_t chunk : std::set<std::int32_t>(play.chunksBefore.begin(), play.chunksBefore.end())) {
				chunkEvents.push_back({chunk, true});
			}
		}
		constexpr std::size_t kTogether = 16;
		for (std::size_t at = 0; at < play.groundsBefore.size() || !chunkEvents.empty(); at += kTogether) {
			for (std::size_t each = at; each < std::min(at + kTogether, play.groundsBefore.size()); ++each) {
				asks.askBefore(play.groundsBefore[each]);
			}
			makeAndLand(gatherAll());
		}
		landings.clear();
		patches.clear();
		reports.clear();
		if (versions.empty()) {
			keepVersion();
		}
	}

	void InPlaceMesh::noteChunks(const Requests& requests) {
		if (sparse == SparseGround::None) {
			return;
		}
		for (const std::int32_t chunk : requests.chunksOut) {
			const auto waiting = std::ranges::find_if(chunkEvents, [chunk](const ChunkEvent& each) { return each.chunk == chunk && each.isIn; });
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

	InPlaceMesh::Patch InPlaceMesh::gather(const GatherArgs& budget, std::int64_t chunkBudget) {
		Patch	   change;
		GatherArgs args = budget;
		args.isCovered = [this](const GroundAsk& ask) {
			return sparse == SparseGround::Merged ? asks.isCoveredByGrounds(ask) : mesh.groundCovers(ask.outline.ring);
		};
		args.coverVersion = mesh.epoch();
		change.batch = asks.gather(args);
		landings.insert(landings.end(), change.batch.done.begin(), change.batch.done.end());
		if (along == ChunksAlong::AddingNone) {
			chunkBudget = std::min(chunkBudget, budgets.chunks * static_cast<std::int64_t>(budgets.stepsFor(change.batch.counted)));
		}
		for (std::int64_t count = 0; count < chunkBudget && !chunkEvents.empty(); ++count) {
			const ChunkEvent event = chunkEvents.front();
			chunkEvents.pop_front();
			if (event.isIn) {
				asks.addSparseWater(event.chunk, change.batch);
				++change.record.chunksIn;
			} else {
				asks.dropSparseWater(event.chunk, change.batch);
				++change.record.chunksOut;
			}
			change.events.push_back(event);
		}
		rings.appendEdits(change.batch, change.edits);
		for (const ChunkEvent& event : change.events) {
			if (event.isIn) {
				change.edits.adds.push_back(borderOf(map.country().chunks[static_cast<std::size_t>(event.chunk)], sparse));
			} else {
				change.edits.removes.push_back(borders.at(event.chunk));
				borders.erase(event.chunk);
			}
		}
		change.record.startedAt = now;
		change.record.dueAt = now + budgets.stepsFor(change.batch.counted);
		change.record.count(change.batch);
		return change;
	}

	InPlaceMesh::Patch InPlaceMesh::gatherAll() {
		return gather({}, 1);
	}

	void InPlaceMesh::make(Patch& change) {
		const WorkTimer			timer(change.record.time);
		const Clock::time_point begun = Clock::now();
		change.patched = mesh.applyPatch(change.edits);
		const Clock::time_point patched = Clock::now();
		change.widths = mesh.refreshWidths();
		change.record.meshSeconds = secondsBetween(begun, patched);
		change.record.widthsSeconds = secondsSince(patched);
		change.record.linesCut = change.patched.linesCut;
		change.record.trianglesChanged = static_cast<std::int64_t>(change.patched.changes.size());
	}

	void InPlaceMesh::join(Patch& change) {
		change.isJoined = true;
		change.version = mesh.epoch();
		rings.landed(change.batch, change.patched);
		if (change.patched.added.size() != change.edits.adds.size()) {
			throw std::logic_error("a patch refused some of what was asked");
		}
		std::size_t next = change.batch.adds.size();
		for (const ChunkEvent& event : change.events) {
			if (event.isIn) {
				borders[event.chunk] = change.patched.added[next++];
			}
		}
		outlinesIn += static_cast<std::int64_t>(change.edits.adds.size() + change.edits.doorAdds.size()) -
					  static_cast<std::int64_t>(change.edits.removes.size() + change.edits.doorRemoves.size());
		reports.push_back(std::move(change.patched));
		reports.push_back(std::move(change.widths));
		keepVersion();
	}

	void InPlaceMesh::land(Patch& change) {
		if (change.batch.token != 0) {
			const std::vector<Landing> brought = asks.landed(change.batch.token);
			landings.insert(landings.end(), brought.begin(), brought.end());
		}
		for (const ChunkEvent& event : change.events) {
			landings.push_back({event.isIn ? AskKind::ChunkIn : AskKind::ChunkOut, static_cast<std::uint32_t>(event.chunk)});
		}
		patches.push_back(change.record);
		landedVersion = change.version;
	}

	void InPlaceMesh::makeAndLand(Patch change) {
		if (change.edits.isEmpty() && change.batch.token == 0) {
			return;
		}
		make(change);
		join(change);
		land(change);
	}

	void InPlaceMesh::joinPatch(WaitFor what) {
		if (patch && !patch->isJoined) {
			{
				const Waiting waiting(waits, what);
				patchWorker.wait();
			}
			join(*patch);
		}
	}

	// Whether the search's turn lands at this step, and if so, waits for it. What it has counted so far tells how early that
	// can't be.
	bool InPlaceMesh::isSearchDue() {
		const auto stepsIn = static_cast<std::int64_t>(now - slice->startedAt);
		const auto isLater = [&] { return static_cast<std::int64_t>(budgets.stepsForSearch(routes.workSoFar())) > stepsIn; };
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

	void InPlaceMesh::noteReports() {
		for (const PatchReport& report : std::exchange(reports, {})) {
			routes.note(report);
		}
	}

	void InPlaceMesh::beginStep(Step step, const Requests& requests) {
		now = step;
		if (patch && patch->record.dueAt <= now) {
			patch->record.isLate = !patch->isJoined && patchWorker.isBusy();
			joinPatch(WaitFor::Due);
			land(*patch);
			patch.reset();
		}
		if (slice && isSearchDue()) {
			slice->dueAt = now;
			slice->work = routes.workSoFar();
			slices.push_back(*std::exchange(slice, std::nullopt));
		}
		if (!slice) {
			noteReports();
			const bool hasSearches = routes.admit(now);
			if (hasSearches && (!patch || patch->isJoined)) {
				slice = SliceRecord{.startedAt = now};
				routeWorker.start([this] {
					const WorkTimer timer(slice->time);
					routes.runSlice(mesh.view(), budgets.search * budgets.searchTurn);
				});
			}
		}
		collectAnswers();
		asks.ask(requests);
		noteChunks(requests);
		if (!patch) {
			const std::int64_t span = budgets.span;
			gathered = gather(
				{.grounds = budgets.grounds * span,
				 .solids = budgets.solids * span,
				 .removals = budgets.removals * span,
				 .holdGrounds = routes.holdsGrounds()},
				budgets.chunks * span
			);
			if (gathered->edits.isEmpty() && gathered->batch.token == 0) {
				gathered.reset();
			}
		}
	}

	void InPlaceMesh::endStep() {
		if (!gathered) {
			return;
		}
		patch = std::exchange(gathered, std::nullopt);
		patchWorker.start([this] {
			const Clock::time_point begun = Clock::now();
			routeWorker.wait();
			patch->record.blockedSeconds = secondsSince(begun);
			make(*patch);
		});
	}

	bool InPlaceMesh::isChunkComing(const Place& place) const {
		const auto isArriving = [chunk = map.chunkAt(place)](const ChunkEvent& event) { return event.isIn && event.chunk == chunk; };
		return std::ranges::any_of(chunkEvents, isArriving) || (gathered && std::ranges::any_of(gathered->events, isArriving));
	}

	// Colonists know what is there and keep to detailed ground. Animals know every wall and door.
	BeliefFilter InPlaceMesh::beliefOf(Traveller who) const {
		return who == Traveller::Colonist ? BeliefFilter{} : BeliefFilter{.knownSegments = &asks.walls(), .knownOpenings = &asks.openings()};
	}

	void InPlaceMesh::askRoute(const RouteRequest& route) {
		joinPatch(WaitFor::Another);
		const RouteAsk ask{
			.isHopeless = route.isHopeless,
			.start = route.start, .goals = route.goals, .radiusMillimeters = kMoverRadiusMillimeters, .belief = beliefOf(route.who)
		};
		const nav::RouteTicket ticket = routes.request(mesh, ask, [&](const Place& place) {
			return asks.isComing(place) || (route.who == Traveller::Animal && isChunkComing(place));
		});
		tickets.emplace(ticket, route.id);
	}

	void InPlaceMesh::collectAnswers() {
		for (auto at = tickets.begin(); at != tickets.end();) {
			auto answer = routes.take(at->first);
			if (!answer) {
				++at;
				continue;
			}
			ready.push_back(
				{.id = at->second,
				 .outcome = answer->outcome,
				 .goal = answer->goalIndex,
				 .lengthMeters = answer->lengthMeters,
				 .version = answer->epochs.patches,
				 .begunOn = answer->begunOn,
				 .restarts = answer->restarts,
				 .expansions = answer->expansions,
				 .waypoints = std::move(answer->waypoints)}
			);
			at = tickets.erase(at);
		}
	}

	void InPlaceMesh::takeAnswers(std::vector<RouteReply>& answers) {
		collectAnswers(); // those that needed no search
		std::ranges::sort(ready, {}, &RouteReply::id);
		std::ranges::move(std::exchange(ready, {}), std::back_inserter(answers));
	}

	bool InPlaceMesh::isOpenGround(const Place& place) {
		if (patch && !patch->isJoined) {
			// Without joining it: when the player asks within a step mustn't change what the next one does.
			const Waiting waiting(waits, WaitFor::Another);
			patchWorker.wait();
		}
		const std::int32_t triangle = mesh.locateDetailed(place);
		return triangle >= 0 && geometry::nav::truthTraversable(mesh.triangles()[static_cast<std::size_t>(triangle)]);
	}

	bool InPlaceMesh::isIdle() const {
		return !patchWorker.isBusy() && !routeWorker.isBusy();
	}

	void InPlaceMesh::settle() {
		constexpr std::int64_t kEnough = 1'000'000'000;
		do {
			if (patch) {
				joinPatch(WaitFor::Another);
				land(*patch);
				patch.reset();
			}
			routeWorker.wait();
			slice.reset();
			if (gathered) {
				makeAndLand(std::move(*std::exchange(gathered, std::nullopt)));
			}
			while (asks.hasWork() || !chunkEvents.empty()) {
				makeAndLand(gatherAll());
			}
			noteReports();
			if (routes.admit(now)) {
				routes.runSlice(mesh.view(), kEnough);
			}
			collectAnswers();
		} while (!tickets.empty());
	}

	MeshFacts InPlaceMesh::facts() const {
		return factsOf(mesh);
	}

	MeshFacts InPlaceMesh::factsMadeFresh() const {
		PatchEdits edits;
		asks.appendAllIn(edits);
		for (const auto& [chunk, ring] : borders) {
			edits.adds.push_back(borderOf(map.country().chunks[static_cast<std::size_t>(chunk)], sparse));
		}
		KindMesh fresh(mesh.globe(), {.componentOpenTags = {}, .hasSparseGround = mesh.hasKinds()});
		fresh.applyPatch(edits);
		return factsOf(fresh);
	}

	MeshSize InPlaceMesh::size() const {
		const CountAllocations counted;
		const KindMesh		   copy(mesh);
		return {
			.triangles = mesh.liveTriangleCount(),
			.vertices = static_cast<std::int64_t>(mesh.vertices().size()),
			.outlines = outlinesIn,
			.bytes = counted.bytes()
		};
	}

	void InPlaceMesh::keepVersion() {
		constexpr std::size_t kMostKept = 8;
		if (keeps == Kept::Few) {
			versions.push_back(std::make_shared<const KindMesh>(mesh));
			if (versions.size() > kMostKept) {
				versions.pop_front();
			}
		}
	}

	std::shared_ptr<const KindMesh> InPlaceMesh::versionNamed(std::uint64_t version) const {
		if (keeps == Kept::Newest && version == mesh.epoch()) {
			return {std::shared_ptr<const void>(), &mesh};
		}
		const auto found = std::ranges::find_if(versions, [version](const auto& each) { return each->epoch() == version; });
		if (found == versions.end()) {
			throw std::logic_error("a version is asked for that nobody has kept");
		}
		return *found;
	}

	std::optional<FoundWay> InPlaceMesh::searchAgain(std::uint64_t version, const RouteRequest& route, SearchWay way) const {
		const auto	 on = versionNamed(version);
		const Place& goal = route.goals.front();
		const bool	 isBackwards = way == SearchWay::FromGoal;
		auto		 found = geometry::globe::pathThrough(
			  on->view(), isBackwards ? goal : route.start, isBackwards ? route.start : goal, kMoverRadiusMillimeters, beliefOf(route.who),
			  way == SearchWay::AsAsked && !route.isHopeless ? geometry::nav::kGoalSidePhase : 0
		  );
		if (!found.reachable) {
			return std::nullopt;
		}
		return FoundWay{.lengthMeters = found.cost / static_cast<double>(geometry::kMillimetersPerMeter), .waypoints = std::move(found.points)};
	}

	Walk InPlaceMesh::walkOf(const RouteReply& answer, const RouteRequest& route, std::uint64_t version) const {
		return walkOver(
			*versionNamed(version), answer.waypoints, kMoverRadiusMillimeters,
			route.who == Traveller::Colonist && sparse != SparseGround::Merged
		);
	}

} // namespace prototype
