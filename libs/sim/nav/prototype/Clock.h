#pragma once

#include <chrono>

namespace prototype {

	using Clock = std::chrono::steady_clock;

	inline double secondsBetween(Clock::time_point from, Clock::time_point until) {
		return std::chrono::duration<double>(until - from).count();
	}
	inline double secondsSince(Clock::time_point begun) {
		return secondsBetween(begun, Clock::now());
	}

	// Processor time of the calling thread so far, which stands still while others have the core. Its zero means nothing.
	double processorSeconds();

	// When a job ran and what it cost, to be made on the thread that does it.
	struct WorkTime {
		Clock::time_point began;
		Clock::time_point ended;
		double			  processorSeconds = 0.0;

		double elapsedSeconds() const { return secondsBetween(began, ended); }
	};
	class WorkTimer {
	  public:
		explicit WorkTimer(WorkTime& time)
			: time(time),
			  before(processorSeconds()) {
			time.began = Clock::now();
		}
		~WorkTimer() {
			time.ended = Clock::now();
			time.processorSeconds = processorSeconds() - before;
		}
		WorkTimer(const WorkTimer&) = delete;
		WorkTimer& operator=(const WorkTimer&) = delete;

	  private:
		WorkTime& time;
		double	  before;
	};

} // namespace prototype
