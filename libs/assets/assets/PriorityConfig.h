#pragma once

// Priority Configuration
// The arbitration file (assets/config/arbitration/, root <arbitration>): the ladder of named rungs, and the
// tunable weights for task priority calculations. First in the work config's load order.
//
// The AI arbitrates by a lexicographic (tier, score) key: an option's tier is the position of its rung in
// the ladder, and the <Bonuses> weights make up the within-tier score.
//
// See /docs/design/game-systems/colonists/priority-config.md for design details.

#include <bitset>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace pugi {
	class xml_node;
}

namespace assets {

	class ConfigReader;

	/// In-progress task config.
	/// Repurposed for the (tier, score) arbitration as the within-tier hysteresis margin: the
	/// stickiness added to the currently in-progress option's score so a same-tier challenger must
	/// beat it by more than this margin to win. It can never lift an option across a tier boundary
	/// (score only compares within a tier).
	struct InProgressBonusConfig {
		int16_t bonus = 0; // Within-tier hysteresis margin for the in-progress option
	};

	/// Within-tier distance factor config.
	/// Replaces the old +-50 distanceBonus for the (tier, score) arbitration. The distance factor is
	/// the dominant within-tier score term: it decreases monotonically with distance and is weighted
	/// to dominate skill (0-100) and task age (0-100) across the working range, so the nearest
	/// reachable source wins within a tier (fixes "chops a tree 70 m away over an adjacent one").
	/// Linear curve: factor(d) = maxFactor * max(0, 1 - d / maxDistance), clamped to [0, maxFactor].
	struct DistanceFactorConfig {
		float maxDistance = 0.0F; // Distance (m) at which the factor reaches 0
		float maxFactor = 0.0F;	  // Factor at distance 0 (dominates skill+age, exceeds hysteresis)
	};

	/// Task age bonus config
	struct TaskAgeBonusConfig {
		int16_t bonusPerMinute = 0; // Bonus per minute unclaimed
		int16_t maxBonus = 0;		// Cap for age bonus
	};

	/// Storage-priority weight config (AI arbitration, within the opportunistic_work rung only).
	/// A storage-stocking option's destination storage container has a StoragePriority for the item (Low..Critical,
	/// ranked 0..3). The within-tier score gains rank * weight, so a higher-priority destination storage container
	/// outranks a lower-priority one even when farther. Set to the distance factor's max (300) so
	/// storage priority DOMINATES distance within that rung (a Critical storage container farther away beats a Low one
	/// nearer). It can never cross a tier boundary: tier is compared first, lexicographically.
	struct StoragePriorityConfig {
		int16_t weight = 0; // Per-priority-rank score weight (rank 0..3 * weight, 4..7 while short of its minimum)
	};

	/// What a storage container being the owner's own is worth as a place for their things, beside its level and its
	/// distance (ecs::storageWorth). No job scores by it.
	struct OwnContainerConfig {
		int16_t weight = 0;
	};

	/// Marked work (colony-orders.md): a player mark adds `bonus` to its work option's within-rung score.
	struct MarkBonusConfig {
		int16_t bonus = 0;
	};

	/// Clearing a doorway (doors.md): what carrying a thing out of one adds to that work's within-rung score.
	struct DoorwayBonusConfig {
		int16_t bonus = 0;
	};

	/// The lean toward goods already harvested when a colonist weighs where to get them (queries::SupplyTrip): `share` is how
	/// much less than its time their trip costs him, from 0 to below 1.
	struct HarvestedLeanConfig {
		float share = 0.0F;
	};

	/// A colonist's work priorities (work-priorities.md): what a cell of the work table comes to. The player reads 1 to 9, 1
	/// first; the sim keeps a value from 0 to kTopWorkValue, `valuePerStep` apart from one shown number to the next.
	struct WorkPriorityConfig {
		int pointsPerStep = 0; // Within-rung score one shown number is worth
		int valuePerStep = 1;
		int onLevel = 1; // The shown number a row nobody has set has, and simple mode's "on"
		int seekPerStep = 0; // How much sooner one shown number has him go for a need, in points of the need
	};

	inline constexpr int kTopWorkValue = 1000;
	inline constexpr int kLowestWorkLevel = 9;

	/// The rungs the decision ranks its options on, each as its position in the ladder (0 the top), the
	/// handle a work entry's rung is too: a lower position outranks a higher one.
	struct DecisionRungs {
		uint8_t criticalNeed = 0;
		uint8_t lowMood = 0;
		uint8_t playerOrder = 0;
		uint8_t urgentNeed = 0;
		uint8_t ownUnfinishedWork = 0;
		uint8_t committedWork = 0;
		uint8_t ordinaryNeed = 0;
		uint8_t opportunisticWork = 0;
		uint8_t idle = 0;
	};

	/// Priority tuning configuration
	/// Loaded from assets/config/arbitration/priority-tuning.xml
	class PriorityConfig {
	  public:
		/// Get the singleton config instance
		static PriorityConfig& Get();

		// --- Loading ---

		/// Replaces everything with `configRoot / file`: false, with problems() saying why, when the file can't be
		/// read or a value in it is missing or malformed. Errors name the file as `file` is written.
		bool loadFromFile(const std::filesystem::path& configRoot, const std::filesystem::path& file);

		/// What the file got wrong: each names the file, the element and the attribute.
		[[nodiscard]] const std::vector<std::string>& problems() const { return problemList; }

		/// Clear all loaded config
		void clear();

		/// The ladder's rung names, highest first; a rung's position is its tier.
		[[nodiscard]] const std::vector<std::string>& rungs() const { return rungNames; }

		/// The rungs the decision ranks options on, found by name in the ladder at load. Each is the rung's
		/// position only when decisionRungProblems() is empty; loadWorkConfig fails the load otherwise.
		[[nodiscard]] const DecisionRungs& decisionRungs() const { return decisionRungPositions; }

		/// What is wrong with the ladder for the decision, each naming the file and the rungs: one problem for each of its
		/// rungs the ladder lacks, else one for the first two out of order; empty when the ladder has them all in order.
		[[nodiscard]] const std::vector<std::string>& decisionRungProblems() const { return decisionRungProblemList; }

		/// Whether a chain selected on the rung at `position` takes a claimed target from a holder on a lower rung who has
		/// not begun his work on it (task-claims.md, Bumping): the rung's `bumps="true"` in the ladder.
		[[nodiscard]] bool bumps(uint8_t position) const { return bumpingRungs.test(position); }

		// --- Bonus Calculations ---

		/// Calculate the within-tier distance factor for the (tier, score) arbitration: a strong,
		/// monotonically-decreasing nearest-source term. factor(d) = maxFactor * max(0, 1 - d/maxDistance).
		/// @param distance Distance to task target (meters)
		/// @return Distance factor in [0, maxFactor]
		[[nodiscard]] float calculateDistanceFactor(float distance) const;

		/// Get in-progress task bonus
		/// @return In-progress bonus value
		[[nodiscard]] int16_t getInProgressBonus() const;

		/// Get the per-rank storage-priority score weight (AI arbitration, within the opportunistic_work rung).
		/// @return Storage-priority weight value
		[[nodiscard]] int16_t getStoragePriorityWeight() const;

		/// What a storage container being the owner's own adds to its worth as a place for their things.
		[[nodiscard]] int16_t getOwnContainerWeight() const { return ownContainerConfig.weight; }

		/// The within-rung score a player mark adds to its work option.
		[[nodiscard]] int16_t getMarkBonus() const { return markBonusConfig.bonus; }

		/// The within-rung score that clearing a doorway adds to its work option.
		[[nodiscard]] int16_t getDoorwayBonus() const { return doorwayBonusConfig.bonus; }

		/// How much less than its time a trip for goods already harvested costs, as a share of it.
		[[nodiscard]] float getHarvestedLean() const { return harvestedLeanConfig.share; }

		/// The value behind the shown number `level`, 1 to kLowestWorkLevel.
		[[nodiscard]] int workValueAt(int level) const { return kTopWorkValue - level * workPriorityConfig.valuePerStep; }

		/// The shown number nearest `value`.
		[[nodiscard]] int workLevelOf(int value) const;

		/// The value of a row nobody has set, which scores nothing.
		[[nodiscard]] int workValueOn() const { return workValueAt(workPriorityConfig.onLevel); }

		/// The within-rung score of a work priority: pointsPerStep for each shown number above the "on" one, and as much less
		/// below it.
		[[nodiscard]] float calculateWorkPriorityBonus(int value) const;

		/// How far a need's row with this priority moves the level he goes at: seekPerStep up for each shown number above the
		/// "on" one, and as much down below it.
		[[nodiscard]] float calculateSeekShift(int value) const;

		/// Calculate task age bonus
		/// @param taskAge Age of task in seconds
		/// @return Age bonus
		[[nodiscard]] int16_t calculateTaskAgeBonus(float taskAge) const;

		// --- Config Getters ---

		[[nodiscard]] const DistanceFactorConfig&  getDistanceFactorConfig() const { return distanceFactorConfig; }
		[[nodiscard]] const TaskAgeBonusConfig&	   getTaskAgeConfig() const { return taskAgeConfig; }

	  private:
		PriorityConfig() = default;

		/// Read the one <ladder> under `root` into rungNames and bumpingRungs, adding what is wrong with it to `problems`, and
		/// a malformed `bumps` to `reader`.
		void parseLadder(const pugi::xml_node& root, const std::string& source, std::vector<std::string>& problems, ConfigReader& reader);

		/// Find the decision's rungs in rungNames, noting each one missing against `source`.
		void resolveDecisionRungs(const std::string& source);

		/// Parse bonuses from XML node
		void parseBonuses(const void* node, ConfigReader& reader);

		// --- Storage ---

		/// The ladder's rung names, highest first
		std::vector<std::string> rungNames;
		/// The rungs that bump, by position; a position is eight bits.
		std::bitset<256> bumpingRungs;

		DecisionRungs			 decisionRungPositions;
		std::vector<std::string> decisionRungProblemList;

		/// Bonus configs
		DistanceFactorConfig  distanceFactorConfig;
		InProgressBonusConfig inProgressConfig;
		StoragePriorityConfig storagePriorityConfig;
		OwnContainerConfig	  ownContainerConfig;
		MarkBonusConfig		  markBonusConfig;
		DoorwayBonusConfig	  doorwayBonusConfig;
		HarvestedLeanConfig	  harvestedLeanConfig;
		WorkPriorityConfig	  workPriorityConfig;
		TaskAgeBonusConfig	  taskAgeConfig;

		std::vector<std::string> problemList;
	};

} // namespace assets
