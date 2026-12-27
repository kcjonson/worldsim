#pragma once

#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

namespace prototype {

	// One thread that does one job at a time, as NavigationSystem's workers do.
	class Worker {
	  public:
		Worker()
			: thread([this](const std::stop_token& stop) { loop(stop); }) {}
		~Worker() { wait(); }
		Worker(const Worker&) = delete;
		Worker& operator=(const Worker&) = delete;

		void start(std::function<void()> work) {
			{
				const std::lock_guard lock(mutex);
				job = std::move(work);
				busy = true;
			}
			changed.notify_all();
		}
		void wait() {
			std::unique_lock lock(mutex);
			changed.wait(lock, [this] { return !busy; });
		}
		bool isBusy() const {
			const std::lock_guard lock(mutex);
			return busy;
		}

	  private:
		void loop(const std::stop_token& stop) {
			while (true) {
				std::function<void()> work;
				{
					std::unique_lock lock(mutex);
					if (!changed.wait(lock, stop, [this] { return job != nullptr; })) {
						return;
					}
					work = std::exchange(job, nullptr);
				}
				try {
					work();
				} catch (const std::exception& error) {
					std::fprintf(stderr, "a worker's job failed: %s\n", error.what());
					std::_Exit(3);
				}
				{
					const std::lock_guard lock(mutex);
					busy = false;
				}
				changed.notify_all();
			}
		}

		mutable std::mutex			mutex;
		std::condition_variable_any changed;
		std::function<void()>		job;
		bool						busy = false;
		std::jthread				thread;
	};

} // namespace prototype
