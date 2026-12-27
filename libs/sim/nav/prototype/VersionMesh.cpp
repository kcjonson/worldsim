#include "VersionMesh.h"

#include "Memory.h"
#include "WalkCheck.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <ranges>
#include <set>
#include <stdexcept>
#include <utility>

namespace prototype {

	using geometry::globe::KindMesh;
	using geometry::globe::PatchReport;
	using geometry::globe::Place;

	VersionMesh::VersionMesh(const VariantArgs& args, bool isColonistsFirst)
		: map(args.map),
		  play(args.play),
		  waits(args.waits),
		  budgets(args.budgets),
		  keeps(args.keeps),
		  asks(args.map, args.play),
		  routes(
			  VersionRoutes::Args{
				  .budgets = args.budgets,
				  .waits = args.waits,
				  .isColonistsFirst = isColonistsFirst,
				  .beliefOf = [this](Traveller who) { return beliefOf(asks, who); },
				  .openingsFor = [this](Traveller who) { return openings.countFor(who); },
				  .isComing =
					  [this](const RouteRequest& route, const Place& place) {
						  return asks.isComing(place) || (route.who == Traveller::Animal && isChunkComing(place));
					  },
			  }
		  ) {
		auto first = std::make_shared<KindMesh>(
			map.country().planet, geometry::globe::KindMeshArgs{.componentOpenTags = {}, .hasSparseGround = true, .isInVersions = true}
		);
		first->finish({}, *makers.front().workspace);
		newest = std::move(first);
	}

	VersionMesh::~VersionMesh() {
		for (Maker& maker : makers) {
			maker.worker.wait();
		}
		sweeper.wait();
	}

	void VersionMesh::prepare() {
		for (const std::int32_t chunk : std::set<std::int32_t>(play.chunksBefore.begin(), play.chunksBefore.end())) {
			chunkEvents.push_back({chunk, true});
		}
		constexpr std::size_t kTogether = 16;
		for (std::size_t at = 0; at < play.groundsBefore.size(); at += kTogether) {
			for (std::size_t each = at; each < std::min(at + kTogether, play.groundsBefore.size()); ++each) {
				asks.askBefore(play.groundsBefore[each]);
			}
			gatherAll();
			landAll();
		}
		while (!chunkEvents.empty()) {
			gatherAll();
			landAll();
		}
		landings.clear();
		patches.clear();
	}

	// InPlaceMesh's.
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

	GatherArgs VersionMesh::askedWith(GatherArgs budget) const {
		budget.isCovered = [this](const GroundAsk& ask) {
			return newest->groundCovers(ask.outline.ring);
		};
		budget.coverVersion = newest->epoch();
		return budget;
	}

	void VersionMesh::takeChunks(std::int64_t most, Batch& batch, Patch& next) {
		for (std::int64_t count = 0; count < most && !chunkEvents.empty(); ++count) {
			const ChunkEvent event = chunkEvents.front();
			chunkEvents.pop_front();
			if (event.isIn) {
				asks.addSparseWater(event.chunk, batch);
			} else {
				asks.dropSparseWater(event.chunk, batch);
			}
			next.events.push_back(event);
		}
	}

	void VersionMesh::gather() {
		if (patch && !patch->isChunksAlone) {
			return;
		}
		const std::int64_t span = budgets.span;
		auto			   next = std::make_unique<Patch>();
		Batch			   batch = asks.gather(
			 askedWith({.grounds = budgets.grounds * span, .solids = budgets.solids * span, .removals = budgets.removals * span})
		 );
		landings.insert(landings.end(), batch.done.begin(), batch.done.end());
		if (batch.token == 0) {
			if (patch || gaveWay || chunkEvents.empty()) {
				return;
			}
			next->isChunksAlone = true;
			takeChunks(budgets.chunks, batch, *next);
		} else if (!patch) {
			takeChunks(budgets.chunks * std::min<std::int64_t>(span, budgets.stepsFor(batch.counted)), batch, *next);
		}
		next->batches.push_back(std::move(batch));
		begin(std::move(next));
	}

	void VersionMesh::gatherAll() {
		constexpr std::int64_t kChunksTogether = 8;
		auto				   next = std::make_unique<Patch>();
		Batch				   batch = asks.gather(askedWith({}));
		landings.insert(landings.end(), batch.done.begin(), batch.done.end());
		takeChunks(kChunksTogether, batch, *next);
		if (batch.token != 0) {
			next->batches.push_back(std::move(batch));
			begin(std::move(next));
		}
	}

	void VersionMesh::giveWayTo(Patch& next) {
		std::ranges::move(patch->batches, std::back_inserter(next.batches));
		next.events = std::move(patch->events);
		// Its thread may still read these.
		next.edits.adds.insert(next.edits.adds.end(), patch->edits.adds.begin(), patch->edits.adds.end());
		next.edits.removes.insert(next.edits.removes.end(), patch->edits.removes.begin(), patch->edits.removes.end());
		gaveWay = std::move(patch);
		++timesGivenWay;
	}

	void VersionMesh::begin(std::unique_ptr<Patch> next) {
		rings.appendEdits(next->batches.front(), next->edits);
		if (patch) {
			giveWayTo(*next);
		} else {
			for (const ChunkEvent& event : next->events) {
				if (event.isIn) {
					next->edits.adds.push_back(borderOf(map.country().chunks[static_cast<std::size_t>(event.chunk)]));
				} else {
					next->edits.removes.push_back(borders.at(event.chunk));
					borders.erase(event.chunk);
				}
			}
		}
		Counted counted = next->batches.front().counted;
		counted.chunks = static_cast<std::int64_t>(next->events.size());
		PatchRecord& record = next->record;
		record.count(next->batches.front());
		record.chunksIn = static_cast<std::int32_t>(std::ranges::count_if(next->events, &ChunkEvent::isIn));
		record.chunksOut = static_cast<std::int32_t>(next->events.size()) - record.chunksIn;
		record.startedAt = now;
		record.dueAt = now + budgets.stepsFor(counted);
		next->base = newest;
		next->maker = gaveWay && gaveWay->maker == &makers.front() ? &makers.back() : &makers.front();
		patch = std::move(next);
		patch->maker->worker.start([making = patch.get()] { make(*making); });
	}

	void VersionMesh::make(Patch& making) {
		const WorkTimer			timer(making.record.time);
		const Clock::time_point begun = Clock::now();
		{
			const CountAllocations counted;
			making.mesh = making.base->fork(making.maker->workspace);
			making.record.copiedBytes = counted.bytes();
		}
		const Clock::time_point forked = Clock::now();
		making.report = making.mesh->patchGround(making.edits);
		const Clock::time_point patched = Clock::now();
		making.mesh->refreshWidths();
		making.record.meshSeconds = secondsBetween(forked, patched);
		making.record.widthsSeconds = secondsSince(patched);
		making.mesh->finish(making.report, *making.maker->workspace);
		// Last, as each of the steps before it copies pages.
		making.record.copySeconds = secondsBetween(begun, forked) + making.mesh->shares().copySeconds();
		making.record.copiedBytes += making.mesh->shares().copiedBytes();
		making.record.linesCut = making.report.linesCut;
		making.record.trianglesChanged = static_cast<std::int64_t>(making.report.changes.size());
	}

	void VersionMesh::waitFor(Patch& making) {
		making.record.isLate = making.maker->worker.isBusy();
		const Waiting waiting(waits, WaitFor::Due);
		making.maker->worker.wait();
	}

	void VersionMesh::letGoOf(Patch& done) {
		patches.push_back(done.record);
		if (done.mesh) {
			releasing.push_back(std::move(done.mesh));
		}
		releasing.push_back(std::move(done.base));
	}

	void VersionMesh::land(Patch& landing) {
		const PatchReport& report = landing.report;
		if (report.added.size() != landing.edits.adds.size()) {
			throw std::logic_error("a patch refused some of what was asked");
		}
		auto next = report.added.begin();
		for (const Batch& batch : landing.batches) {
			const auto	end = next + static_cast<std::ptrdiff_t>(batch.adds.size());
			PatchReport ofBatch;
			ofBatch.added.assign(next, end);
			// The other holds chunks alone, and those have no doors.
			ofBatch.doorsAdded = &batch == &landing.batches.front() ? report.doorsAdded : std::vector<geometry::nav::DoorId>{};
			ofBatch.refused = report.refused;
			rings.landed(batch, ofBatch);
			next = end;
		}
		for (const ChunkEvent& event : landing.events) {
			if (event.isIn) {
				borders[event.chunk] = *next++;
			}
			landings.push_back({event.isIn ? AskKind::ChunkIn : AskKind::ChunkOut, static_cast<std::uint32_t>(event.chunk)});
		}
		outlinesIn += static_cast<std::int64_t>(landing.edits.adds.size() + landing.edits.doorAdds.size()) -
					  static_cast<std::int64_t>(landing.edits.removes.size() + landing.edits.doorRemoves.size());
		const Batch& asked = landing.batches.front();
		const bool	 isGroundNewToAnimals = std::ranges::any_of(asked.grounds, [this](std::uint32_t ground) {
			  return !std::ranges::all_of(play.grounds[ground].chunks, [this](std::int32_t chunk) { return borders.contains(chunk); });
		  });
		openings.note(asked, isGroundNewToAnimals, landing.record.chunksIn > 0);
		// The chunks' first, as ground can rest on their water.
		for (const Batch& batch : landing.batches | std::views::reverse) {
			if (batch.token != 0) {
				const std::vector<Landing> brought = asks.landed(batch.token);
				landings.insert(landings.end(), brought.begin(), brought.end());
			}
		}
		newest = std::move(landing.mesh);
		letGoOf(landing);
	}

	void VersionMesh::landDue() {
		if (gaveWay && gaveWay->record.dueAt <= now) {
			waitFor(*gaveWay);
			letGoOf(*gaveWay);
			gaveWay.reset();
		}
		if (patch && patch->record.dueAt <= now) {
			waitFor(*patch);
			land(*patch);
			patch.reset();
		}
	}

	void VersionMesh::landAll() {
		const Step before = now;
		for (const std::unique_ptr<Patch>* each : {&gaveWay, &patch}) {
			now = *each ? std::max(now, (*each)->record.dueAt) : now;
		}
		landDue();
		now = before;
		releasing.clear(); // no step ends in here, and a whole planet's versions would pile up
	}

	void VersionMesh::beginStep(Step step, const Requests& requests) {
		now = step;
		std::ranges::move(std::exchange(named, {}), std::back_inserter(releasing));
		landDue();
		routes.land(now, newest);
		routes.begin(now, newest);
		asks.ask(requests);
		noteChunks(requests);
		gather();
	}

	void VersionMesh::endStep() {
		if (releasing.empty() || sweeper.isBusy()) {
			return;
		}
		swept = std::exchange(releasing, {});
		sweeper.start([this, &time = sweeps.emplace_back()] {
			const WorkTimer timer(time);
			swept.clear();
		});
	}

	void VersionMesh::takeAnswers(std::vector<RouteReply>& answers) {
		std::vector<RouteReply> ready = routes.takeAnswers();
		std::ranges::sort(ready, {}, &RouteReply::id);
		std::ranges::move(ready, std::back_inserter(answers));
		// Every version an answer names is among these, but for the newest.
		std::ranges::move(routes.takeLeft(), std::back_inserter(keeps == Kept::Few ? named : releasing));
	}

	void VersionMesh::takeVersionCounts(VersionCounts& counts) {
		for (Maker& maker : makers) {
			maker.worker.wait();
			counts.scratchBytes += maker.workspace->bytes();
		}
		sweeper.wait();
		endStep();
		sweeper.wait();
		counts.freeing = std::exchange(sweeps, {});
		counts.searches = routes.counts();
		counts.gaveWay = timesGivenWay;
	}

	bool VersionMesh::isChunkComing(const Place& place) const {
		const auto isArriving = [chunk = map.chunkAt(place)](const ChunkEvent& event) {
			return event.isIn && event.chunk == chunk;
		};
		return std::ranges::any_of(chunkEvents, isArriving) || (patch && std::ranges::any_of(patch->events, isArriving));
	}

	bool VersionMesh::isIdle() const {
		return !sweeper.isBusy() && routes.isIdle() &&
			   std::ranges::none_of(makers, [](const Maker& maker) { return maker.worker.isBusy(); });
	}

	void VersionMesh::settle() {
		landAll();
		while (asks.hasWork() || !chunkEvents.empty()) {
			gatherAll();
			landAll();
		}
		routes.settle(newest);
	}

	std::int64_t VersionMesh::bytesForOld() const {
		const geometry::globe::ShareWriter& shares = newest->shares();
		return shares.sharedLedger()->bytes - shares.heldBytes();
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
		return searchOn(*versionNamed(version), route, way, beliefOf(asks, route.who));
	}

	Walk VersionMesh::walkOf(const RouteReply& answer, const RouteRequest& route, std::uint64_t version) const {
		return walkOver(*versionNamed(version), answer.waypoints, kMoverRadiusMillimeters, route.who == Traveller::Colonist);
	}

} // namespace prototype
