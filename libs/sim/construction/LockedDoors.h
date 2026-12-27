#pragma once

#include "ConstructionWorld.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace construction {

	// The built doors set to LockedClosed, ascending by id.
	class LockedDoors {
	  public:
		// Reads them again if a piece or a door's setting has changed since they were read.
		void										refresh(const ConstructionWorld& world);
		[[nodiscard]] const std::vector<OpeningId>& ids() const { return doors; }

	  private:
		std::optional<std::uint64_t> version;
		std::uint64_t				 settingVersion = 0;
		std::vector<OpeningId>		 doors;
	};

} // namespace construction
