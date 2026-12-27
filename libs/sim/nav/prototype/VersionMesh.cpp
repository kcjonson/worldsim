#include "VersionMesh.h"

#include "Memory.h"
#include "WalkCheck.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <set>
#include <stdexcept>
#include <utility>

namespace prototype {

	using geometry::globe::KindMesh;
	using geometry::globe::NavOutline;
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
		copies = {};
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

	void VersionMesh::gatherAsked(const GatherArgs& budget) {
		if (asked) {
			return;
		}
		Batch batch = asks.gather(askedWith(budget));
		landings.insert(landings.end(), batch.done.begin(), batch.done.end());
		if (batch.token != 0) {
			asked = std::move(batch);
		}
	}

	bool VersionMesh::restsOn(const Batch& batch, const ChunkGroup& group) const {
		if (std::ranges::find(batch.restsOn, group.batch.token) != batch.restsOn.end()) {
			return true;
		}
		// Ground brings the water of a chunk that is going again. With the old still there it would be in twice, and so dry.
		return !group.batch.removes.empty() && std::ranges::any_of(group.events, [&](const ChunkEvent& event) {
			return !event.isIn && std::ranges::any_of(batch.grounds, [&](std::uint32_t ground) {
				return std::ranges::find(play.grounds[ground].chunks, event.chunk) != play.grounds[ground].chunks.end();
			});
		});
	}

	VersionMesh::ChunkGroup VersionMesh::makeGroup(std::int64_t most, const std::vector<ChunkGroup>& others) {
		ChunkGroup				group;
		std::vector<NavOutline> borderRings;
		const auto				has = [](const ChunkGroup& each, std::int32_t chunk) {
			 return std::ranges::find(each.events, chunk, &ChunkEvent::chunk) != each.events.end();
		};
		while (group.size() < most && !chunkEvents.empty()) {
			const ChunkEvent event = chunkEvents.front();
			if (has(group, event.chunk) || std::ranges::any_of(others, [&](const ChunkGroup& each) { return has(each, event.chunk); })) {
				break;
			}
			chunkEvents.pop_front();
			group.events.push_back(event);
			if (event.isIn) {
				asks.addSparseWater(event.chunk, group.batch);
				borderRings.push_back(borderOf(map.country().chunks[static_cast<std::size_t>(event.chunk)]));
			} else {
				asks.dropSparseWater(event.chunk, group.batch);
				group.edits.removes.push_back(borders.at(event.chunk));
				borders.erase(event.chunk);
			}
		}
		rings.appendEdits(group.batch, group.edits);
		std::ranges::move(borderRings, std::back_inserter(group.edits.adds));
		return group;
	}

	std::int64_t VersionMesh::chunksUnderWay() const {
		return std::max<std::int64_t>(0, chunksBegun - budgets.chunks * static_cast<std::int64_t>(now - chunksBegunAt));
	}

	void VersionMesh::gather() {
		if (patch && patch->asked) {
			return;
		}
		const std::int64_t span = budgets.span;
		gatherAsked({.grounds = budgets.grounds * span, .solids = budgets.solids * span, .removals = budgets.removals * span});
		if (!asked && (patch || gaveWay)) {
			return;
		}

		std::vector<const ChunkGroup*> waiting;
		for (const std::vector<ChunkGroup>* some : {patch ? &patch->groups : nullptr, &groups}) {
			if (some != nullptr) {
				std::ranges::transform(*some, std::back_inserter(waiting), [](const ChunkGroup& each) { return &each; });
			}
		}
		Counted			  counted = asked ? asked->counted : Counted{};
		std::vector<bool> goes;
		for (const ChunkGroup* group : waiting) {
			goes.push_back(asked && restsOn(*asked, *group));
			counted.chunks += goes.back() ? group->size() : 0;
		}
		const std::int64_t room = budgets.chunks * span - chunksUnderWay();
		if (counted.chunks > room) {
			return;
		}
		const std::int64_t most = std::min(room, budgets.chunks * static_cast<std::int64_t>(budgets.stepsFor(counted)));
		bool			   isFull = false;
		for (std::size_t at = 0; at < waiting.size(); ++at) {
			if (goes[at]) {
				continue;
			}
			// None before one that was asked earlier, though it would fit.
			isFull = isFull || counted.chunks + waiting[at]->size() > most;
			goes[at] = !isFull;
			counted.chunks += isFull ? 0 : waiting[at]->size();
		}

		if (patch) {
			giveWay();
		}
		auto					next = std::make_unique<Patch>();
		std::vector<ChunkGroup> left;
		for (std::size_t at = 0; at < groups.size(); ++at) {
			(goes[at] ? next->groups : left).push_back(std::move(groups[at]));
		}
		groups = std::move(left);
		while (groups.empty() && next->groups.size() < static_cast<std::size_t>(span) && counted.chunks < most) {
			ChunkGroup group = makeGroup(std::min(budgets.chunks, most - counted.chunks), next->groups);
			if (group.events.empty()) {
				break;
			}
			counted.chunks += group.size();
			next->groups.push_back(std::move(group));
		}
		if (asked || !next->groups.empty()) {
			begin(std::move(next));
		}
	}

	void VersionMesh::gatherAll() {
		constexpr std::int64_t kChunksTogether = 8;
		gatherAsked({});
		auto next = std::make_unique<Patch>();
		next->groups = std::exchange(groups, {});
		if (ChunkGroup group = makeGroup(kChunksTogether, next->groups); !group.events.empty()) {
			next->groups.push_back(std::move(group));
		}
		if (asked || !next->groups.empty()) {
			begin(std::move(next));
		}
	}

	void VersionMesh::giveWay() {
		// Its thread may still read its edits, and those are copies.
		std::vector<ChunkGroup> first = std::exchange(patch->groups, {});
		std::ranges::move(groups, std::back_inserter(first));
		groups = std::move(first);
		gaveWay = std::move(patch);
		++timesGivenWay;
	}

	void VersionMesh::begin(std::unique_ptr<Patch> next) {
		const Batch	 nothing{};
		PatchRecord& record = next->record;
		next->asked = std::exchange(asked, std::nullopt);
		const Batch& batch = next->asked ? *next->asked : nothing;
		rings.appendEdits(batch, next->edits);
		for (const ChunkGroup& group : next->groups) {
			next->edits.adds.insert(next->edits.adds.end(), group.edits.adds.begin(), group.edits.adds.end());
			next->edits.removes.insert(next->edits.removes.end(), group.edits.removes.begin(), group.edits.removes.end());
			const auto arriving = static_cast<std::int32_t>(std::ranges::count_if(group.events, &ChunkEvent::isIn));
			record.chunksIn += arriving;
			record.chunksOut += static_cast<std::int32_t>(group.events.size()) - arriving;
		}
		Counted counted = batch.counted;
		counted.chunks = record.chunksIn + record.chunksOut;
		chunksBegun = chunksUnderWay() + counted.chunks;
		chunksBegunAt = now;
		record.count(batch);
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
		{
			const Waiting waiting(waits, WaitFor::Due);
			making.maker->worker.wait();
		}
		if (keeps != Kept::None) {
			copies.add(*making.mesh, *making.base, making.record.copiedBytes);
		}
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
		const Batch	 nothing{};
		const Batch& batch = landing.asked ? *landing.asked : nothing;
		auto		 next = report.added.begin();
		const auto	 landBatch = [&](const Batch& of, const std::vector<geometry::nav::DoorId>& doors) {
			  PatchReport ofBatch;
			  ofBatch.added.assign(next, next + static_cast<std::ptrdiff_t>(of.adds.size()));
			  ofBatch.doorsAdded = doors;
			  ofBatch.refused = report.refused;
			  rings.landed(of, ofBatch);
			  next += static_cast<std::ptrdiff_t>(of.adds.size());
		};
		landBatch(batch, report.doorsAdded);
		std::vector<Token> tokens;
		for (const ChunkGroup& group : landing.groups) {
			landBatch(group.batch, {});
			tokens.push_back(group.batch.token);
			for (const ChunkEvent& event : group.events) {
				if (event.isIn) {
					borders[event.chunk] = *next++;
				}
				landings.push_back({event.isIn ? AskKind::ChunkIn : AskKind::ChunkOut, static_cast<std::uint32_t>(event.chunk)});
			}
		}
		outlinesIn += static_cast<std::int64_t>(landing.edits.adds.size() + landing.edits.doorAdds.size()) -
					  static_cast<std::int64_t>(landing.edits.removes.size() + landing.edits.doorRemoves.size());
		const bool isGroundNewToAnimals = std::ranges::any_of(batch.grounds, [this](std::uint32_t ground) {
			return !std::ranges::all_of(play.grounds[ground].chunks, [this](std::int32_t chunk) { return borders.contains(chunk); });
		});
		openings.note(batch, isGroundNewToAnimals, landing.record.chunksIn > 0);
		if (landing.asked) {
			tokens.push_back(batch.token);
		}
		// A batch rests only on those gathered before it.
		std::ranges::sort(tokens);
		for (const Token token : tokens) {
			const std::vector<Landing> brought = asks.landed(token);
			landings.insert(landings.end(), brought.begin(), brought.end());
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
		chunksBegun = 0;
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
		const bool wasHeld = asked.has_value();
		holds.wallsAsked += wasHeld ? static_cast<std::int64_t>(requests.structures.size()) : 0;
		gather();
		if (asked) {
			++holds.steps;
			holds.wallsHeld += wasHeld ? 0 : static_cast<std::int64_t>(asked->structures.size());
		}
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
		counts.holds = holds;
		counts.copies = copies;
	}

	bool VersionMesh::isChunkComing(const Place& place) const {
		const auto isArriving = [chunk = map.chunkAt(place)](const ChunkEvent& event) {
			return event.isIn && event.chunk == chunk;
		};
		const auto brings = [&](const ChunkGroup& group) {
			return std::ranges::any_of(group.events, isArriving);
		};
		return std::ranges::any_of(chunkEvents, isArriving) || std::ranges::any_of(groups, brings) ||
			   (patch && std::ranges::any_of(patch->groups, brings));
	}

	bool VersionMesh::isIdle() const {
		return !sweeper.isBusy() && routes.isIdle() &&
			   std::ranges::none_of(makers, [](const Maker& maker) { return maker.worker.isBusy(); });
	}

	void VersionMesh::settle() {
		landAll();
		while (asks.hasWork() || asked || !chunkEvents.empty() || !groups.empty()) {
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
