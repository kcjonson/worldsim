#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>

namespace geometry {

	// Thrown by debug builds when a loop runs far past anything real input has asked of it,
	// which only a broken invariant does, so a hang becomes a failure that names the loop.
	class IterationCapExceeded : public std::runtime_error {
	  public:
		IterationCapExceeded(const char* loop, std::int64_t count, std::int64_t cap)
			: std::runtime_error(std::string(loop) + ": " + std::to_string(count) + " is past the debug cap of " + std::to_string(cap)) {}
	};

} // namespace geometry
