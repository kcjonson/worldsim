#include "ChunkJobs.h"

#include <algorithm>
#include <utility>

namespace world {

	size_t ChunkJobs::defaultWorkerCount() {
		return workerCountFor(std::thread::hardware_concurrency());
	}

	ChunkJobs::ChunkJobs(size_t workerCount, Clock::duration headStart, std::function<Clock::time_point()> clock)
		: viewHeadStart(headStart),
		  now(clock ? std::move(clock) : std::function<Clock::time_point()>([] { return Clock::now(); })) {
		const size_t count = std::max<size_t>(workerCount, 1);
		workers.reserve(count);
		for (size_t i = 0; i < count; ++i) {
			workers.emplace_back([this] { workLoop(); });
		}
	}

	ChunkJobs::~ChunkJobs() {
		std::map<QueueKey, std::shared_ptr<detail::ChunkJobState>> dropped;
		{
			const std::lock_guard lock(mutex);
			stopping = true;
			dropped.swap(queue);
			for (auto& [key, state] : dropped) {
				state->finish(detail::ChunkJobState::Status::Cancelled);
			}
		}
		wake.notify_all();
		for (std::thread& worker : workers) {
			worker.join();
		}
		for (auto& [key, state] : dropped) {
			state->dropWork();
		}
	}

	size_t ChunkJobs::queuedCount() const {
		const std::lock_guard lock(mutex);
		return queue.size();
	}

	ChunkJobs::Clock::time_point ChunkJobs::orderFor(ChunkJobPriority priority) const {
		// Ordered by when the job joined, a view job's moved earlier by the head start: the front is the job whose wait,
		// with its head start, is longest.
		return now() - (priority == ChunkJobPriority::View ? viewHeadStart : Clock::duration::zero());
	}

	void ChunkJobs::enqueue(const std::shared_ptr<detail::ChunkJobState>& state, Clock::time_point order) {
		{
			const std::lock_guard lock(mutex);
			state->order = order;
			state->sequence = nextSequence++;
			queue.emplace(QueueKey{state->order, state->sequence}, state);
		}
		wake.notify_one();
	}

	bool ChunkJobs::cancelQueued(detail::ChunkJobState& state) {
		{
			const std::lock_guard lock(mutex);
			if (state.status() != detail::ChunkJobState::Status::Queued) {
				return false;
			}
			queue.erase(QueueKey{state.order, state.sequence});
			state.finish(detail::ChunkJobState::Status::Cancelled);
		}
		state.dropWork();
		return true;
	}

	void ChunkJobs::freeLater(std::shared_ptr<void> things) {
		{
			const std::lock_guard lock(spentMutex);
			spent.push_back(std::move(things));
			if (std::exchange(isFreeing, true)) {
				return;
			}
		}
		static_cast<void>(submit<bool>(ChunkJobPriority::Hold, [this] {
			freeSpent();
			return true;
		}));
	}

	size_t ChunkJobs::spentCount() const {
		const std::lock_guard lock(spentMutex);
		return spent.size();
	}

	void ChunkJobs::freeSpent() {
		for (;;) {
			std::vector<std::shared_ptr<void>> freeing;
			{
				const std::lock_guard lock(spentMutex);
				freeing.swap(spent);
				if (freeing.empty()) {
					isFreeing = false;
					return;
				}
			}
			freeing.clear();
		}
	}

	void ChunkJobs::workLoop() {
		for (;;) {
			std::shared_ptr<detail::ChunkJobState> state;
			{
				std::unique_lock lock(mutex);
				wake.wait(lock, [this] { return stopping || !queue.empty(); });
				if (stopping) {
					return;
				}
				state = std::move(queue.begin()->second);
				queue.erase(queue.begin());
				state->current.store(detail::ChunkJobState::Status::Running, std::memory_order_release);
			}
			state->run();
			state->finish(detail::ChunkJobState::Status::Done);
		}
	}

} // namespace world
