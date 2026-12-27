#include "Memory.h"

#include "Clock.h"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <new>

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
