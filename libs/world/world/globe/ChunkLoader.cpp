#include "ChunkLoader.h"

#include <cedar/utils/Log.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cassert>
#include <exception>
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
		holds[static_cast<std::size_t>(id)] = Hold{.ask = std::move(ask), .chunks = {}};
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
		if (!isNear) {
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
		Hold&						 hold = *holds[static_cast<std::size_t>(id)];
		const GroundAsk&			 ask = hold.ask;
		const double				 behind = ask.takeMeters + glm::length(ask.metersPerSecond) * GroundAsk::kSecondsBehind;
		const double				 keep = std::max(ask.keepMeters, behind);
		const std::vector<ChunkNear> near = chunksNear(
			borders, ask.outline, keep, {.meters = ask.metersPerSecond * GroundAsk::kSecondsAhead, .marginMeters = ask.takeMeters}
		);
		double reach = 0.0; // to the middle of the farthest chunk that has ground inside
		for (const ChunkNear& chunk : near) {
			reach = chunk.meters == 0.0 ? std::max(reach, chunk.metersFromMiddle) : reach;
		}
		const std::vector<ChunkName> before = std::exchange(hold.chunks, {});
		for (const ChunkNear& chunk : near) {
			const bool wasHeld = std::ranges::binary_search(before, chunk.name);
			if (chunk.meters > (wasHeld ? keep : ask.takeMeters + stepOf(ask)) && !chunk.isAhead) {
				continue;
			}
			hold.chunks.push_back(chunk.name);
			const Holder holder{
				.id = id,
				.kind = ask.kind,
				.canWait = ask.kind == HoldKind::View && chunk.meters > 0.0,
				.rank = chunk.meters == 0.0 ? chunk.metersFromMiddle : reach + chunk.meters,
			};
			if (wasHeld) {
				*std::ranges::find(records.at(chunk.name).holders, id, &Holder::id) = holder;
				continue;
			}
			const auto [record, isNew] = records.try_emplace(chunk.name);
			if (isNew) {
				unmade.insert(chunk.name);
			} else if (record->second.holders.empty()) {
				--orphans;
			}
			record->second.holders.push_back(holder);
		}
		std::ranges::sort(hold.chunks);
		for (const ChunkName& name : before) {
			if (!std::ranges::binary_search(hold.chunks, name)) {
				giveUp(name, id);
			}
		}
	}

	void ChunkLoader::giveUp(ChunkName name, HoldId id) {
		const auto record = records.find(name);
		std::erase_if(record->second.holders, [id](const Holder& holder) { return holder.id == id; });
		if (!record->second.holders.empty()) {
			return;
		}
		ChunkJob<std::shared_ptr<const ChunkGround>>& job = record->second.job;
		if (job.valid() && !workers.cancel(job)) {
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
			if (std::erase(news.made, name) == 0) {
				news.dropped.push_back(name);
			}
		}
		unmade.erase(name);
		failed.erase(name);
		std::erase(news.failed, name);
		records.erase(record);
	}

	ChunkLoader::News ChunkLoader::update() {
		takeFinished();
		startMore();
		if (!spent.empty()) {
			static_cast<void>(workers.submit<bool>(ChunkJobPriority::Hold, [grounds = std::exchange(spent, {})] {
				return !grounds.empty();
			}));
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
			auto job = std::exchange(record.job, {});
			if (record.holders.empty()) {
				--orphans;
				forget(found);
				continue;
			}
			try {
				record.ground = job.take();
			} catch (const std::exception& error) {
				++record.attempts;
				record.updatesToWait = 30 << (record.attempts - 1);
				failed[name] = error.what();
				LOG_ERROR(Engine, "Chunk %d, %d can't be made, attempt %d: %s", name.band, name.number, record.attempts, error.what());
				if (record.attempts == kAttempts) {
					unmade.erase(name);
					news.failed.push_back(name);
				}
				continue;
			}
			unmade.erase(name);
			failed.erase(name);
			news.made.push_back(name);
			++madeNow;
			++madeEver;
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
				next.canWait ? ChunkJobPriority::Hold : ChunkJobPriority::View,
				[this, name = next.name] { return std::make_shared<const ChunkGround>(make(name)); }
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

	bool ChunkLoader::isHeldBy(ChunkName name, HoldKind kind) const {
		const auto record = records.find(name);
		return record != records.end() && std::ranges::find(record->second.holders, kind, &Holder::kind) != record->second.holders.end();
	}

	std::vector<ChunkName> ChunkLoader::unmadeIn(std::span<const Place> outline) const {
		std::vector<ChunkName> out;
		for (const ChunkNear& chunk : chunksNear(*allChunks, outline, 0.0)) {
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
