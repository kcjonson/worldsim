#pragma once

#include "Budgets.h"
#include "MeshVariant.h"
#include "Stage.h"

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

// Plays a case on a variant and measures it, the same way for all of them.

namespace prototype {

	struct RunOptions {
		Budgets budgets = Budgets::ofPlay();
		// Waits out every step's time. Without it a step ends as soon as nothing runs, and what the variant would then have
		// idled away is taken as passed. Work a variant would put off to a quiet moment only shows with it.
		bool		isPaced = false;
		double		simulationMilliseconds = 0.0; // other work, on the simulation's thread, in each tick
		bool		hasDetails = false;			  // more files, by step, patch, turn of the search, and route
		std::string note = "busy machine, not a result";
	};

	// Which ticks of a play each step holds, and when it begins.
	class Steps {
	  public:
		Steps(const Play& play, const Budgets& budgets);

		double secondsEach() const { return seconds; }
		double tickSeconds() const { return tick; }
		// The first tick after those of a step.
		Tick ticksUntil(Step step) const;

	  private:
		double tick;	// at the play's speed
		double seconds;
		bool   isByFrame;
	};

	// The numbers of one run, by name, in the order of the file's columns. More than 0 in `rule_faults` makes them worthless.
	using Row = std::vector<std::pair<std::string, std::string>>;

	// The best animals' routes there are, on all there is to know, kept in a file for every variant to be held against. Works
	// them out unless the file is of this very play.
	void prepareBestRoutes(const CountryMap& map, const Play& play, const std::filesystem::path& folder);

	Row	 play(const VariantEntry& entry, const CountryMap& map, const Play& play, const RunOptions& options, const std::filesystem::path& folder);
	void appendRow(const Row& row, const std::filesystem::path& file);
	void printTable(const std::filesystem::path& file); // of every row in it

} // namespace prototype
