#pragma once

// ChunkJobs - The one queue a chunk's work runs on: sampling and generating its ground, and placing its entities
// (docs/technical/world-coordinates.md section 9). A fixed set of workers takes the queued job of highest priority;
// nothing a job does runs on the thread that queued it.
//
// Priority is by wait. A job's priority is how long it has waited, and a view job starts kViewHeadStart ahead, so the
// camera's chunks come first while a held chunk queued behind a camera that never stops panning still runs once it
// has waited that long longer than the view jobs queued after it.

#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace world {

	/// What a job is for: a chunk the camera draws, or one something else holds.
	enum class ChunkJobPriority : uint8_t {
		View,
		Hold,
	};

	class ChunkJobs;

	namespace detail {

		/// One job's work and where it stands, shared by the queue and the job's handle.
		class ChunkJobState {
		  public:
			enum class Status : uint8_t {
				Queued,
				Running,
				Done,
				Cancelled,
			};

			ChunkJobState() = default;
			ChunkJobState(const ChunkJobState&) = delete;
			ChunkJobState& operator=(const ChunkJobState&) = delete;
			ChunkJobState(ChunkJobState&&) = delete;
			ChunkJobState& operator=(ChunkJobState&&) = delete;
			virtual ~ChunkJobState() = default;

			[[nodiscard]] Status status() const { return current.load(std::memory_order_acquire); }

			/// Where the job sorts, set by the queue as it joins, on the thread that submitted it.
			[[nodiscard]] std::chrono::steady_clock::time_point queueOrder() const { return order; }

			/// Until the job is done or cancelled.
			void waitFinished() const {
				for (Status seen = status(); seen == Status::Queued || seen == Status::Running; seen = status()) {
					current.wait(seen, std::memory_order_acquire);
				}
			}

		  private:
			friend class world::ChunkJobs;

			/// Runs the work and keeps its result or what it threw.
			virtual void run() = 0;
			/// Frees the work of a job that will never run.
			virtual void dropWork() = 0;

			void finish(Status finished) {
				current.store(finished, std::memory_order_release);
				current.notify_all();
			}

			std::atomic<Status>					  current{Status::Queued};
			std::chrono::steady_clock::time_point order;
			uint64_t							  sequence = 0;
		};

		template <typename Result>
		class TypedChunkJobState final : public ChunkJobState {
		  public:
			explicit TypedChunkJobState(std::function<Result()> job)
				: work(std::move(job)) {}

			std::optional<Result> result;
			std::exception_ptr	  failure;

		  private:
			void run() override {
				try {
					result.emplace(work());
				} catch (...) {
					failure = std::current_exception();
				}
				work = nullptr;
			}
			void dropWork() override { work = nullptr; }

			std::function<Result()> work;
		};

	} // namespace detail

	/// A queued job's handle. Empty until a job is submitted into it.
	template <typename Result>
	class ChunkJob {
	  public:
		ChunkJob() = default;

		[[nodiscard]] bool valid() const { return state != nullptr; }

		/// Whether the job has run to its end, so take() answers at once.
		[[nodiscard]] bool done() const { return state->status() == detail::ChunkJobState::Status::Done; }

		/// Whether the job was cancelled before it started; it never runs.
		[[nodiscard]] bool cancelled() const { return state->status() == detail::ChunkJobState::Status::Cancelled; }

		/// Until the job has run or was cancelled.
		void wait() const { state->waitFinished(); }

		/// Where the job sorts in the queue: when it joined, less its head start. A later job submitted at this order
		/// sorts beside it.
		[[nodiscard]] std::chrono::steady_clock::time_point order() const { return state->queueOrder(); }

		/// The job's result, once done(): rethrows what the work threw.
		[[nodiscard]] Result take() {
			assert(done() && "take() on a job that has not run to its end");
			if (state->failure) {
				std::rethrow_exception(state->failure);
			}
			return std::move(*state->result);
		}

	  private:
		friend class ChunkJobs;

		explicit ChunkJob(std::shared_ptr<detail::TypedChunkJobState<Result>> shared)
			: state(std::move(shared)) {}

		std::shared_ptr<detail::TypedChunkJobState<Result>> state;
	};

	class ChunkJobs {
	  public:
		using Clock = std::chrono::steady_clock;

		/// How far ahead of a hold job queued at the same moment a view job starts.
		static constexpr std::chrono::milliseconds kViewHeadStart{1000};

		/// Two hardware threads left for the main thread and the driver; never fewer than one worker.
		[[nodiscard]] static size_t workerCountFor(unsigned hardwareThreads) { return hardwareThreads > 3 ? hardwareThreads - 2 : 1; }
		[[nodiscard]] static size_t defaultWorkerCount();

		/// `clock` is what waits are measured by; unset, the steady clock.
		explicit ChunkJobs(
			size_t							   workerCount = defaultWorkerCount(),
			Clock::duration					   headStart = kViewHeadStart,
			std::function<Clock::time_point()> clock = {}
		);

		ChunkJobs(const ChunkJobs&) = delete;
		ChunkJobs& operator=(const ChunkJobs&) = delete;
		ChunkJobs(ChunkJobs&&) = delete;
		ChunkJobs& operator=(ChunkJobs&&) = delete;

		/// Cancels every queued job and waits for the running ones.
		~ChunkJobs();

		template <typename Result>
		[[nodiscard]] ChunkJob<Result> submit(ChunkJobPriority priority, std::function<Result()> work) {
			return submitAt<Result>(orderFor(priority), std::move(work));
		}

		/// Queue a job at a given order (an earlier job's order()), so follow-on work for a chunk waits as long as the
		/// chunk's first job did rather than joining behind everything queued since.
		template <typename Result>
		[[nodiscard]] ChunkJob<Result> submitAt(Clock::time_point order, std::function<Result()> work) {
			static_assert(!std::is_void_v<Result>, "a chunk job hands back what it made");
			auto state = std::make_shared<detail::TypedChunkJobState<Result>>(std::move(work));
			enqueue(state, order);
			return ChunkJob<Result>(std::move(state));
		}

		/// Takes a job that has not started out of the queue, so it never runs and its work is freed. False once it
		/// has started (it runs to its end) or finished.
		template <typename Result>
		bool cancel(const ChunkJob<Result>& job) {
			return job.valid() && cancelQueued(*job.state);
		}

		/// Frees things on a worker, once nobody else holds them. One job at a time does it for everyone: several would wait on
		/// each other for the heap, and every other job on them.
		void freeLater(std::shared_ptr<void> things);

		/// What is still to be freed.
		[[nodiscard]] size_t spentCount() const;

		[[nodiscard]] size_t workerCount() const { return workers.size(); }

		/// Jobs waiting for a worker.
		[[nodiscard]] size_t queuedCount() const;

	  private:
		using QueueKey = std::pair<Clock::time_point, uint64_t>;

		[[nodiscard]] Clock::time_point orderFor(ChunkJobPriority priority) const;
		void							enqueue(const std::shared_ptr<detail::ChunkJobState>& state, Clock::time_point order);
		bool							cancelQueued(detail::ChunkJobState& state);
		void							workLoop();
		void							freeSpent();

		Clock::duration					   viewHeadStart;
		std::function<Clock::time_point()> now;

		mutable std::mutex										   mutex;
		std::condition_variable									   wake;
		std::map<QueueKey, std::shared_ptr<detail::ChunkJobState>> queue;
		uint64_t												   nextSequence = 0;
		bool													   stopping = false;
		mutable std::mutex										   spentMutex;
		std::vector<std::shared_ptr<void>>						   spent;			  // to be freed
		bool													   isFreeing = false; // a job is queued or running that will
		std::vector<std::thread>								   workers;
	};

	/// The jobs an owner has no more use for. One that had started runs to its end on what it was given, so the owner's end
	/// waits for it: nothing a job reads has to outlive more than its owner. Declare it last, and give it the jobs still
	/// wanted in the owner's destructor.
	template <typename Result>
	class LetGoJobs {
	  public:
		explicit LetGoJobs(ChunkJobs& jobs)
			: jobs(jobs) {}
		LetGoJobs(const LetGoJobs&) = delete;
		LetGoJobs& operator=(const LetGoJobs&) = delete;
		LetGoJobs(LetGoJobs&&) = delete;
		LetGoJobs& operator=(LetGoJobs&&) = delete;
		~LetGoJobs() {
			for (const ChunkJob<Result>& job : running) {
				job.wait();
			}
		}

		/// Cancels it, or keeps it until it is done. An empty one is nothing.
		void add(ChunkJob<Result> job) {
			if (job.valid() && !jobs.cancel(job)) {
				running.push_back(std::move(job));
			}
		}

		/// Has a worker free what the done ones made.
		void freeDone() {
			std::erase_if(running, [this](ChunkJob<Result>& job) {
				if (!job.done()) {
					return false;
				}
				jobs.freeLater(std::make_shared<ChunkJob<Result>>(std::move(job)));
				return true;
			});
		}

	  private:
		ChunkJobs&					  jobs;
		std::vector<ChunkJob<Result>> running;
	};

} // namespace world
