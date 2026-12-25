#include "ChunkLoader.h"

#include <cedar/utils/Log.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cassert>
#include <exception>
#include <iterator>
#include <utility>

namespace world::globe {

	using geometry::globe::groundDistanceMeters;
	using geometry::globe::Place;

	namespace {

		// How many chunks are handed to the workers at once: enough that none is idle between two updates.
		constexpr std::size_t kJobsPerWorker = 2;

		// What a chunk in line gains on nearer ones each update. A chunk 100 m off waits a second at most behind a view that
		// never stops moving.
		constexpr double kMetersPerUpdate = 2.0;

		// A hold's chunks are looked for again once it has moved this share of the room between taking and keeping.
		constexpr double kShareOfRoom = 1.0 / 8.0;

		double stepOf(const GroundAsk& ask) {
			return (ask.keepMeters - ask.takeMeters) * kShareOfRoom;
		}

	} // namespace

	ChunkLoader::ChunkLoader(std::shared_ptr<const GroundChunks> chunks, MakeGround make, std::size_t workerCount)
		: allChunks(std::move(chunks)),
		  make(std::move(make)),
		  borders(*allChunks),
		  workers(workerCount) {}

	ChunkLoader::HoldId ChunkLoader::hold(GroundAsk ask) {
		assert(!ask.outline.empty() && ask.keepMeters >= ask.takeMeters);
		HoldId id = static_cast<HoldId>(holds.size());
		if (freeHolds.empty()) {
			holds.emplace_back();
		} else {
			id = freeHolds.back();
			freeHolds.pop_back();
		}
		holds[static_cast<std::size_t>(id)] = Hold{.ask = std::move(ask), .turnedAt = {}, .chunks = {}, .passedOver = {}};
		lookAgain(id);
		return id;
	}

	void ChunkLoader::move(HoldId id, GroundAsk ask) {
		assert(!ask.outline.empty() && ask.keepMeters >= ask.takeMeters);
		Hold&		 hold = *holds[static_cast<std::size_t>(id)];
		const double step = stepOf(ask);
		bool		 isNear = hold.ask.kind == ask.kind && hold.ask.takeMeters == ask.takeMeters && hold.ask.keepMeters == ask.keepMeters &&
					  hold.ask.outline.size() == ask.outline.size() &&
					  glm::length(hold.ask.metersPerSecond - ask.metersPerSecond) * GroundAsk::kSecondsAhead <= step;
		for (std::size_t corner = 0; isNear && corner < ask.outline.size(); ++corner) {
			isNear = hold.ask.outline[corner] == ask.outline[corner] ||
					 groundDistanceMeters(allChunks->mesh().planet(), hold.ask.outline[corner], ask.outline[corner]) <= step;
		}
		isNear = isNear && std::ranges::none_of(hold.passedOver, [&](ChunkName name) { return !ask.wants || ask.wants(name); });
		if (!isNear) {
			if (ask.metersPerSecond != glm::dvec2(0.0) && glm::dot(ask.metersPerSecond, hold.ask.metersPerSecond) <= 0.0) {
				hold.turnedAt = ask.outline.front();
			}
			hold.ask = std::move(ask);
			lookAgain(id);
		}
	}

	void ChunkLoader::release(HoldId id) {
		const std::vector<ChunkName> chunksHeld = std::move(holds[static_cast<std::size_t>(id)]->chunks);
		holds[static_cast<std::size_t>(id)].reset();
		freeHolds.push_back(id);
		for (const ChunkName& name : chunksHeld) {
			giveUp(name, id);
		}
	}

	void ChunkLoader::lookAgain(HoldId id) {
		++looks;
		Hold&			 hold = *holds[static_cast<std::size_t>(id)];
		const GroundAsk& ask = hold.ask;
		const double	 step = stepOf(ask);
		const double	 take = ask.takeMeters + step;
		const double	 speed = glm::length(ask.metersPerSecond);
		const bool isSwaying = hold.turnedAt && groundDistanceMeters(allChunks->mesh().planet(), *hold.turnedAt, ask.outline.front()) <=
													speed * GroundAsk::kSecondsSwaying + step;
		const double keep = ask.keepMeters + (isSwaying ? speed * (GroundAsk::kSecondsAhead + GroundAsk::kSecondsSwaying) : 0.0);
		const std::vector<ChunkName> before = std::exchange(hold.chunks, {});
		// Until it looks again its outline moves a step, and what is ahead of it a step more.
		std::vector<ChunkNear> near = chunksNear(
			borders,
			ask.outline,
			take,
			{.meters = ask.metersPerSecond * GroundAsk::kSecondsAhead, .marginMeters = take + step},
			{.names = before, .meters = keep}
		);
		hold.passedOver.clear();
		if (ask.withNeighbours) {
			addNeighbours(hold, near, take);
		}
		double reach = 0.0; // to the middle of the farthest chunk that has ground inside
		for (const ChunkNear& chunk : near) {
			reach = chunk.meters == 0.0 ? std::max(reach, chunk.metersFromMiddle) : reach;
		}
		for (const ChunkNear& chunk : near) {
			if (!ask.withNeighbours && ask.wants && !ask.wants(chunk.name)) {
				hold.passedOver.push_back(chunk.name);
				continue;
			}
			hold.chunks.push_back(chunk.name);
			const Holder holder{
				.id = id,
				.kind = ask.kind,
				// A neighbour of one that shows can't.
				.canWait = ask.canWait || (ask.kind == HoldKind::View && chunk.meters > kChunksNearSlackMeters),
				.rank = ask.rankMeters + (chunk.meters == 0.0 ? chunk.metersFromMiddle : reach + chunk.meters),
			};
			if (std::ranges::binary_search(before, chunk.name)) {
				Record& record = records.at(chunk.name);
				Holder& known = *std::ranges::find(record.holders, id, &Holder::id);
				if (known.kind != holder.kind && record.ground != nullptr) {
					news.regarded.push_back(chunk.name);
				}
				known = holder;
				continue;
			}
			const auto [record, isNew] = records.try_emplace(chunk.name);
			if (isNew) {
				unmade.insert(chunk.name);
			} else if (record->second.holders.empty()) {
				--orphans;
			}
			record->second.holders.push_back(holder);
			if (record->second.ground != nullptr) {
				news.regarded.push_back(chunk.name);
			}
		}
		std::ranges::sort(hold.chunks);
		for (const ChunkName& name : before) {
			if (!std::ranges::binary_search(hold.chunks, name)) {
				giveUp(name, id);
			}
		}
	}

	void ChunkLoader::addNeighbours(Hold& hold, std::vector<ChunkNear>& near, double take) {
		const auto isWanted = [&ask = hold.ask](ChunkName name) {
			return !ask.wants || ask.wants(name);
		};
		// All read before `wants` is asked, which may read the borders itself.
		std::map<ChunkName, std::vector<ChunkName>> neighboursOf;
		{
			ChunkBorders::Reading reading(borders);
			for (const ChunkNear& chunk : near) {
				neighboursOf.emplace(chunk.name, reading.of(chunk.name).neighbours);
			}
		}
		std::map<ChunkName, double> beside; // how near the nearest one that needs it is
		std::erase_if(near, [&](const ChunkNear& chunk) {
			const bool					  isTaken = chunk.meters <= take || chunk.isAhead;
			const std::vector<ChunkName>& neighbours = neighboursOf.at(chunk.name);
			if (isWanted(chunk.name)) {
				for (const ChunkName& name : isTaken ? neighbours : std::vector<ChunkName>{}) {
					const auto [known, isNew] = beside.try_emplace(name, chunk.meters);
					known->second = std::min(known->second, chunk.meters);
				}
				return false;
			}
			if (isTaken) {
				hold.passedOver.push_back(chunk.name);
			}
			return isTaken || std::ranges::none_of(neighbours, isWanted);
		});
		for (const ChunkNear& chunk : near) {
			beside.erase(chunk.name);
		}
		// As near as the one that needs it, but never in the outline.
		for (const auto& [name, meters] : beside) {
			near.push_back({.name = name, .meters = std::max(meters, kChunksNearSlackMeters)});
		}
	}

	void ChunkLoader::giveUp(ChunkName name, HoldId id) {
		const auto record = records.find(name);
		std::erase_if(record->second.holders, [id](const Holder& holder) { return holder.id == id; });
		if (!record->second.holders.empty()) {
			if (record->second.ground != nullptr) {
				news.regarded.push_back(name);
			}
			return;
		}
		ChunkJob<std::shared_ptr<const ChunkGround>>& job = record->second.job;
		if (job.valid() && !workers.cancel(job) && record->second.ground == nullptr) {
			++orphans; // and if somebody wants it again before it is done, it needn't be made twice
			return;
		}
		forget(record);
	}

	void ChunkLoader::forget(std::map<ChunkName, Record>::iterator record) {
		const ChunkName name = record->first;
		if (record->second.ground != nullptr) {
			--madeNow;
			spent.push_back(std::move(record->second.ground));
			std::erase(news.remade, name);
			if (std::erase(news.made, name) == 0) {
				news.dropped.push_back(name);
			}
		}
		if (record->second.next != nullptr) {
			spent.push_back(std::move(record->second.next));
			std::erase(ready, name);
		}
		unmade.erase(name);
		remaking.erase(name);
		failed.erase(name);
		std::erase(news.failed, name);
		records.erase(record);
	}

	void ChunkLoader::remake(std::span<const ChunkName> names) {
		for (const ChunkName& name : names) {
			const auto found = records.find(name);
			if (found == records.end()) {
				continue;
			}
			Record& record = found->second;
			if (record.job.valid()) {
				record.isStale = !workers.cancel(record.job);
				if (!record.isStale) {
					record.job = {};
				}
			}
			if (record.next != nullptr) {
				spent.push_back(std::move(record.next));
				std::erase(ready, name);
			}
			record.attempts = 0;
			record.updatesToWait = 0;
			record.updatesWaited = 0;
			failed.erase(name);
			std::erase(news.failed, name);
			unmade.insert(name);
			if (record.ground != nullptr) {
				remaking.insert(name);
			}
		}
	}

	ChunkLoader::News ChunkLoader::update() {
		takeFinished();
		startMore();
		if (!spent.empty()) {
			workers.freeLater(std::make_shared<decltype(spent)>(std::exchange(spent, {})));
		}
		return std::exchange(news, {});
	}

	void ChunkLoader::takeFinished() {
		const std::vector<ChunkName> waiting(unmade.begin(), unmade.end());
		for (const ChunkName& name : waiting) {
			const auto found = records.find(name);
			Record&	   record = found->second;
			record.updatesToWait = std::max(0, record.updatesToWait - 1);
			if (!record.job.valid() || !record.job.done()) {
				continue;
			}
			if (record.holders.empty()) {
				--orphans;
				forget(found);
				continue;
			}
			takeJob(name, record);
		}
		handOver();
	}

	void ChunkLoader::takeJob(ChunkName name, Record& record) {
		auto job = std::exchange(record.job, {});
		if (std::exchange(record.isStale, false)) {
			return;
		}
		try {
			record.next = job.take();
		} catch (const std::exception& error) {
			++record.attempts;
			record.updatesToWait = updatesToNextTry(record.attempts);
			failed[name] = error.what();
			LOG_ERROR(Engine, "Chunk %d, %d can't be made, attempt %d: %s", name.band, name.number, record.attempts, error.what());
			if (record.attempts == kAttempts) {
				unmade.erase(name);
				remaking.erase(name);
				news.failed.push_back(name);
			}
			return;
		}
		ready.push_back(name);
		unmade.erase(name);
		remaking.erase(name);
		failed.erase(name);
		++madeEver;
	}

	void ChunkLoader::handOver() {
		if (ready.empty()) {
			return;
		}
		const std::set<ChunkName> old = allChunks->reachedFrom(remaking, [this](ChunkName name) {
			const auto record = records.find(name);
			return record != records.end() && record->second.ground != nullptr && record->second.next != nullptr;
		});
		const auto				  isOld = [&old](ChunkName name) {
			   return old.contains(name);
		};
		for (const ChunkName& name : std::exchange(ready, {})) {
			Record& record = records.at(name);
			if (!old.empty() && (isOld(name) || (record.ground == nullptr && std::ranges::any_of(allChunks->neighbours(name), isOld)))) {
				ready.push_back(name);
				continue;
			}
			if (record.ground == nullptr) {
				news.made.push_back(name);
				++madeNow;
			} else {
				spent.push_back(std::move(record.ground));
				if (std::ranges::find(news.made, name) == news.made.end() && std::ranges::find(news.remade, name) == news.remade.end()) {
					news.remade.push_back(name);
				}
			}
			record.ground = std::move(record.next);
			record.version = ++versions;
		}
	}

	void ChunkLoader::startMore() {
		struct Next {
			bool	  canWait = false;
			double	  rank = 0.0;
			ChunkName name;

			auto operator<=>(const Next&) const = default;
		};
		std::size_t		  running = 0;
		std::vector<Next> line;
		for (const ChunkName& name : unmade) {
			Record& record = records.at(name);
			// One no worker has got to yet is put back in line, so that what matters most now goes first.
			if (record.job.valid() && workers.cancel(record.job)) {
				record.job = {};
			}
			if (record.job.valid()) {
				++running;
			} else if (record.updatesToWait == 0) {
				const double waited = kMetersPerUpdate * static_cast<double>(record.updatesWaited++);
				line.push_back(
					{.canWait = std::ranges::all_of(record.holders, &Holder::canWait),
					 .rank = std::ranges::min(record.holders, {}, &Holder::rank).rank - waited,
					 .name = name}
				);
			}
		}
		const std::size_t most = kJobsPerWorker * workers.workerCount();
		const std::size_t room = std::min(line.size(), most > running ? most - running : 0);
		std::ranges::partial_sort(line, line.begin() + static_cast<std::ptrdiff_t>(room));
		for (const Next& next : std::span(line).first(room)) {
			records.at(next.name).job = workers.submit<std::shared_ptr<const ChunkGround>>(
				next.canWait ? ChunkJobPriority::Hold : ChunkJobPriority::View, [this, name = next.name] { return make(name); }
			);
		}
	}

	void ChunkLoader::finish() {
		takeFinished();
		while (!unmade.empty()) {
			for (const ChunkName& name : unmade) {
				records.at(name).updatesToWait = 0;
			}
			startMore();
			for (const ChunkName& name : unmade) {
				if (const auto& job = records.at(name).job; job.valid()) {
					job.wait();
				}
			}
			takeFinished();
		}
	}

	std::shared_ptr<const ChunkGround> ChunkLoader::ground(ChunkName name) const {
		const auto record = records.find(name);
		return record == records.end() ? nullptr : record->second.ground;
	}

	std::uint64_t ChunkLoader::version(ChunkName name) const {
		const auto record = records.find(name);
		return record == records.end() ? 0 : record->second.version;
	}

	bool ChunkLoader::isHeldBy(ChunkName name, HoldKind kind) const {
		const auto record = records.find(name);
		return record != records.end() && std::ranges::find(record->second.holders, kind, &Holder::kind) != record->second.holders.end();
	}

	bool ChunkLoader::isHeldByOtherThan(ChunkName name, HoldKind kind) const {
		const auto record = records.find(name);
		return record != records.end() &&
			   std::ranges::any_of(record->second.holders, [kind](const Holder& holder) { return holder.kind != kind; });
	}

	void ChunkLoader::free(std::vector<std::shared_ptr<const ChunkGround>> grounds) {
		std::ranges::move(grounds, std::back_inserter(spent));
	}

	std::vector<ChunkName> ChunkLoader::unmadeIn(std::span<const Place> outline) const {
		std::vector<ChunkName> out;
		for (const ChunkNear& chunk : near(outline, 0.0)) {
			if (ground(chunk.name) == nullptr) {
				out.push_back(chunk.name);
			}
		}
		return out;
	}

	std::size_t ChunkLoader::bytesHeld() const {
		std::size_t bytes = 0;
		for (const auto& [name, record] : records) {
			bytes += record.ground == nullptr ? 0 : record.ground->bytes();
		}
		return bytes;
	}

} // namespace world::globe
