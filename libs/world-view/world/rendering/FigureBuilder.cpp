#include "FigureBuilder.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <utility>

namespace worldview {

	unsigned FigureBuilder::threadsFor(unsigned hardwareThreads) {
		constexpr unsigned kSmallMachine = 8;
		constexpr unsigned kMostThreads = 5;
		return hardwareThreads > kSmallMachine ? kMostThreads : std::max(hardwareThreads / 2, 2U) - 1;
	}

	FigureBuilder::FigureBuilder(unsigned threadCount) {
		threads.reserve(threadCount);
		for (unsigned thread = 0; thread < threadCount; ++thread) {
			threads.emplace_back([this](const std::stop_token& stop) { run(stop); });
		}
	}

	FigureBuilder::~FigureBuilder() {
		for (std::jthread& thread : threads) {
			thread.request_stop();
		}
	}

	void FigureBuilder::ask(Job job) {
		{
			const std::lock_guard lock(mutex);
			const auto [mine, added] = wanted.try_emplace(job.figure, numbered + 1);
			if (!added) {
				const auto waiting = std::ranges::find(queue, mine->second, &Queued::number);
				if (waiting != queue.end()) {
					waiting->job = std::move(job);
				}
				return;
			}
			queue.push_back({.number = ++numbered, .job = std::move(job)});
		}
		wake.notify_one();
	}

	void FigureBuilder::drop(ecs::EntityID figure) {
		const std::lock_guard lock(mutex);
		if (const auto mine = wanted.find(figure); mine != wanted.end()) {
			std::erase_if(queue, [&](const Queued& queued) { return queued.number == mine->second; });
			wanted.erase(mine);
		}
		std::erase_if(finished, [&](const Finished& done) { return done.job.figure == figure; });
	}

	void FigureBuilder::dropAll() {
		const std::lock_guard lock(mutex);
		queue.clear();
		wanted.clear();
		finished.clear();
	}

	std::vector<FigureBuilder::Finished> FigureBuilder::takeFinished() {
		const std::lock_guard lock(mutex);
		return std::exchange(finished, {});
	}

	std::vector<FigureBuilder::Finished> FigureBuilder::buildNow(std::vector<Job> jobs) {
		if (jobs.empty()) {
			return {};
		}
		Together		 mine{.jobs = std::move(jobs)};
		std::unique_lock lock(mutex);
		mine.results.resize(mine.jobs.size());
		together = &mine;
		if (mine.jobs.size() > 1) {
			wake.notify_all();
		}
		while (mine.next < mine.jobs.size()) {
			buildOne(lock);
		}
		settled.wait(lock, [&] { return mine.done == mine.jobs.size(); });
		together = nullptr;
		return std::move(mine.results);
	}

	void FigureBuilder::waitUntilIdle() {
		std::unique_lock lock(mutex);
		settled.wait(lock, [this] { return queue.empty() && running == 0; });
	}

	FigureBuilder::Finished FigureBuilder::built(Job job) {
		const auto		   began = std::chrono::steady_clock::now();
		assets::FigureMesh mesh;
		try {
			mesh = buildFigureMesh(job.build, *job.look, job.cloth.get());
		} catch (const std::exception& failure) {
			mesh = {};
			mesh.error = failure.what();
		}
		return {
			.job = std::move(job),
			.mesh = std::make_shared<const assets::FigureMesh>(std::move(mesh)),
			.microseconds =
				static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - began).count()),
		};
	}

	void FigureBuilder::buildOne(std::unique_lock<std::mutex>& lock) {
		Together&	 all = *together;
		const size_t index = all.next++;
		Job			 job = std::move(all.jobs[index]);
		lock.unlock();
		Finished done = built(std::move(job));
		lock.lock();
		all.results[index] = std::move(done);
		++all.done;
		settled.notify_all();
	}

	void FigureBuilder::run(const std::stop_token& stop) {
		const auto		 urgent = [this] { return together != nullptr && together->next < together->jobs.size(); };
		std::unique_lock lock(mutex);
		while (wake.wait(lock, stop, [&] { return !queue.empty() || urgent(); }) && !stop.stop_requested()) {
			if (urgent()) {
				buildOne(lock);
				continue;
			}
			Queued next = std::move(queue.front());
			queue.pop_front();
			++running;
			lock.unlock();
			Finished done = built(std::move(next.job));
			lock.lock();
			--running;
			// One dropped while it ran is nobody's, or was asked for again under another number.
			if (const auto mine = wanted.find(done.job.figure); mine != wanted.end() && mine->second == next.number) {
				wanted.erase(mine);
				finished.push_back(std::move(done));
			}
			settled.notify_all();
		}
	}

} // namespace worldview
