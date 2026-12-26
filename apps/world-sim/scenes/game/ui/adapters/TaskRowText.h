#pragma once

// TaskRowText - a task row's status and detail line worked out from plain facts, kept apart from the
// adapter so world-sim-tests can link them without the ECS.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace world_sim::adapters {

	/// One or two names joined with ", "; more as the first two then "+N" ("Alice, Bob +2"); "" for none.
	[[nodiscard]] std::string joinNames(std::span<const std::string> names);

	/// "needs 12, 4 on the way", leaving out a part that is zero; "" when both are.
	[[nodiscard]] std::string quantityText(uint32_t needed, uint32_t onTheWay);

	/// A blocked craft's materials for its station's next job.
	struct CraftMaterials {
		uint32_t landed = 0;
		uint32_t required = 0;
	};

	/// What a goal row's status and detail are read from, gathered by the adapter.
	struct TaskRowFacts {
		bool  buildSite = false;		 // a construction umbrella: its status comes from the site
		bool  underConstruction = false; // build site: materials are in
		int	  buildPercent = 0;			 // build site
		bool  teardownSite = false;		 // a Deconstruct goal: its structure is being torn down
		int	  teardownPercent = 0;		 // teardown site: how much is torn down
		bool  blocked = false;			 // goal status Blocked
		bool  noSource = false;			 // goal status NoSource
		std::string tooFewOfOne;		 // NoSource with some known: why, "not enough of one cloth"
		bool  nowhereToStand = false;	 // goal status NowhereToStand: its item has no room in any use area
		bool  allSourcesClaimed = false;
		std::string missingTool;		 // the tool type a cut waits on, "" when a colonist could cut for it
		std::string toolOwned;			 // toolOwnedText for it, "the only Axe is Ana's"; "" unless every such tool is somebody's
		std::string waitsOn;			 // why nobody takes up a storage container's short goods, "" when nothing keeps them from it
		float distance = 0.0F;					   // meters from the reference point
		std::optional<CraftMaterials> materials; // a blocked craft's
		uint32_t					  needed = 0;	   // beyond what is on its way
		std::string					  neededItems;	   // "60 Wood, 8 Stick" in place of `needed`, where the row is for several things
		uint32_t					  onTheWay = 0;
		std::vector<std::string>	  waiting; // "needs 10 Wood: no known source", for what waits for another reason than the status's
		std::string					  workers; // joined names of who works it, "" for none
		std::string					  knownTo; // joined names of who was offered work toward it
	};

	struct TaskRowText {
		std::string status;
		std::string detail;
		bool		blocked = false;
		bool		unassigned = false;
	};

	/// The row's status, by precedence Blocked: nowhere to stand (over every other, a build site's too), Blocked, Waiting (no known source), or (not enough of one cloth) for a craft that takes any
	/// (the detail names whoever carries in part of what is wanted), Working, Blocked: needs a tool (the detail names it, or says whose every one is), Waiting (`waitsOn`), Waiting (all known sources claimed), then Available (further than 50m) or Unassigned; a build site reads Needs
	/// materials, Building, or Ready to build, and a teardown site Blocked (something still stands on
	/// it), Deconstructing, or Ready to deconstruct. The detail joins with "; " the status's own part, the
	/// quantities, and, while nobody works it, "known to" whoever was offered work toward it, then what `waiting` says.
	/// A build site nobody is at, still to be cleared with a `missingTool`, reads Blocked: needs a tool over Needs materials.
	[[nodiscard]] TaskRowText taskRowText(const TaskRowFacts& facts);

} // namespace world_sim::adapters
