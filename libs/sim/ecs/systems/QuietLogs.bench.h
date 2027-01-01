#pragma once

#include <cedar/utils/Log.h>

#include <array>
#include <cstddef>

namespace ecs::testing {

	// Every log category at Warning for a bench's run, the levels before it put back after. Initialized
	// first, so the levels don't depend on whether another bench initialized the logger.
	class QuietLogs {
	  public:
		QuietLogs() {
			cedar::Logger::initialize();
			for (std::size_t category = 0; category < saved.size(); ++category) {
				saved[category] = cedar::Logger::getLevel(static_cast<cedar::LogCategory>(category));
				cedar::Logger::setLevel(static_cast<cedar::LogCategory>(category), cedar::LogLevel::Warning);
			}
		}
		~QuietLogs() {
			for (std::size_t category = 0; category < saved.size(); ++category) {
				cedar::Logger::setLevel(static_cast<cedar::LogCategory>(category), saved[category]);
			}
		}
		QuietLogs(const QuietLogs&) = delete;
		QuietLogs& operator=(const QuietLogs&) = delete;

	  private:
		std::array<cedar::LogLevel, static_cast<std::size_t>(cedar::LogCategory::Count)> saved{};
	};

} // namespace ecs::testing
