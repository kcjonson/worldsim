#pragma once

// Terrain tuning that belongs to no ground def. Loaded from assets/config/terrain/terrain.xml (root
// <Terrain>). Each land surface's walking speed is its ground def's <speedModifier>; water has no
// ground def, so the pace a mover wades a fordable stream at is here.

#include <filesystem>
#include <string>
#include <vector>

namespace assets {

	class TerrainConfig {
	  public:
		/// The game's terrain config, filled by loadWorkConfig.
		static TerrainConfig& Get();

		/// Replaces everything with `configRoot / file`: false, with problems() saying why, when the file can't be
		/// read or a value in it is missing or malformed. Errors name the file as `file` is written.
		bool loadFromFile(const std::filesystem::path& configRoot, const std::filesystem::path& file);

		/// What the file got wrong: each names the file and the element.
		[[nodiscard]] const std::vector<std::string>& problems() const { return problemList; }

		void clear();

		[[nodiscard]] bool loaded() const { return isLoaded; }

		/// Every mover's walking speed multiplier while he wades a fordable stream (1 = no change).
		[[nodiscard]] float wadingSpeedModifier() const { return wadingModifier; }

	  private:
		bool					 isLoaded = false;
		float					 wadingModifier = 0.0F;
		std::vector<std::string> problemList;
	};

} // namespace assets
