// Priority Configuration Implementation
// Handles XML parsing with pugixml for priority tuning values.

#include "assets/PriorityConfig.h"

#include "assets/ConfigNumber.h"
#include "assets/ConfigXml.h"

#include <cedar/utils/Log.h>

#include <pugixml.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string_view>
#include <vector>

namespace assets {

	namespace {
		constexpr int kInt16Min = std::numeric_limits<int16_t>::min();
		constexpr int kInt16Max = std::numeric_limits<int16_t>::max();

		/// Each rung the decision ranks options on, by its ladder name.
		struct DecisionRungName {
			std::string_view name;
			uint8_t DecisionRungs::* position;
		};
		constexpr std::array<DecisionRungName, 9> kDecisionRungNames = {{
			{"critical_need", &DecisionRungs::criticalNeed},
			{"low_mood", &DecisionRungs::lowMood},
			{"player_order", &DecisionRungs::playerOrder},
			{"urgent_need", &DecisionRungs::urgentNeed},
			{"own_unfinished_work", &DecisionRungs::ownUnfinishedWork},
			{"committed_work", &DecisionRungs::committedWork},
			{"ordinary_need", &DecisionRungs::ordinaryNeed},
			{"opportunistic_work", &DecisionRungs::opportunisticWork},
			{"idle", &DecisionRungs::idle},
		}};

		/// The base-2 logarithm of `value`, 1 or more, to about 1e-14. std::log2 may differ in its last bit from one machine to
		/// another, and two colonies would then decide apart.
		[[nodiscard]] double log2Of(double value) {
			constexpr int	   kMantissaBits = 52;
			constexpr int	   kExponentBias = 1023;
			constexpr uint64_t kMantissaMask = (uint64_t{1} << kMantissaBits) - 1;
			constexpr double   kSquareRootOfTwo = 1.4142135623730951;
			constexpr double   kTwoOverLnTwo = 2.8853900817779268;

			const auto bits = std::bit_cast<uint64_t>(value);
			int		   exponent = static_cast<int>(bits >> kMantissaBits) - kExponentBias;
			double	   mantissa = std::bit_cast<double>((bits & kMantissaMask) | (static_cast<uint64_t>(kExponentBias) << kMantissaBits));
			if (mantissa > kSquareRootOfTwo) {
				mantissa *= 0.5;
				++exponent;
			}
			// ln(m) = 2 * (r + r^3 / 3 + r^5 / 5 + ...) with r = (m - 1) / (m + 1), at most 0.172 here.
			const double ratio = (mantissa - 1.0) / (mantissa + 1.0);
			const double square = ratio * ratio;
			double		 sum = 0.0;
			for (int power = 15; power >= 1; power -= 2) {
				sum = sum * square + 1.0 / power;
			}
			return exponent + kTwoOverLnTwo * ratio * sum;
		}

		/// Two to the `exponent`, 0 or more, to about 1e-14, the same on every machine as log2Of is.
		[[nodiscard]] double powerOfTwo(double exponent) {
			constexpr double kLnTwo = 0.6931471805599453;
			// Past the largest double's, which is infinite all the same.
			const double whole = std::floor(std::min(exponent, 1100.0));
			const double power = (std::min(exponent, 1100.0) - whole) * kLnTwo;
			double		 sum = 1.0;
			for (int term = 17; term >= 1; --term) {
				sum = 1.0 + (sum * power / term);
			}
			return std::ldexp(sum, static_cast<int>(whole));
		}
	} // namespace

	PriorityConfig& PriorityConfig::Get() {
		static PriorityConfig instance;
		return instance;
	}

	bool PriorityConfig::loadFromFile(const std::filesystem::path& configRoot, const std::filesystem::path& file) {
		clear();

		const std::string	 source = file.generic_string();
		pugi::xml_document	 document;
		const pugi::xml_node root = readRootElement(document, configRoot / file, "arbitration", source, problemList);
		if (!root) {
			return false;
		}

		ConfigReader			 reader(source);
		std::vector<std::string> structure;
		onlyAttributes(root, {}, "<arbitration>", source, structure);
		for (const pugi::xml_node child : root.children()) {
			const std::string_view element = child.name();
			if (child.type() == pugi::node_element && element != "ladder" && element != "Bonuses") {
				structure.push_back(source + ": <arbitration>: unknown element <" + std::string(element) + ">");
			}
		}
		parseLadder(root, source, structure, reader);
		resolveDecisionRungs(source);

		const pugi::xml_node bonusesNode = root.child("Bonuses");
		parseBonuses(&bonusesNode, reader);

		std::vector<std::string> problems = std::move(structure);
		std::vector<std::string> numbers = reader.takeProblems();
		problems.insert(problems.end(), numbers.begin(), numbers.end());
		if (!problems.empty()) {
			clear();
			problemList = std::move(problems);
			LOG_ERROR(Engine, "Priority config %s has %zu bad value(s)", source.c_str(), problemList.size());
			return false;
		}

		LOG_INFO(Engine, "Loaded priority config from %s", source.c_str());
		return true;
	}

	void PriorityConfig::clear() {
		rungNames.clear();
		bumpingRungs.reset();
		decisionRungPositions = DecisionRungs{};
		decisionRungProblemList.clear();

		distanceFactorConfig = DistanceFactorConfig{};
		inProgressConfig = InProgressBonusConfig{};
		storagePriorityConfig = StoragePriorityConfig{};
		belowMinimumConfig = BelowMinimumConfig{};
		refillAgainstWorkConfig = RefillAgainstWorkConfig{};
		stockingConfig = StockingConfig{};
		sameGoodsConfig = SameGoodsConfig{};
		boundGoodsConfig = BoundGoodsConfig{};
		waitingConfig = WaitingConfig{};
		addedWalkConfig = AddedWalkConfig{};
		ownContainerConfig = OwnContainerConfig{};
		markBonusConfig = MarkBonusConfig{};
		doorwayBonusConfig = DoorwayBonusConfig{};
		harvestedLeanConfig = HarvestedLeanConfig{};
		workPriorityConfig = WorkPriorityConfig{};
		problemList.clear();
	}

	float PriorityConfig::calculateDistanceFactor(float distance) const {
		if (distance <= 0.0F || distanceFactorConfig.scale <= 0.0F) {
			return 0.0F;
		}
		const double scales = static_cast<double>(distance) / static_cast<double>(distanceFactorConfig.scale);
		return static_cast<float>(-static_cast<double>(distanceFactorConfig.factor) * log2Of(1.0 + scales));
	}

	int16_t PriorityConfig::getInProgressBonus() const {
		return inProgressConfig.bonus;
	}

	int16_t PriorityConfig::getStoragePriorityWeight() const {
		return storagePriorityConfig.weight;
	}

	int PriorityConfig::workLevelOf(int value) const {
		const float level = static_cast<float>(kTopWorkValue - value) / static_cast<float>(workPriorityConfig.valuePerStep);
		return std::clamp(static_cast<int>(std::lround(level)), 1, kLowestWorkLevel);
	}

	float PriorityConfig::calculateWorkPriorityBonus(int value) const {
		return static_cast<float>((value - workValueOn()) * workPriorityConfig.pointsPerStep) / static_cast<float>(workPriorityConfig.valuePerStep);
	}

	float PriorityConfig::calculateSeekShift(int value) const {
		return static_cast<float>((value - workValueOn()) * workPriorityConfig.seekPerStep) / static_cast<float>(workPriorityConfig.valuePerStep);
	}

	float PriorityConfig::calculateBelowMinimumBonus(float missingShare) const {
		return static_cast<float>(belowMinimumConfig.bonus) + static_cast<float>(belowMinimumConfig.missing) * std::clamp(missingShare, 0.0F, 1.0F);
	}

	float PriorityConfig::calculateRefillAgainstWork(float missingShare) const {
		return static_cast<float>(refillAgainstWorkConfig.bonus) +
			   static_cast<float>(refillAgainstWorkConfig.missing) * std::clamp(missingShare, 0.0F, 1.0F);
	}

	float PriorityConfig::calculateWaitingBonus(double gameHours) const {
		const double bonus = std::max(0.0, gameHours) * waitingConfig.bonusPerHour;
		return static_cast<float>(std::min(bonus, static_cast<double>(waitingConfig.maxBonus)));
	}

	float PriorityConfig::calculateMostAddedMeters(float missingShare) const {
		if (distanceFactorConfig.factor <= 0.0F) {
			return std::numeric_limits<float>::infinity();
		}
		// Where calculateDistanceFactor times the hurry comes to tripSaved.
		const double hurried = 1.0 + (static_cast<double>(addedWalkConfig.hurry) * static_cast<double>(std::clamp(missingShare, 0.0F, 1.0F)));
		const double doublings = static_cast<double>(addedWalkConfig.tripSaved) / (hurried * static_cast<double>(distanceFactorConfig.factor));
		return static_cast<float>(static_cast<double>(distanceFactorConfig.scale) * (powerOfTwo(doublings) - 1.0));
	}

	void PriorityConfig::parseBonuses(const void* nodePtr, ConfigReader& reader) {
		const pugi::xml_node& node = *static_cast<const pugi::xml_node*>(nodePtr);

		const pugi::xml_node distanceNode = node.child("DistanceFactor");
		distanceFactorConfig.factor = reader.childNumber(distanceNode, "DistanceFactor", "factor");
		distanceFactorConfig.scale = reader.childNumber(distanceNode, "DistanceFactor", "scale");

		inProgressConfig.bonus =
			static_cast<int16_t>(reader.childInteger(node.child("InProgress"), "InProgress", "bonus", kInt16Min, kInt16Max));

		storagePriorityConfig.weight =
			static_cast<int16_t>(reader.childInteger(node.child("StoragePriority"), "StoragePriority", "weight", kInt16Min, kInt16Max));

		const pugi::xml_node minimumNode = node.child("BelowMinimum");
		belowMinimumConfig.bonus = static_cast<int16_t>(reader.childInteger(minimumNode, "BelowMinimum", "bonus", 0, kInt16Max));
		belowMinimumConfig.missing = static_cast<int16_t>(reader.childInteger(minimumNode, "BelowMinimum", "missing", 0, kInt16Max));

		const pugi::xml_node refillNode = node.child("RefillAgainstWork");
		refillAgainstWorkConfig.bonus = static_cast<int16_t>(reader.childInteger(refillNode, "RefillAgainstWork", "bonus", 0, kInt16Max));
		refillAgainstWorkConfig.missing =
			static_cast<int16_t>(reader.childInteger(refillNode, "RefillAgainstWork", "missing", 0, kInt16Max));
		refillAgainstWorkConfig.startsAt = reader.childNumber(refillNode, "RefillAgainstWork", "startsAt");
		if (refillAgainstWorkConfig.startsAt <= 0.0F || refillAgainstWorkConfig.startsAt > 1.0F) {
			reader.refuseChild(refillNode, "RefillAgainstWork", "startsAt", "above 0 and at most 1");
		}

		const pugi::xml_node stockingNode = node.child("Stocking");
		stockingConfig.withinMeters = reader.childNumber(stockingNode, "Stocking", "withinMeters");
		if (stockingConfig.withinMeters <= 0.0F) {
			reader.refuseChild(stockingNode, "Stocking", "withinMeters", "above 0");
		}

		sameGoodsConfig.bonus =
			static_cast<int16_t>(reader.childInteger(node.child("SameGoods"), "SameGoods", "bonus", 0, kInt16Max));

		boundGoodsConfig.bonus =
			static_cast<int16_t>(reader.childInteger(node.child("BoundGoods"), "BoundGoods", "bonus", 0, kInt16Max));

		const pugi::xml_node waitingNode = node.child("Waiting");
		waitingConfig.bonusPerHour = static_cast<int16_t>(reader.childInteger(waitingNode, "Waiting", "bonusPerHour", 0, kInt16Max));
		waitingConfig.maxBonus = static_cast<int16_t>(reader.childInteger(waitingNode, "Waiting", "maxBonus", 0, kInt16Max));

		const pugi::xml_node addedWalkNode = node.child("AddedWalk");
		addedWalkConfig.tripSaved = static_cast<int16_t>(reader.childInteger(addedWalkNode, "AddedWalk", "tripSaved", 0, kInt16Max));
		addedWalkConfig.hurry = reader.childNumber(addedWalkNode, "AddedWalk", "hurry");
		if (addedWalkConfig.hurry < 0.0F) {
			reader.refuseChild(addedWalkNode, "AddedWalk", "hurry", "0 or more");
		}

		ownContainerConfig.weight =
			static_cast<int16_t>(reader.childInteger(node.child("OwnContainer"), "OwnContainer", "weight", 0, kInt16Max));

		markBonusConfig.bonus =
			static_cast<int16_t>(reader.childInteger(node.child("MarkBonus"), "MarkBonus", "bonus", kInt16Min, kInt16Max));

		doorwayBonusConfig.bonus =
			static_cast<int16_t>(reader.childInteger(node.child("DoorwayBonus"), "DoorwayBonus", "bonus", 0, kInt16Max));

		const pugi::xml_node leanNode = node.child("HarvestedLean");
		harvestedLeanConfig.share = reader.childNumber(leanNode, "HarvestedLean", "share");
		if (harvestedLeanConfig.share < 0.0F || harvestedLeanConfig.share >= 1.0F) {
			reader.refuseChild(leanNode, "HarvestedLean", "share", "from 0 to below 1");
		}

		const pugi::xml_node workNode = node.child("WorkPriority");
		workPriorityConfig.pointsPerStep = reader.childInteger(workNode, "WorkPriority", "pointsPerStep", 0, kInt16Max);
		workPriorityConfig.valuePerStep = reader.childInteger(workNode, "WorkPriority", "valuePerStep", 1, kTopWorkValue / kLowestWorkLevel);
		workPriorityConfig.onLevel = reader.childInteger(workNode, "WorkPriority", "onLevel", 1, kLowestWorkLevel);
		workPriorityConfig.seekPerStep = reader.childInteger(workNode, "WorkPriority", "seekPerStep", 0, 100);
	}

	void PriorityConfig::parseLadder(const pugi::xml_node& root, const std::string& source, std::vector<std::string>& problems, ConfigReader& reader) {
		const auto ladders = root.children("ladder");
		const auto count = std::distance(ladders.begin(), ladders.end());
		if (count != 1) {
			problems.push_back(source + ": <arbitration> has " + std::to_string(count) + " <ladder> elements; the ladder is declared once");
			return;
		}
		const pugi::xml_node ladder = root.child("ladder");
		onlyAttributes(ladder, {}, "<ladder>", source, problems);
		const std::size_t problemsBefore = problems.size();
		std::size_t		  index = 0;
		for (const pugi::xml_node rung : ladder.children()) {
			if (rung.type() != pugi::node_element) {
				continue;
			}
			if (std::string_view(rung.name()) != "rung") {
				problems.push_back(source + ": <ladder>: unknown element <" + std::string(rung.name()) + ">");
				continue;
			}
			const std::string label = "<ladder> rung " + std::to_string(++index);
			onlyAttributes(rung, {"name", "bumps"}, label, source, problems);
			const std::string name = rung.attribute("name").value();
			if (name.empty()) {
				problems.push_back(source + ": " + label + " name is missing");
			} else if (std::ranges::find(rungNames, name) != rungNames.end()) {
				problems.push_back(source + ": " + label + " name \"" + name + "\" is given twice");
			} else {
				rungNames.push_back(name);
			}
			// A rung left without `bumps` takes nothing from anyone. Positions past the eight bits fail the load below.
			if (reader.labeledBoolean(label, rung, "bumps").value_or(false) && index - 1 < bumpingRungs.size()) {
				bumpingRungs.set(index - 1);
			}
		}
		// A rung's position is stored in eight bits, with 255 kept for a task nothing has ranked; survival is the rung
		// the loaders keep for threats.
		constexpr std::size_t kMaxRungs = 255;
		if (index == 0) {
			problems.push_back(source + ": <ladder> has no <rung>");
		} else if (index > kMaxRungs) {
			problems.push_back(
				source + ": <ladder> has " + std::to_string(index) + " rungs; it holds at most " + std::to_string(kMaxRungs)
			);
		} else if (problems.size() == problemsBefore && std::ranges::find(rungNames, "survival") == rungNames.end()) {
			problems.push_back(source + ": <ladder> has no rung named \"survival\", which is reserved for threats");
		}
	}

	void PriorityConfig::resolveDecisionRungs(const std::string& source) {
		for (const DecisionRungName& rung : kDecisionRungNames) {
			const auto found = std::ranges::find(rungNames, rung.name);
			if (found == rungNames.end()) {
				decisionRungProblemList.push_back(
					source + ": <ladder> has no rung named \"" + std::string(rung.name) + "\", which the decision ranks options on"
				);
			} else {
				decisionRungPositions.*rung.position = static_cast<uint8_t>(found - rungNames.begin());
			}
		}
		if (!decisionRungProblemList.empty()) {
			return;
		}
		// The decision reads an unranked task, and a decision with nothing selected, as idle, so idle must be the lowest
		// of its rungs, and they keep the order the decision was written for. Other rungs may sit anywhere among them.
		for (std::size_t index = 1; index < kDecisionRungNames.size(); ++index) {
			const DecisionRungName& higher = kDecisionRungNames[index - 1];
			const DecisionRungName& lower = kDecisionRungNames[index];
			if (decisionRungPositions.*higher.position > decisionRungPositions.*lower.position) {
				decisionRungProblemList.push_back(
					source + ": <ladder> has \"" + std::string(lower.name) + "\" above \"" + std::string(higher.name) +
					"\"; the decision ranks options on critical_need, low_mood, player_order, urgent_need, own_unfinished_work, committed_work, "
					"ordinary_need, opportunistic_work, and idle, in that order"
				);
				return;
			}
		}
	}

} // namespace assets
