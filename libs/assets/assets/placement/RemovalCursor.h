#pragma once

// A reader's place in a PlacementExecutor's removals: the version of the log it has read up to. The executor keeps what
// a reader still holding its cursor has yet to read; a cursor reset or destroyed holds nothing back.

#include <cstdint>
#include <memory>

namespace assets {

	class PlacementExecutor;

	class RemovalCursor {
	  public:
		RemovalCursor() = default;

		/// Following an executor's removals (PlacementExecutor::followRemovals).
		[[nodiscard]] explicit operator bool() const { return read != nullptr; }

	  private:
		friend class PlacementExecutor;
		explicit RemovalCursor(std::uint64_t version)
			: read(std::make_shared<std::uint64_t>(version)) {}

		std::shared_ptr<std::uint64_t> read;
	};

} // namespace assets
