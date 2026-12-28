#include "CultivationSchema.h"

#include "assets/ConfigNumber.h"

#include <pugixml.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>

namespace assets {

	namespace {

		float readNumber(const pugi::xml_node& node, const char* name, std::vector<TreeDefIssue>& issues) {
			const std::string		   text = node.attribute(name).as_string();
			const std::optional<float> number = parseConfigNumber(text);
			if (!number.has_value()) {
				issues.push_back({node.name(), std::string(name) + " must be a number", text});
			}
			return number.value_or(0.0F);
		}

		float readRate(const pugi::xml_node& node, const char* name, std::vector<TreeDefIssue>& issues) {
			const std::string		   text = node.attribute(name).as_string();
			const std::optional<float> number = parseConfigNumber(text);
			if (!number.has_value() || *number <= 0.0F) {
				issues.push_back({node.name(), std::string(name) + " must be a number above 0", text});
				return 0.0F;
			}
			return *number;
		}

		Cultivation::Good readGood(const pugi::xml_node& node, std::vector<TreeDefIssue>& issues) {
			Cultivation::Good good;
			good.itemDefName = node.attribute("item").as_string();
			if (good.itemDefName.empty()) {
				issues.push_back({node.name(), "item must name an item", ""});
			}
			good.perSquareMeter = readRate(node, "perM2", issues);
			return good;
		}

		std::optional<uint8_t> classNamed(const std::vector<AgeClass>& ageClasses, std::string_view name) {
			const auto found = std::ranges::find(ageClasses, name, &AgeClass::name);
			if (found == ageClasses.end()) {
				return std::nullopt;
			}
			return static_cast<uint8_t>(found - ageClasses.begin());
		}

		void readStages(
			const pugi::xml_node& growth, const std::vector<AgeClass>& ageClasses, Cultivation& cultivation, std::vector<TreeDefIssue>& issues
		) {
			const std::optional<uint8_t> ripe = classNamed(ageClasses, kRipeClass);
			const std::optional<uint8_t> pastRipe = classNamed(ageClasses, kPastRipeClass);
			cultivation.ripe = ripe.value_or(0);
			cultivation.pastRipe = pastRipe.value_or(0);
			if (!pastRipe.has_value()) {
				issues.push_back({"cultivation", "needs an age class named PastRipe", ""});
			}

			std::vector<bool> isStage(ageClasses.size(), false);
			std::string		  last;
			for (const pugi::xml_node node : growth.children("stage")) {
				last = node.attribute("name").as_string();
				const float					 degreeDays = readRate(node, "degreeDays", issues);
				const std::optional<uint8_t> ageClass = classNamed(ageClasses, last);
				if (!ageClass.has_value()) {
					issues.push_back({"stage", "name must be one of the plant's age classes", last});
				} else if (ageClass == pastRipe) {
					issues.push_back({"stage", "PastRipe is no stage of growth: <afterRipe> says when it comes", last});
				} else if (isStage[*ageClass]) {
					issues.push_back({"stage", "duplicate stage", last});
				} else {
					isStage[*ageClass] = true;
					cultivation.stages.push_back({.ageClass = *ageClass, .degreeDays = degreeDays});
				}
			}
			if (last != kRipeClass) {
				issues.push_back({"growth", "the last <stage> must be Ripe", last});
			}
			for (std::size_t i = 0; i < ageClasses.size(); ++i) {
				if (!isStage[i] && ageClasses[i].name != kPastRipeClass && ageClasses[i].name != kRipeClass) {
					issues.push_back({"growth", "every age class but PastRipe needs a <stage> with its degree-days", ageClasses[i].name});
				}
			}
		}

	} // namespace

	std::optional<Cultivation> readCultivation(
		const pugi::xml_node& defNode, const std::vector<AgeClass>& ageClasses, std::vector<TreeDefIssue>& issues
	) {
		const pugi::xml_node block = defNode.child("cultivation");
		if (!block) {
			return std::nullopt;
		}
		if (ageClasses.empty()) {
			if (!defNode.child("ageClasses")) { // a refused block has issues of its own
				issues.push_back({"cultivation", "needs <ageClasses>, which are the crop's stages", ""});
			}
			return std::nullopt;
		}

		const std::size_t issuesBefore = issues.size();
		Cultivation		  cultivation;
		const auto		  child = [&](const char* name) {
			   const pugi::xml_node node = block.child(name);
			   if (!node) {
				   issues.push_back({"cultivation", std::string("needs a <") + name + ">", ""});
			   }
			   return node;
		};
		if (const pugi::xml_node seed = child("seed")) {
			cultivation.seed = readGood(seed, issues);
		}
		if (const pugi::xml_node product = child("product")) {
			cultivation.product = readGood(product, issues);
		}
		if (const pugi::xml_node growth = child("growth")) {
			const std::size_t issuesBeforeGrowth = issues.size();
			cultivation.baseC = readNumber(growth, "baseC", issues);
			cultivation.ceilingC = readNumber(growth, "ceilingC", issues);
			cultivation.sowAtLeastC = readNumber(growth, "sowAtLeastC", issues);
			if (issues.size() == issuesBeforeGrowth && cultivation.ceilingC <= cultivation.baseC) {
				issues.push_back({"growth", "ceilingC must be above baseC", growth.attribute("ceilingC").as_string()});
			}
			readStages(growth, ageClasses, cultivation, issues);
		}
		if (const pugi::xml_node afterRipe = child("afterRipe")) {
			cultivation.holdsDays = readRate(afterRipe, "holdsDays", issues);
			cultivation.lossPerDay = readRate(afterRipe, "lossPerDay", issues);
		}

		if (issues.size() != issuesBefore) {
			return std::nullopt;
		}
		return cultivation;
	}

} // namespace assets
