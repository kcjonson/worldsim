#include "InPlaceMesh.h"

#include <globe/PathQuery.h>
#include <nav/globe/NavOutlines.h>

#include <algorithm>
#include <iterator>
#include <map>
#include <stdexcept>
#include <utility>

namespace prototype {

	using geometry::globe::NavOutline;
	using geometry::globe::PatchableMesh;
	using geometry::globe::PatchEdits;
	using geometry::globe::Place;
	using geometry::nav::BeliefFilter;
	using geometry::nav::RingId;

	namespace {

		constexpr std::size_t kChunksPerPatch = 1;

		NavOutline borderOf(const CountryChunk& chunk) {
			return {.ring = chunk.border, .blocked = false, .provenanceId = -3}; // nav::kProvenanceBorder
		}

		MeshFacts factsOf(const PatchableMesh& mesh, const PatchableMesh* detailed) {
			MeshFacts  facts;
			const auto side = [&](std::int32_t triangle) {
				const auto& at = mesh.triangles()[static_cast<std::size_t>(triangle)];
				SideFacts	out{
					  .kind = GroundKind::Detailed, .blocker = at.faceBlocker, .opening = at.faceOpening, .isFord = nav::globe::isInFord(mesh, triangle)
				  };
				if (detailed != nullptr) {
					glm::dvec3 middle(0.0);
					for (const std::uint32_t corner : at.v) {
						middle += glm::normalize(glm::dvec3(directionOf(mesh.vertices()[corner])));
					}
					out.kind = detailed->locate(placeToward(mesh.globe(), middle)) >= 0 ? GroundKind::Detailed : GroundKind::Sparse;
				}
				return out;
			};
			for (std::int32_t triangle = 0; triangle < static_cast<std::int32_t>(mesh.triangles().size()); ++triangle) {
				if (!mesh.triangleLive(triangle)) {
					continue;
				}
				const auto&				 at = mesh.triangles()[static_cast<std::size_t>(triangle)];
				std::optional<SideFacts> here;
				for (std::size_t edge = 0; edge < 3; ++edge) {
					if (!mesh.edgeSources(triangle, static_cast<int>(edge)).empty()) {
						here = here ? here : side(triangle);
						facts.push_back({mesh.vertices()[at.v[edge]], mesh.vertices()[at.v[(edge + 1) % 3]], *here});
					}
				}
			}
			std::ranges::sort(facts);
			return facts;
		}

	} // namespace

	InPlaceMesh::InPlaceMesh(const VariantArgs& args, SparseGround sparse)
		: map(args.map),
		  play(args.play),
		  waits(args.waits),
		  sparse(sparse),
		  mesh(args.map.country().planet),
		  asks(args.map, args.play) {
		if (sparse != SparseGround::None) {
			fence.emplace(args.map.country().planet, sparse == SparseGround::Fenced);
		}
	}

	InPlaceMesh::~InPlaceMesh() {
		patchWorker.wait();
		routeWorker.wait();
	}

	void InPlaceMesh::prepare() {
		if (sparse != SparseGround::None) {
			for (const std::int32_t chunk : play.chunksBefore) {
				chunkEvents.push_back({chunk, true});
			}
		}
		constexpr std::size_t kTogether = 16;
		for (std::size_t at = 0; at < play.groundsBefore.size() || !chunkEvents.empty(); at += kTogether) {
			for (std::size_t each = at; each < std::min(at + kTogether, play.groundsBefore.size()); ++each) {
				asks.askBefore(play.groundsBefore[each]);
			}
			Job job = gather(AskBudget::unlimited(), kChunksPerPatch);
			make(job);
			land(job);
		}
		landings.clear();
		patches.clear();
		routeReports.clear();
	}

	void InPlaceMesh::noteChunks(const TickRequests& requests) {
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

	InPlaceMesh::Job InPlaceMesh::gather(const AskBudget& budget, std::size_t chunkBudget) {
		Job job;
		job.record.startedAt = now;
		job.edits = asks.gather(detailed(), budget);
		for (const std::uint32_t ground : asks.groundsGathered()) {
			job.discs.push_back(play.grounds[ground].outline);
		}
		job.record.grounds = static_cast<std::int32_t>(job.discs.size());
		job.record.obstacles = static_cast<std::int32_t>(asks.obstaclesGathered());
		for (std::size_t count = 0; count < chunkBudget && !chunkEvents.empty(); ++count) {
			const ChunkEvent event = chunkEvents.front();
			chunkEvents.pop_front();
			if (event.isIn) {
				asks.addSparseWater(event.chunk, job.edits);
				++job.record.chunksIn;
			} else {
				asks.dropSparseWater(event.chunk, job.edits);
				job.edits.removes.push_back(borders.at(event.chunk));
				borders.erase(event.chunk);
				++job.record.chunksOut;
			}
			job.events.push_back(event);
		}
		job.asked = job.edits.adds.size();
		for (const ChunkEvent& event : job.events) {
			if (event.isIn) {
				job.edits.adds.push_back(borderOf(map.country().chunks[static_cast<std::size_t>(event.chunk)]));
			}
		}
		return job;
	}

	void InPlaceMesh::make(Job& job) {
		if (fence) {
			const Clock::time_point begun = Clock::now();
			fence->addGround(job.discs);
			for (const ChunkEvent& event : job.events) {
				if (event.isIn) {
					fence->addChunk(event.chunk, map.country().chunks[static_cast<std::size_t>(event.chunk)].border);
				} else {
					fence->dropChunk(event.chunk);
				}
			}
			fence->gather(job.edits);
			job.record.sparseSeconds = secondsSince(begun);
		}
		const Clock::time_point begun = Clock::now();
		job.patched = mesh.applyPatch(job.edits);
		job.record.meshSeconds = secondsSince(begun);
		const Clock::time_point patched = Clock::now();
		job.widths = mesh.refreshWidths();
		job.record.widthsSeconds = secondsSince(patched);
		job.record.linesCut = job.patched.linesCut;
		job.record.trianglesChanged = static_cast<std::int64_t>(job.patched.changes.size());
	}

	void InPlaceMesh::land(Job& job) {
		if (job.patched.added.size() != job.edits.adds.size() || job.patched.refused != 0) {
			throw std::logic_error("a patch refused some of what was asked");
		}
		outlinesIn += static_cast<std::int64_t>(job.edits.adds.size() + job.edits.doorAdds.size()) -
					  static_cast<std::int64_t>(job.edits.removes.size() + job.edits.doorRemoves.size());
		const std::span<const RingId> added(job.patched.added);
		std::size_t					  next = job.asked;
		for (const ChunkEvent& event : job.events) {
			landings.push_back({event.isIn ? AskKind::ChunkIn : AskKind::ChunkOut, static_cast<std::uint32_t>(event.chunk)});
			if (event.isIn) {
				borders[event.chunk] = added[next++];
			}
		}
		if (fence) {
			fence->landed(added.subspan(next));
		}
		geometry::globe::PatchReport asked;
		asked.added.assign(added.begin(), added.begin() + static_cast<std::ptrdiff_t>(job.asked));
		asked.doorsAdded = job.patched.doorsAdded;
		for (const Landing& landing : asks.landed(asked)) {
			landings.push_back(landing);
			job.record.structures += landing.kind == AskKind::Structure ? 1 : 0;
		}
		patches.push_back(job.record);
		routeReports.push_back(std::move(job.patched));
		routeReports.push_back(std::move(job.widths));
	}

	void InPlaceMesh::join() {
		if (!running) {
			return;
		}
		{
			const Waiting waiting(waits);
			patchWorker.wait();
		}
		land(*running);
		running.reset();
	}

	void InPlaceMesh::beginTick(Tick tick, const TickRequests& requests) {
		now = tick;
		join();
		{
			const Waiting waiting(waits);
			routeWorker.wait();
		}
		for (const geometry::globe::PatchReport& report : routeReports) {
			routes.note(report);
		}
		routeReports.clear();
		if (routes.admit()) {
			routeWorker.start([this] { routes.runSlice(mesh.view()); });
		}
		collectAnswers();
		asks.ask(requests);
		noteChunks(requests);
		AskBudget budget;
		budget.holdGrounds = routes.holdsGrounds();
		gathered = gather(budget, kChunksPerPatch);
	}

	void InPlaceMesh::endTick() {
		if (!gathered) {
			return;
		}
		if (gathered->isEmpty()) {
			gathered.reset();
			for (const Landing& landing : asks.landed({})) {
				landings.push_back(landing);
			}
			return;
		}
		running = std::exchange(gathered, std::nullopt);
		patchWorker.start([this] {
			const Clock::time_point begun = Clock::now();
			routeWorker.wait();
			running->record.blockedSeconds = secondsSince(begun);
			make(*running);
		});
	}

	bool InPlaceMesh::isComing(const Place& place) const {
		if (asks.isComing(place)) {
			return true;
		}
		const auto isArriving = [chunk = map.chunkAt(place)](const ChunkEvent& event) { return event.isIn && event.chunk == chunk; };
		return std::ranges::any_of(chunkEvents, isArriving) || (gathered && std::ranges::any_of(gathered->events, isArriving));
	}

	void InPlaceMesh::askRoute(const RouteRequest& route) {
		join();
		nav::globe::RouteAsk ask{.start = route.start, .goals = route.goals, .radiusMillimeters = kMoverRadiusMillimeters, .belief = {}};
		std::vector<Place>	 goals;
		if (route.who == Traveller::Animal) {
			// Knows every wall and door, and no fence.
			ask.belief = BeliefFilter{.knownSegments = &asks.walls(), .knownOpenings = &asks.openings()};
		} else if (sparse == SparseGround::Fenced) {
			// Labels read any wall as open, the fence too, so what is past it is turned away here.
			const PatchableMesh& ground = fence->detailed();
			const std::int32_t	 start = ground.locate(route.start);
			bool				 isAwaited = start < 0 && asks.isComing(route.start);
			for (const Place& goal : route.goals) {
				const std::int32_t at = ground.locate(goal);
				if (start >= 0 && at >= 0 && ground.components().sameComponent(start, at)) {
					goals.push_back(goal);
				}
				isAwaited = isAwaited || (at < 0 && asks.isComing(goal));
			}
			if (goals.empty()) {
				ready.push_back({.id = route.id, .outcome = isAwaited ? nav::RouteOutcome::AwaitingMesh : nav::RouteOutcome::NoKnownWay});
				return;
			}
			ask.goals = goals;
		}
		const nav::RouteTicket ticket = routes.request(mesh, ask, [this](const Place& place) { return isComing(place); });
		tickets.emplace(ticket, route.id);
		// One that needs no search has its answer now.
		if (auto answer = routes.take(ticket)) {
			ready.push_back({.id = route.id, .outcome = answer->outcome, .goal = answer->goalIndex, .lengthMeters = answer->lengthMeters});
			tickets.erase(ticket);
		}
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
				 .restarts = answer->restarts,
				 .expansions = answer->expansions,
				 .waypoints = std::move(answer->waypoints)}
			);
			at = tickets.erase(at);
		}
	}

	void InPlaceMesh::takeAnswers(std::vector<RouteReply>& answers) {
		std::ranges::sort(ready, {}, &RouteReply::id);
		answers.insert(answers.end(), ready.begin(), ready.end());
		ready.clear();
	}

	bool InPlaceMesh::isOpenGround(const Place& place) {
		join();
		if (fence && fence->detailed().locate(place) < 0) {
			return false;
		}
		const std::int32_t triangle = mesh.locate(place);
		return triangle >= 0 && geometry::nav::truthTraversable(mesh.triangles()[static_cast<std::size_t>(triangle)]);
	}

	bool InPlaceMesh::isIdle() const {
		return !patchWorker.isBusy() && !routeWorker.isBusy();
	}

	void InPlaceMesh::settle() {
		do {
			join();
			routeWorker.wait();
			for (const geometry::globe::PatchReport& report : routeReports) {
				routes.note(report);
			}
			routeReports.clear();
			if (gathered) {
				Job job = std::move(*std::exchange(gathered, std::nullopt));
				if (!job.isEmpty()) {
					make(job);
					land(job);
				} else {
					for (const Landing& landing : asks.landed({})) {
						landings.push_back(landing);
					}
				}
			}
			while (asks.hasWork() || !chunkEvents.empty()) {
				Job job = gather(AskBudget::unlimited(), kChunksPerPatch);
				make(job);
				land(job);
			}
			for (const geometry::globe::PatchReport& report : routeReports) {
				routes.note(report);
			}
			routeReports.clear();
			if (routes.admit()) {
				routes.runSlice(mesh.view());
			}
			collectAnswers();
		} while (!tickets.empty());
	}

	MeshFacts InPlaceMesh::facts() const {
		return factsOf(mesh, fence && !borders.empty() ? &fence->detailed() : nullptr);
	}

	MeshFacts InPlaceMesh::factsMadeFresh() const {
		PatchEdits edits;
		asks.appendAllIn(edits);
		for (const auto& [chunk, ring] : borders) {
			edits.adds.push_back(borderOf(map.country().chunks[static_cast<std::size_t>(chunk)]));
		}
		std::optional<Fence> freshFence;
		if (fence) {
			freshFence.emplace(mesh.globe(), sparse == SparseGround::Fenced);
			std::vector<NavOutline> discs;
			for (const std::uint32_t ground : asks.groundsIn()) {
				discs.push_back(play.grounds[ground].outline);
			}
			freshFence->addGround(discs);
			for (const auto& [chunk, ring] : borders) {
				freshFence->addChunk(chunk, map.country().chunks[static_cast<std::size_t>(chunk)].border);
			}
			freshFence->gather(edits);
		}
		PatchableMesh fresh(mesh.globe());
		fresh.applyPatch(edits);
		return factsOf(fresh, freshFence && !borders.empty() ? &freshFence->detailed() : nullptr);
	}

	MeshSize InPlaceMesh::size() const {
		return {.triangles = mesh.liveTriangleCount(), .vertices = static_cast<std::int64_t>(mesh.vertices().size()), .outlines = outlinesIn};
	}

} // namespace prototype
