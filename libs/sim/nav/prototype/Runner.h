#pragma once

#include "MeshVariant.h"

#include <filesystem>
#include <string>
#include <vector>

// Plays a case on a variant and measures it, the same way for all of them.

namespace prototype {

	struct RunOptions {
		// Waits out every tick's time. Without it the next tick begins as soon as nothing runs that it could wait for, which gives
		// the same waits in less time.
		bool   isPaced = false;
		double simulationMilliseconds = 0.0; // other work, on the simulation's thread, in each tick
		bool   hasDetails = false;			 // two more files, by tick and by patch
		std::string note = "busy machine, not a result";
	};

	// The numbers of one run, by name, in the order of the file's columns.
	using Row = std::vector<std::pair<std::string, std::string>>;

	// The best animals' routes there are, on all there is to know, kept in a file for every variant to be held against. Works
	// them out unless the file is of this very play.
	void prepareBestRoutes(const CountryMap& map, const Play& play, const std::filesystem::path& folder);

	Row	 play(const VariantEntry& entry, const CountryMap& map, const Play& play, const RunOptions& options, const std::filesystem::path& folder);
	void appendRow(const Row& row, const std::filesystem::path& file);
	void printTable(const std::filesystem::path& file); // of every row in it

} // namespace prototype
