#include "ChunkJobs.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <future>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace world;

namespace {

	using Clock = ChunkJobs::Clock;

	/// A job that holds a worker until the test releases it.
	ChunkJob<int> holdWorker(ChunkJobs& jobs, const std::shared_future<void>& release, std::promise<void>& started) {
		return jobs.submit<int>(ChunkJobPriority::View, [release, &started] {
			started.set_value();
			release.wait();
			return 0;
		});
	}

} // namespace

TEST(ChunkJobs, NeverRunsMoreThanItsWorkersAtOnce) {
	constexpr size_t kWorkers = 4;
	ChunkJobs		 jobs(kWorkers);
	std::atomic<int> running{0};
	std::atomic<int> mostAtOnce{0};
	std::vector<ChunkJob<std::thread::id>> queued;
	for (int i = 0; i < 64; ++i) {
		queued.push_back(jobs.submit<std::thread::id>(i % 2 == 0 ? ChunkJobPriority::View : ChunkJobPriority::Hold, [&] {
			const int now = ++running;
			for (int seen = mostAtOnce.load(); now > seen && !mostAtOnce.compare_exchange_weak(seen, now);) {
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
			--running;
			return std::this_thread::get_id();
		}));
	}
	for (ChunkJob<std::thread::id>& job : queued) {
		job.wait();
		ASSERT_TRUE(job.done());
		EXPECT_NE(job.take(), std::this_thread::get_id());
	}
	EXPECT_EQ(jobs.workerCount(), kWorkers);
	EXPECT_LE(mostAtOnce.load(), static_cast<int>(kWorkers));
	EXPECT_GE(mostAtOnce.load(), 2) << "the workers ran side by side";
}

TEST(ChunkJobs, WorkersLeaveTwoHardwareThreadsAndNeverDropBelowOne) {
	EXPECT_EQ(ChunkJobs::workerCountFor(0), 1U);
	EXPECT_EQ(ChunkJobs::workerCountFor(1), 1U);
	EXPECT_EQ(ChunkJobs::workerCountFor(3), 1U);
	EXPECT_EQ(ChunkJobs::workerCountFor(4), 2U);
	EXPECT_EQ(ChunkJobs::workerCountFor(32), 30U);
	EXPECT_EQ(ChunkJobs(0).workerCount(), 1U);
}

// 200 jobs queued behind a held worker, 100 of them cancelled before they start: the 100 never run, the rest all do.
TEST(ChunkJobs, CancelledJobsNeverRun) {
	ChunkJobs			jobs(1);
	std::promise<void>	release;
	std::promise<void>	started;
	ChunkJob<int>		held = holdWorker(jobs, release.get_future().share(), started);
	started.get_future().wait();

	std::mutex		 mutex;
	std::vector<int> ran;
	std::vector<ChunkJob<int>> queued;
	for (int i = 0; i < 200; ++i) {
		queued.push_back(jobs.submit<int>(i % 3 == 0 ? ChunkJobPriority::Hold : ChunkJobPriority::View, [i, &mutex, &ran] {
			const std::lock_guard lock(mutex);
			ran.push_back(i);
			return i;
		}));
	}
	for (int i = 0; i < 200; i += 2) {
		EXPECT_TRUE(jobs.cancel(queued[i]));
		EXPECT_TRUE(queued[i].cancelled());
	}
	EXPECT_EQ(jobs.queuedCount(), 100U);
	EXPECT_FALSE(jobs.cancel(held)) << "a running job can't be cancelled";

	release.set_value();
	for (ChunkJob<int>& job : queued) {
		job.wait();
	}
	std::sort(ran.begin(), ran.end());
	ASSERT_EQ(ran.size(), 100U);
	for (size_t k = 0; k < ran.size(); ++k) {
		EXPECT_EQ(ran[k] % 2, 1) << "job " << ran[k] << " was cancelled and ran";
	}
	for (int i = 1; i < 200; i += 2) {
		ASSERT_TRUE(queued[i].done());
		EXPECT_EQ(queued[i].take(), i);
	}
	EXPECT_FALSE(jobs.cancel(queued[1])) << "a finished job can't be cancelled";
}

// Aging: a hold job runs after the view jobs queued before it and up to the head start after it, and before every view
// job queued later than that, so a camera that never stops panning can't keep it waiting.
TEST(ChunkJobs, HoldJobOvertakesViewJobsQueuedAHeadStartAfterIt) {
	std::atomic<int64_t> nowMs{0};
	ChunkJobs			 jobs(1, std::chrono::milliseconds(1000), [&nowMs] { return Clock::time_point(std::chrono::milliseconds(nowMs.load())); });
	std::promise<void>	 release;
	std::promise<void>	 started;
	ChunkJob<int>		 held = holdWorker(jobs, release.get_future().share(), started);
	started.get_future().wait();

	std::mutex		 mutex;
	std::vector<int> order;
	std::vector<ChunkJob<int>> queued;
	const auto submit = [&](ChunkJobPriority priority, int name) {
		queued.push_back(jobs.submit<int>(priority, [name, &mutex, &order] {
			const std::lock_guard lock(mutex);
			order.push_back(name);
			return name;
		}));
	};
	constexpr int kHold = 100;
	submit(ChunkJobPriority::Hold, kHold);
	for (int view = 0; view < 5; ++view) {
		nowMs += 150; // views queued 150 to 750 ms after the hold job: inside its head start
		submit(ChunkJobPriority::View, view);
	}
	for (int view = 5; view < 10; ++view) {
		nowMs += 150; // 900 ms to 1.5 s: the last four are queued past the head start
		submit(ChunkJobPriority::View, view);
	}
	release.set_value();
	for (ChunkJob<int>& job : queued) {
		job.wait();
	}
	EXPECT_EQ(order, (std::vector<int>{0, 1, 2, 3, 4, 5, kHold, 6, 7, 8, 9}));
}

// The same against the real clock: a steady stream of view jobs, always several waiting, and one hold job queued at the
// start; the hold job runs while the stream is still going.
TEST(ChunkJobs, HoldJobRunsUnderASteadyStreamOfViewJobs) {
	ChunkJobs					 jobs(1, std::chrono::milliseconds(20));
	std::atomic<bool>			 holdRan{false};
	std::vector<ChunkJob<int>>	 stream;
	const auto					 viewJob = [] {
		  std::this_thread::sleep_for(std::chrono::milliseconds(1));
		  return 0;
	};
	for (int i = 0; i < 8; ++i) {
		stream.push_back(jobs.submit<int>(ChunkJobPriority::View, viewJob));
	}
	ChunkJob<int> hold = jobs.submit<int>(ChunkJobPriority::Hold, [&holdRan] {
		holdRan = true;
		return 0;
	});
	const auto streamEnd = Clock::now() + std::chrono::seconds(2);
	while (!holdRan && Clock::now() < streamEnd) {
		while (jobs.queuedCount() < 8) {
			stream.push_back(jobs.submit<int>(ChunkJobPriority::View, viewJob));
		}
		std::this_thread::sleep_for(std::chrono::microseconds(200));
	}
	EXPECT_TRUE(holdRan.load()) << "the hold job waited out two seconds of view jobs";
	hold.wait();
}

TEST(ChunkJobs, WhatAJobThrowsComesBackFromTake) {
	ChunkJobs	  jobs(1);
	ChunkJob<int> job = jobs.submit<int>(ChunkJobPriority::Hold, []() -> int { throw std::runtime_error("no ground"); });
	job.wait();
	ASSERT_TRUE(job.done());
	EXPECT_THROW((void)job.take(), std::runtime_error);
}

// However many ask, and however many workers there are, one job frees it all.
TEST(ChunkJobs, OneJobAtATimeFreesWhatIsSpent) {
	std::atomic<int>		 freed{0};
	std::atomic<int>		 freeing{0};
	std::atomic<int>		 most{0};
	std::atomic<bool>		 isOnMain{false};
	const std::thread::id	 main = std::this_thread::get_id();
	constexpr int			 kThings = 40;
	{
		ChunkJobs jobs(4);
		for (int thing = 0; thing < kThings; ++thing) {
			jobs.freeLater(std::shared_ptr<void>(&freed, [&](void*) {
				most = std::max(most.load(), ++freeing);
				isOnMain = isOnMain || std::this_thread::get_id() == main;
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
				--freeing;
				++freed;
			}));
			EXPECT_LE(jobs.queuedCount(), 1U);
		}
		const auto giveUpAt = Clock::now() + std::chrono::minutes(2);
		while (freed < kThings && Clock::now() < giveUpAt) {
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		EXPECT_EQ(freed, kThings);
	}
	EXPECT_EQ(most, 1);
	EXPECT_FALSE(isOnMain);
}

// The queue's destructor cancels what has not started and waits for what has.
TEST(ChunkJobs, DestroyingTheQueueCancelsQueuedJobs) {
	std::promise<void> release;
	std::promise<void> started;
	ChunkJob<int>	   held;
	ChunkJob<int>	   queued;
	std::thread		   releaser;
	{
		ChunkJobs jobs(1);
		held = holdWorker(jobs, release.get_future().share(), started);
		started.get_future().wait();
		queued = jobs.submit<int>(ChunkJobPriority::View, [] { return 1; });
		// Released only once the destructor has cancelled the queued job, so the worker can never take it first
		releaser = std::thread([&release, &queued] {
			queued.wait();
			release.set_value();
		});
	}
	releaser.join();
	EXPECT_TRUE(held.done());
	EXPECT_TRUE(queued.cancelled());
}
