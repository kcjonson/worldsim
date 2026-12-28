#include "Memory.h"

#include "Clock.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <new>
#include <thread>

#ifndef _WIN32
#error "The prototype measures memory and processor time by Windows' own calls only."
#endif

#define NOMINMAX
#include <windows.h>
// After windows.h, which it needs.
#include <psapi.h>

namespace {

	thread_local int		  counting = 0;
	thread_local std::int64_t counted = 0;

} // namespace

// The array and nothrow kinds call these.
void* operator new(std::size_t size) {
	if (counting > 0) {
		counted += static_cast<std::int64_t>(size);
	}
	if (void* const found = std::malloc(size == 0 ? 1 : size)) {
		return found;
	}
	throw std::bad_alloc();
}
void operator delete(void* what) noexcept {
	std::free(what);
}
void operator delete(void* what, std::size_t /*size*/) noexcept {
	std::free(what);
}

namespace prototype {

	CountAllocations::CountAllocations()
		: before(counted) {
		++counting;
	}
	CountAllocations::~CountAllocations() {
		--counting;
	}
	std::int64_t CountAllocations::bytes() const {
		return counted - before;
	}

	std::int64_t processBytes() {
		PROCESS_MEMORY_COUNTERS_EX counters{};
		GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof counters);
		return static_cast<std::int64_t>(counters.PrivateUsage);
	}

	namespace {

		struct Progress {
			std::string	  run;
			const char*	  part = "getting ready";
			std::uint32_t tick = 0;
			std::uint32_t ticks = 0;
			std::string	  holds; // as last counted
			std::int64_t  limitBytes = 0;
		};
		std::mutex progressMutex;
		Progress   progress;

		std::string lineOf(const Progress& now, std::int64_t bytes) {
			return now.run + ", " + now.part + ", tick " + std::to_string(now.tick) + " of " + std::to_string(now.ticks) + ": " +
				   megabytes(bytes) + " in all" + (now.holds.empty() ? "" : "; " + now.holds);
		}

	} // namespace

	std::string megabytes(std::int64_t bytes) {
		return std::to_string(bytes / (1024 * 1024)) + " MB";
	}

	bool isQuarter(std::uint32_t tick, std::uint32_t ticks) {
		return tick == ticks || tick % std::max(1U, ticks / 4) == 0;
	}

	void limitMemory(double gigabytes, const std::string& run) {
		{
			const std::scoped_lock lock(progressMutex);
			progress.run = run;
			progress.limitBytes = static_cast<std::int64_t>(gigabytes * 1024.0 * 1024.0 * 1024.0);
		}
		std::thread([gigabytes] {
			while (true) {
				std::this_thread::sleep_for(std::chrono::milliseconds(20));
				const std::int64_t	   bytes = processBytes();
				const std::scoped_lock lock(progressMutex);
				if (bytes > progress.limitBytes) {
					std::fprintf(stderr, "FAIL  over the memory limit of %g GB, ended by itself: %s\n", gigabytes, lineOf(progress, bytes).c_str());
					std::_Exit(kOverMemoryLimit);
				}
			}
		}).detach();
	}

	void noteProgress(const char* part, std::uint32_t tick, std::uint32_t ticks) {
		const std::scoped_lock lock(progressMutex);
		if (part != progress.part) {
			progress.holds.clear();
		}
		progress.part = part;
		progress.tick = tick;
		progress.ticks = ticks;
	}

	void logMemory(const char* part, std::uint32_t tick, std::uint32_t ticks, const std::function<std::string()>& holds) {
		noteProgress(part, tick, ticks);
		if (!isQuarter(tick, ticks)) {
			return;
		}
		const std::int64_t bytes = processBytes();
		bool			   hasRoom = false;
		{
			const std::scoped_lock lock(progressMutex);
			hasRoom = bytes < progress.limitBytes / 2;
		}
		const std::string	   counted = hasRoom ? holds() : "";
		const std::scoped_lock lock(progressMutex);
		if (!counted.empty()) {
			progress.holds = counted;
		}
		std::fprintf(stderr, "  memory  %s\n", lineOf(progress, bytes).c_str());
	}

	namespace {

		double cyclesNow() {
			ULONG64 cycles = 0;
			QueryThreadCycleTime(GetCurrentThread(), &cycles);
			return static_cast<double>(cycles);
		}

		// GetThreadTimes only moves every 15.6 ms. The cycle count runs at one rate on any core, found here by spinning; the
		// most of several tries is one nobody interrupted.
		double cyclesPerSecond() {
			double most = 0.0;
			for (int tries = 0; tries < 8; ++tries) {
				const Clock::time_point begun = Clock::now();
				const double			before = cyclesNow();
				while (secondsSince(begun) < 0.004) {
				}
				most = std::max(most, (cyclesNow() - before) / secondsSince(begun));
			}
			return most;
		}

	} // namespace

	double processorSeconds() {
		static const double rate = cyclesPerSecond();
		return cyclesNow() / rate;
	}

} // namespace prototype
