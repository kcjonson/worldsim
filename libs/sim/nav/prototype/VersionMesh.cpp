#include "VersionMesh.h"

#include "KindSearch.h"
#include "Memory.h"
#include "WalkCheck.h"

#include <nav/NavInputBuilder.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <iterator>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>

namespace prototype {

	using geometry::globe::KindMesh;
	using geometry::globe::KindWorkspace;
	using geometry::globe::NavOutline;
	using geometry::globe::PatchEdits;
	using geometry::globe::Place;
	using geometry::globe::SpaceBox;
	using geometry::nav::BeliefFilter;

	namespace {

		// A patch stores widths up to the largest clearance from what it changes, and each hangs on what is as far again. The
		// rest is for places a cut moves.
		constexpr std::int64_t kApartMillimeters = 2 * geometry::nav::kDefaultMaxClearanceMm + 100;

		// These three are InPlaceMesh.cpp's.
		NavOutline borderOf(const CountryChunk& chunk) {
			return {.ring = chunk.border, .blocked = false, .provenanceId = geometry::globe::kSparseGround};
		}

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

		bool holds(const SpaceBox& outer, const SpaceBox& inner) {
			return outer.low.x <= inner.low.x && outer.low.y <= inner.low.y && outer.low.z <= inner.low.z && outer.high.x >= inner.high.x &&
				   outer.high.y >= inner.high.y && outer.high.z >= inner.high.z;
		}

		bool areNear(const std::vector<SpaceBox>& some, const std::vector<SpaceBox>& others) {
			return std::ranges::any_of(some, [&others](const SpaceBox& box) {
				const SpaceBox grown = box.grown(kApartMillimeters);
				return std::ranges::any_of(others, [&grown](const SpaceBox& other) { return other.meets(grown); });
			});
		}

	} // namespace

	VersionMesh::VersionMesh(const VariantArgs& args, bool isColonistsFirst)
		: map(args.map),
		  play(args.play),
		  waits(args.waits),
		  budgets(args.budgets),
		  keeps(args.keeps),
		  asks(args.map, args.play),
		  grounds{.each = args.budgets.grounds},
		  solids{.each = args.budgets.solids},
		  removals{.each = args.budgets.removals},
		  chunks{.each = args.budgets.chunks},
		  routes(
			  VersionRoutes::Args{
				  .budgets = args.budgets,
				  .waits = args.waits,
				  .isColonistsFirst = isColonistsFirst,
				  .beliefOf = [this](Traveller who) { return beliefOf(who); },
				  .isComing =
					  [this](const RouteRequest& route, const Place& place) {
						  return asks.isComing(place) || (route.who == Traveller::Animal && isChunkComing(place));
					  },
			  }
		  ) {
		auto first = std::make_shared<KindMesh>(
			map.country().planet, geometry::globe::KindMeshArgs{.componentOpenTags = {}, .hasSparseGround = true, .areas = kAreas}
		);
		first->finish({}, *joinWorkspace);
		newest = std::move(first);
	}

	VersionMesh::~VersionMesh() {
		joiner.wait();
		for (Maker& maker : makers) {
			maker.worker.wait();
		}
		sweeper.wait();
		std::fprintf(
			stderr,
			"versions: patches held back %lld, joined %lld, made again %lld\n",
			static_cast<long long>(counts.held),
			static_cast<long long>(counts.joined),
			static_cast<long long>(counts.madeAgain)
		);
	}

	void VersionMesh::prepare() {
		for (const std::int32_t chunk : std::set<std::int32_t>(play.chunksBefore.begin(), play.chunksBefore.end())) {
			chunkEvents.push_back({chunk, true});
		}
		constexpr std::size_t kTogether = 16;
		for (std::size_t at = 0; at < play.groundsBefore.size() || !chunkEvents.empty(); at += kTogether) {
			for (std::size_t each = at; each < std::min(at + kTogether, play.groundsBefore.size()); ++each) {
				asks.askBefore(play.groundsBefore[each]);
			}
			gather(false);
			landAll();
		}
		while (asks.hasWork()) {
			gather(false);
			landAll();
		}
		landings.clear();
		patches.clear();
	}

	void VersionMesh::noteChunks(const Requests& requests) {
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

	void VersionMesh::gather(bool isWithinBudgets) {
		// Each step begins with the next area, so that none has the budgets to itself.
		for (std::int32_t each = 0; each < kAreas && out.size() < kMostPatches; ++each) {
			const std::int32_t area = static_cast<std::int32_t>((now + static_cast<Step>(each)) % static_cast<Step>(kAreas));
			if (std::ranges::any_of(out, [area](const auto& patch) { return patch->record.area == area; })) {
				continue;
			}
			if (isWithinBudgets) {
				gatherFor(
					area,
					{.grounds = grounds.left(budgets.span), .solids = solids.left(budgets.span), .removals = removals.left(budgets.span)},
					chunks.left(budgets.span)
				);
			} else {
				constexpr std::int64_t kChunksTogether = 8;
				gatherFor(area, {}, kChunksTogether);
			}
		}
	}

	void VersionMesh::gatherFor(std::int32_t area, GatherArgs budget, std::int64_t chunkBudget) {
		auto patch = std::make_unique<Patch>();
		budget.isCovered = [this](const GroundAsk& ask) {
			return newest->groundCovers(ask.outline.ring);
		};
		budget.coverVersion = newest->epoch();
		budget.mayTake = [this, area](const Place& place) {
			return areaOf(place) == area;
		};
		Batch& batch = patch->batch;
		batch = asks.gather(budget);
		landings.insert(landings.end(), batch.done.begin(), batch.done.end());
		for (auto at = chunkEvents.begin(); at != chunkEvents.end() && static_cast<std::int64_t>(patch->events.size()) < chunkBudget;) {
			if (areaOf(at->chunk) != area) {
				++at;
				continue;
			}
			if (at->isIn) {
				asks.addSparseWater(at->chunk, batch);
				++patch->record.chunksIn;
			} else {
				asks.dropSparseWater(at->chunk, batch);
				++patch->record.chunksOut;
			}
			patch->events.push_back(*at);
			at = chunkEvents.erase(at);
		}
		if (batch.token == 0 && patch->events.empty()) {
			return;
		}
		patch->record.startedAt = now;
		patch->record.area = area;
		patch->record.count(batch);
		grounds.under += patch->record.grounds - patch->record.urgentGrounds;
		solids.under += patch->record.solids - patch->record.urgentSolids;
		removals.under += patch->record.removals;
		chunks.under += static_cast<std::int64_t>(patch->events.size());

		noteBoxes(*patch);
		for (const std::unique_ptr<Patch>& earlier : out) {
			const bool isRestedOn = std::ranges::find(batch.restsOn, earlier->batch.token) != batch.restsOn.end();
			if (isRestedOn || areNear(patch->boxes, earlier->boxes)) {
				patch->after.push_back(earlier.get());
			}
		}
		counts.held += patch->after.empty() ? 0 : 1;
		patch->maker = &*std::ranges::find(makers, false, &Maker::isTaken);
		patch->maker->isTaken = true;
		out.push_back(std::move(patch));
	}

	void VersionMesh::noteBoxes(Patch& patch) {
		const geometry::globe::Planet& planet = map.country().planet;
		const auto					   note = [&patch](const SpaceBox& box) {
			// Most trees stand on ground that comes with them.
			if (std::ranges::none_of(patch.boxes, [&box](const SpaceBox& other) { return holds(other, box); })) {
				patch.boxes.push_back(box);
			}
		};
		const auto noteGone = [&](OutlineId id) {
			note(boxOf.at(id));
			boxOf.erase(id);
		};
		for (const ChunkEvent& event : patch.events) {
			note(boxRound(planet, map.country().chunks[static_cast<std::size_t>(event.chunk)].border));
		}
		for (const bool isBlocked : {false, true}) {
			for (const Batch::Add& add : patch.batch.adds) {
				if (add.outline->blocked == isBlocked) {
					note(boxOf[add.id] = boxRound(planet, add.outline->ring));
				}
			}
		}
		for (const Batch::DoorAdd& add : patch.batch.doorAdds) {
			note(boxOf[add.id] = boxRound(planet, std::array{add.door->a, add.door->b}));
		}
		std::ranges::for_each(patch.batch.removes, noteGone);
		std::ranges::for_each(patch.batch.doorRemoves, noteGone);
	}

	void VersionMesh::beginPatches() {
		for (const std::unique_ptr<Patch>& each : out) {
			Patch& patch = *each;
			if (patch.hasBegun || !patch.after.empty()) {
				continue;
			}
			// Not sooner: what it takes out may only have come in with the ones it waited for.
			rings.appendEdits(patch.batch, patch.edits);
			for (const ChunkEvent& event : patch.events) {
				if (event.isIn) {
					patch.edits.adds.push_back(borderOf(map.country().chunks[static_cast<std::size_t>(event.chunk)]));
				} else {
					patch.edits.removes.push_back(borders.at(event.chunk));
					borders.erase(event.chunk);
				}
			}
			Counted counted = patch.batch.counted;
			counted.chunks = static_cast<std::int64_t>(patch.events.size());
			patch.record.dueAt = now + budgets.stepsFor(counted);
			patch.base = newest;
			patch.hasBegun = true;
			patch.maker->worker.start([&patch] { make(patch); });
		}
	}

	void VersionMesh::makeOn(Patch& patch, const MeshVersion& base, const std::shared_ptr<KindWorkspace>& workspace) {
		const Clock::time_point begun = Clock::now();
		const CountAllocations	counted;
		patch.mesh = base->fork(patch.record.area, workspace);
		patch.record.copiedBytes += counted.bytes();
		const Clock::time_point forked = Clock::now();
		patch.report = patch.mesh->patchGround(patch.edits);
		const Clock::time_point patched = Clock::now();
		patch.mesh->refreshWidths();
		patch.record.meshSeconds += secondsBetween(forked, patched);
		patch.record.widthsSeconds += secondsSince(patched);
		patch.record.copySeconds += secondsBetween(begun, forked) + patch.mesh->shares().copySeconds();
		patch.record.copiedBytes += patch.mesh->shares().copiedBytes();
	}

	void VersionMesh::make(Patch& patch) {
		const WorkTimer timer(patch.record.time);
		makeOn(patch, patch.base, patch.maker->workspace);
		patch.record.linesCut = patch.report.linesCut;
		patch.record.trianglesChanged = static_cast<std::int64_t>(patch.report.changes.size());
	}

	void VersionMesh::join() {
		MeshVersion on = newest;
		for (Patch* const patch : due) {
			patch->maker->worker.wait();
			WorkTime time;
			{
				const WorkTimer timer(time);
				if (patch->base != on) {
					std::shared_ptr<KindMesh> joined = on->fork(patch->record.area, joinWorkspace);
					if (joined->takeOver(*patch->base, *patch->mesh)) {
						patch->record.copySeconds += joined->shares().copySeconds();
						patch->record.copiedBytes += joined->shares().copiedBytes();
						joinedAway.push_back(std::exchange(patch->mesh, std::move(joined)));
						++counts.joined;
					} else {
						joinedAway.push_back(std::move(patch->mesh));
						makeOn(*patch, on, joinWorkspace);
						++counts.madeAgain;
					}
				}
				patch->mesh->finish(patch->report, *joinWorkspace);
			}
			// The record has one stretch of time, so this counts as a longer making.
			patch->record.time.ended += time.ended - time.began;
			patch->record.time.processorSeconds += time.processorSeconds;
			on = patch->mesh;
		}
	}

	void VersionMesh::land(Patch& patch) {
		rings.landed(patch.batch, patch.report);
		if (patch.report.added.size() != patch.edits.adds.size()) {
			throw std::logic_error("a patch refused some of what was asked");
		}
		std::size_t next = patch.batch.adds.size();
		for (const ChunkEvent& event : patch.events) {
			if (event.isIn) {
				borders[event.chunk] = patch.report.added[next++];
			}
			landings.push_back({event.isIn ? AskKind::ChunkIn : AskKind::ChunkOut, static_cast<std::uint32_t>(event.chunk)});
		}
		outlinesIn += static_cast<std::int64_t>(patch.edits.adds.size() + patch.edits.doorAdds.size()) -
					  static_cast<std::int64_t>(patch.edits.removes.size() + patch.edits.doorRemoves.size());
		if (patch.batch.token != 0) {
			const std::vector<Landing> brought = asks.landed(patch.batch.token);
			landings.insert(landings.end(), brought.begin(), brought.end());
		}
		patches.push_back(patch.record);
		release(std::exchange(newest, std::move(patch.mesh)));
		release(std::move(patch.base));
		patch.maker->isTaken = false;
		for (const std::unique_ptr<Patch>& other : out) {
			std::erase(other->after, &patch);
		}
	}

	void VersionMesh::landDue() {
		if (due.empty()) {
			return;
		}
		const bool isLate = joiner.isBusy();
		{
			const Waiting waiting(waits, WaitFor::Due);
			joiner.wait();
		}
		for (Patch* const patch : due) {
			patch->record.isLate = isLate;
			land(*patch);
		}
		std::erase_if(out, [this](const auto& patch) { return std::ranges::find(due, patch.get()) != due.end(); });
		due.clear();
		std::ranges::move(std::exchange(joinedAway, {}), std::back_inserter(releasing));
	}

	void VersionMesh::landAll() {
		joiner.wait();
		landDue();
		while (!out.empty()) {
			beginPatches();
			for (const std::unique_ptr<Patch>& patch : out) {
				if (patch->hasBegun) {
					due.push_back(patch.get());
				}
			}
			join();
			landDue();
			releasing.clear(); // no step ends in here, and a whole planet's versions would pile up
		}
	}

	void VersionMesh::beginStep(Step step, const Requests& requests) {
		const Step passed = step - now;
		now = step;
		for (Load* load : {&grounds, &solids, &removals, &chunks}) {
			load->pass(passed);
		}
		std::ranges::move(std::exchange(named, {}), std::back_inserter(releasing));
		landDue();
		routes.land(now, newest);
		routes.begin(now, newest);
		asks.ask(requests);
		noteChunks(requests);
		gather(true);
		beginPatches();
		for (const std::unique_ptr<Patch>& patch : out) {
			if (patch->hasBegun && patch->record.dueAt <= now + 1) {
				due.push_back(patch.get());
			}
		}
		if (!due.empty()) {
			joiner.start([this] { join(); });
		}
	}

	void VersionMesh::endStep() {
		if (!releasing.empty() && !sweeper.isBusy()) {
			sweeper.start([versions = std::make_shared<std::vector<MeshVersion>>(std::exchange(releasing, {}))] { versions->clear(); });
		}
	}

	bool VersionMesh::isChunkComing(const Place& place) const {
		const auto isArriving = [chunk = map.chunkAt(place)](const ChunkEvent& event) {
			return event.isIn && event.chunk == chunk;
		};
		return std::ranges::any_of(chunkEvents, isArriving) ||
			   std::ranges::any_of(out, [&](const auto& patch) { return std::ranges::any_of(patch->events, isArriving); });
	}

	// InPlaceMesh's.
	BeliefFilter VersionMesh::beliefOf(Traveller who) const {
		return who == Traveller::Colonist ? BeliefFilter{}
										  : BeliefFilter{.knownSegments = &asks.walls(), .knownOpenings = &asks.openings()};
	}

	void VersionMesh::askRoute(const RouteRequest& route) {
		routes.ask(route, newest);
	}

	void VersionMesh::takeAnswers(std::vector<RouteReply>& answers) {
		std::vector<RouteReply> ready = routes.takeAnswers();
		std::ranges::sort(ready, {}, &RouteReply::id);
		std::ranges::move(ready, std::back_inserter(answers));
		// Every version an answer names is among these, but for the newest.
		std::ranges::move(routes.takeLeft(), std::back_inserter(keeps == Kept::Few ? named : releasing));
	}

	bool VersionMesh::isOpenGround(const Place& place) {
		const std::int32_t triangle = newest->locateDetailed(place);
		return triangle >= 0 && geometry::nav::truthTraversable(newest->triangles()[static_cast<std::size_t>(triangle)]);
	}

	bool VersionMesh::isIdle() const {
		return !joiner.isBusy() && !sweeper.isBusy() && routes.isIdle() &&
			   std::ranges::none_of(makers, [](const Maker& maker) { return maker.worker.isBusy(); });
	}

	void VersionMesh::settle() {
		landAll();
		while (asks.hasWork() || !chunkEvents.empty()) {
			gather(false);
			landAll();
		}
		routes.settle(newest);
	}

	MeshFacts VersionMesh::facts() const {
		return factsOf(*newest);
	}

	MeshFacts VersionMesh::factsMadeFresh() const {
		PatchEdits edits;
		asks.appendAllIn(edits);
		for (const auto& [chunk, ring] : borders) {
			edits.adds.push_back(borderOf(map.country().chunks[static_cast<std::size_t>(chunk)]));
		}
		KindMesh fresh(newest->globe(), {.componentOpenTags = {}, .hasSparseGround = true});
		fresh.applyPatch(edits);
		return factsOf(fresh);
	}

	// A copy that shares nothing, as for variant one.
	MeshSize VersionMesh::size() const {
		const CountAllocations counted;
		const KindMesh		   copy(*newest);
		return {
			.triangles = newest->liveTriangleCount(), .vertices = newest->vertexSlots(), .outlines = outlinesIn, .bytes = counted.bytes()
		};
	}

	std::int64_t VersionMesh::bytesForOld() const {
		const geometry::globe::ShareWriter& shares = newest->shares();
		return std::max<std::int64_t>(0, shares.sharedLedger()->bytes - shares.sharedLedger()->unfinished - shares.heldBytes());
	}

	MeshVersion VersionMesh::versionNamed(std::uint64_t version) const {
		if (version == newest->epoch()) {
			return newest;
		}
		const auto found = std::ranges::find_if(named, [version](const MeshVersion& each) { return each->epoch() == version; });
		if (found == named.end()) {
			throw std::logic_error("a version is asked for that nobody has kept");
		}
		return *found;
	}

	std::optional<FoundWay> VersionMesh::searchAgain(std::uint64_t version, const RouteRequest& route, SearchWay way) const {
		const MeshVersion on = versionNamed(version);
		const Place&	  goal = route.goals.front();
		const bool		  isBackwards = way == SearchWay::FromGoal;
		auto			  found = geometry::globe::pathThrough(
			 on->view(),
			 isBackwards ? goal : route.start,
			 isBackwards ? route.start : goal,
			 kMoverRadiusMillimeters,
			 beliefOf(route.who),
			 way == SearchWay::AsAsked && !route.isHopeless ? geometry::nav::kGoalSidePhase : 0
		 );
		if (!found.reachable) {
			return std::nullopt;
		}
		return FoundWay{
			.lengthMeters = found.cost / static_cast<double>(geometry::kMillimetersPerMeter), .waypoints = std::move(found.points)
		};
	}

	Walk VersionMesh::walkOf(const RouteReply& answer, const RouteRequest& route, std::uint64_t version) const {
		return walkOver(*versionNamed(version), answer.waypoints, kMoverRadiusMillimeters, route.who == Traveller::Colonist);
	}

} // namespace prototype
