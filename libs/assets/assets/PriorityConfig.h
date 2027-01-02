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

	/// Within-tier distance factor config: -factor * log2(1 + metres / scale), 0 at his feet, -factor at `scale` metres, and
	/// falling for good. Every metre counts, and each counts less the farther off it is.
	struct DistanceFactorConfig {
		float factor = 0.0F;
		float scale = 0.0F; // metres
	};

	/// What stocking a storage container short of its minimum adds to a haul's score: `bonus`, and up to `missing` more by the
	/// share of the minimum that is missing.
	struct BelowMinimumConfig {
		int16_t bonus = 0;
		int16_t missing = 0;
	};

	/// What a refill is worth against tilling, building, and marked work, in place of BelowMinimumConfig's: `bonus`, and up to
	/// `missing` more by the share of the minimum that is missing, from `startsAt` of it on.
	struct RefillAgainstWorkConfig {
		int16_t bonus = 0;
		int16_t missing = 0;
		float	startsAt = 0.0F;
	};

	/// How far from a storage container goods may lie that only stock it.
	struct StockingConfig {
		float withinMeters = 0.0F;
	};

	/// What the source a hauler tops his load up from gains: more of the goods he carries.
	struct SameGoodsConfig {
		int16_t bonus = 0;
	};

	/// What a haul gains for a loose pile cut for the minimum it fills (ResourceStack::boundFor).
	struct BoundGoodsConfig {
		int16_t bonus = 0;
	};

	/// What a haul of a loose pile gains for each game hour it has lain there (ResourceStack::waitingSince), up to `maxBonus`.
	struct WaitingConfig {
		int16_t bonusPerHour = 0;
		int16_t maxBonus = 0;
	};

	/// How far out of his way a hauler with goods in hand goes for more (hauling-priority.md, Filling a load): while the distance
	/// factor of the metres a source adds to his walk in comes to no more than `tripSaved`. Once his load covers all its storage
	/// container is short of, each point of that counts 1 + `hurry` times, less the smaller the share of the minimum missing.
	struct AddedWalkConfig {
		int16_t tripSaved = 0;
		float	hurry = 0.0F;
	};

	/// Storage-priority weight config (AI arbitration, within the opportunistic_work rung only).
	/// A storage-stocking option's destination storage container has a StoragePriority for the item (Low..Critical,
	/// ranked 0..3). The within-tier score gains rank * weight, so a higher-priority destination storage container
	/// outranks a lower-priority one that is a good deal nearer. It can never cross a tier boundary: tier is compared
	/// first, lexicographically.
	struct StoragePriorityConfig {
		int16_t weight = 0;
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

		/// The within-tier distance factor of a target `distance` metres off (DistanceFactorConfig): 0 or less, never rising
		/// with distance, and the same to the bit on every machine.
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

		/// What a haul gains for filling a minimum of which `missingShare`, 0 to 1, is missing.
		[[nodiscard]] float calculateBelowMinimumBonus(float missingShare) const;

		/// What it is worth instead against tilling, building, and marked work, `missingShare` being the most that was missing
		/// since refilling began.
		[[nodiscard]] float calculateRefillAgainstWork(float missingShare) const;

		/// The share of a minimum missing from which a refill is weighed against that work.
		[[nodiscard]] float getRefillStartsAt() const { return refillAgainstWorkConfig.startsAt; }

		/// How far from a storage container goods may lie that only stock it, with no minimum short of them.
		[[nodiscard]] float getStockingMeters() const { return stockingConfig.withinMeters; }

		/// What the source a hauler tops his load up from gains.
		[[nodiscard]] int16_t getSameGoodsBonus() const { return sameGoodsConfig.bonus; }

		/// What a haul gains for a pile cut for the minimum it fills.
		[[nodiscard]] int16_t getBoundGoodsBonus() const { return boundGoodsConfig.bonus; }

		/// What a haul gains for a pile that has lain `gameHours`.
		[[nodiscard]] float calculateWaitingBonus(double gameHours) const;

		/// The most metres a source may add to a hauler's walk in and still be worth adding to his load: `missingShare`, 0 to 1,
		/// is what his load covers of the minimum it is for, and 0 where it leaves that short or there is none.
		[[nodiscard]] float calculateMostAddedMeters(float missingShare) const;

		// --- Config Getters ---

		[[nodiscard]] const DistanceFactorConfig& getDistanceFactorConfig() const { return distanceFactorConfig; }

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
		BelowMinimumConfig	  belowMinimumConfig;
		RefillAgainstWorkConfig refillAgainstWorkConfig;
		StockingConfig		  stockingConfig;
		SameGoodsConfig		  sameGoodsConfig;
		BoundGoodsConfig	  boundGoodsConfig;
		WaitingConfig		  waitingConfig;
		AddedWalkConfig		  addedWalkConfig;
		OwnContainerConfig	  ownContainerConfig;
		MarkBonusConfig		  markBonusConfig;
		DoorwayBonusConfig	  doorwayBonusConfig;
		HarvestedLeanConfig	  harvestedLeanConfig;
		WorkPriorityConfig	  workPriorityConfig;

		std::vector<std::string> problemList;
	};

} // namespace assets
