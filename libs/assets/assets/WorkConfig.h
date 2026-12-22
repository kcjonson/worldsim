#pragma once

// Work configuration: the arbitration file (the ladder and priority tuning) from arbitration/, construction,
// mood and memory from the human's folder (and every loaded figure's <postures> bands against that mood), and the terrain tuning from terrain/, loaded into their registries
// and cross-validated.

#include "assets/CreatureConfigFiles.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace assets {

	class MoodConfig;
	struct FigureDef;

	/// The rows of `figure`'s <postures> table whose band is no band of `mood`, one problem a row, named for the def
	/// `defName`: such a row never matches, so the posture it gives is never held.
	[[nodiscard]] std::vector<std::string> postureBandProblems(std::string_view defName, const FigureDef& figure, const MoodConfig& mood);

	/// Clears the work-config registries and loads them from configRoot (the folder holding arbitration/,
	/// construction/, and terrain/terrain.xml) and the mood and memory config from `human`'s one <Mood> and
	/// one <Memory> file, in dependency order, then cross-validates them. `human` must have no errors and its
	/// one <Mood> and one <Memory> file (asserted): a caller with a broken human folder reports its errors and
	/// loads nothing.
	/// Returns every error found; an empty list means the configuration is loaded and valid.
	[[nodiscard]] std::vector<std::string> loadWorkConfig(const std::filesystem::path& configRoot, const CreatureConfigFiles& human);

} // namespace assets
