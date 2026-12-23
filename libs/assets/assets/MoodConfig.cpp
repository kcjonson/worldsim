#include "assets/MoodConfig.h"

#include "assets/ConfigNumber.h"
#include "assets/ConfigXml.h"

#include <cedar/utils/Log.h>

#include <pugixml.hpp>

#include <algorithm>
#include <cassert>
#include <initializer_list>
#include <iterator>
#include <string_view>
#include <utility>

namespace assets {

	namespace {

		/// Each attribute of `node` not among `allowed`, one problem each, naming the element as ConfigReader does.
		void attributesOnly(
			const pugi::xml_node& node, const char* element, std::initializer_list<std::string_view> allowed, const std::string& source,
			std::vector<std::string>& problems
		) {
			for (const pugi::xml_attribute attribute : node.attributes()) {
				if (std::ranges::find(allowed, std::string_view(attribute.name())) == allowed.end()) {
					problems.push_back(source + ": " + ConfigReader::describe(node, element) + ": unknown attribute '" + attribute.name() + "'");
				}
			}
		}

		/// Each child element of `node` not among `allowed`, one problem each.
		void childrenOnly(
			const pugi::xml_node& node, const char* element, std::initializer_list<std::string_view> allowed, const std::string& source,
			std::vector<std::string>& problems
		) {
			for (const pugi::xml_node child : node.children()) {
				if (child.type() == pugi::node_element && std::ranges::find(allowed, std::string_view(child.name())) == allowed.end()) {
					problems.push_back(source + ": <" + element + ">: unknown element <" + child.name() + ">");
				}
			}
		}

		/// A child `<name>` written exactly once, else a problem and an empty node.
		pugi::xml_node onlyChild(const pugi::xml_node& parent, const char* parentName, const char* name, const std::string& source, std::vector<std::string>& problems) {
			const auto		  children = parent.children(name);
			const std::size_t count = static_cast<std::size_t>(std::distance(children.begin(), children.end()));
			if (count != 1) {
				problems.push_back(source + ": <" + parentName + "> has " + std::to_string(count) + " <" + name + ">; it takes exactly one");
				return {};
			}
			return parent.child(name);
		}

		/// `<Episodes>`: every element once but the shift's rows, every number given and at least 0 but a shift row's, the
		/// roll's span above 0 and its chance at most 1, and the affinity's cap at or above where it starts.
		MoodEpisodes readEpisodes(const pugi::xml_node& node, ConfigReader& reader, const std::string& source, std::vector<std::string>& problems) {
			MoodEpisodes episodes;
			attributesOnly(node, "Episodes", {}, source, problems);
			childrenOnly(node, "Episodes", {"Roll", "Start", "Shift", "Relief", "Affinity", "Refusal"}, source, problems);
			// A name the element must give: missing or empty is a problem here, not a name nothing matches later.
			const auto required = [&](const pugi::xml_node& element, const char* name, const char* attribute) -> std::string {
				const std::string text = element.attribute(attribute).as_string();
				if (text.empty()) {
					reader.refuseAttribute(ConfigReader::describe(element, name), element, attribute, "a name");
				}
				return text;
			};
			const auto atLeastZero = [&](const pugi::xml_node& element, const char* name, const char* attribute) {
				const float value = reader.attributeNumber(element, name, attribute);
				if (value < 0.0F) {
					reader.refuseAttribute(ConfigReader::describe(element, name), element, attribute, "0 or more");
				}
				return value;
			};
			if (const pugi::xml_node roll = onlyChild(node, "Episodes", "Roll", source, problems)) {
				attributesOnly(roll, "Roll", {"below", "span", "exponent", "maxChance"}, source, problems);
				episodes.roll = {
					.below = atLeastZero(roll, "Roll", "below"),
					.span = atLeastZero(roll, "Roll", "span"),
					.exponent = atLeastZero(roll, "Roll", "exponent"),
					.maxChance = atLeastZero(roll, "Roll", "maxChance"),
				};
				if (episodes.roll.span == 0.0F) {
					reader.refuseAttribute("<Roll>", roll, "span", "above 0");
				}
				if (episodes.roll.maxChance > 1.0F) {
					reader.refuseAttribute("<Roll>", roll, "maxChance", "at most 1");
				}
			}
			if (const pugi::xml_node start = onlyChild(node, "Episodes", "Start", source, problems)) {
				attributesOnly(start, "Start", {"withinGameHours"}, source, problems);
				episodes.startWithinGameHours = atLeastZero(start, "Start", "withinGameHours");
				// None would end every pick an action holds off at once.
				if (episodes.startWithinGameHours == 0.0F) {
					reader.refuseAttribute("<Start>", start, "withinGameHours", "above 0");
				}
			}
			if (const pugi::xml_node shift = onlyChild(node, "Episodes", "Shift", source, problems)) {
				attributesOnly(shift, "Shift", {"most"}, source, problems);
				childrenOnly(shift, "Shift", {"Attribute", "Trait"}, source, problems);
				episodes.shift.most = atLeastZero(shift, "Shift", "most");
				for (const pugi::xml_node attribute : shift.children("Attribute")) {
					attributesOnly(attribute, "Attribute", {"name", "at", "pointsPerLevel"}, source, problems);
					const std::string name = required(attribute, "Attribute", "name");
					if (!name.empty() && std::ranges::find(episodes.shift.attributes, name, &EpisodeShiftAttribute::attribute) != episodes.shift.attributes.end()) {
						problems.push_back(source + ": <Shift> <Attribute name=\"" + name + "\"> is given twice");
					}
					episodes.shift.attributes.push_back({
						.attribute = name,
						.at = reader.attributeNumber(attribute, "Attribute", "at"),
						.pointsPerLevel = reader.attributeNumber(attribute, "Attribute", "pointsPerLevel"),
					});
				}
				for (const pugi::xml_node trait : shift.children("Trait")) {
					attributesOnly(trait, "Trait", {"id", "points"}, source, problems);
					const std::string id = required(trait, "Trait", "id");
					if (!id.empty() && std::ranges::find(episodes.shift.traits, id, &EpisodeShiftTrait::trait) != episodes.shift.traits.end()) {
						problems.push_back(source + ": <Shift> <Trait id=\"" + id + "\"> is given twice");
					}
					episodes.shift.traits.push_back({.trait = id, .points = reader.attributeNumber(trait, "Trait", "points")});
				}
			}
			if (const pugi::xml_node relief = onlyChild(node, "Episodes", "Relief", source, problems)) {
				attributesOnly(relief, "Relief", {"ends"}, source, problems);
				childrenOnly(relief, "Relief", {"Small", "Medium", "Large"}, source, problems);
				episodes.reliefEnds = required(relief, "Relief", "ends");
				std::size_t amount = 1;
				for (const char* size : {"Small", "Medium", "Large"}) {
					if (const pugi::xml_node row = onlyChild(relief, "Relief", size, source, problems)) {
						attributesOnly(row, size, {"mood", "gameHours"}, source, problems);
						episodes.relief[amount] = {.mood = atLeastZero(row, size, "mood"), .gameHours = atLeastZero(row, size, "gameHours")};
					}
					++amount;
				}
			}
			if (const pugi::xml_node affinity = onlyChild(node, "Episodes", "Affinity", source, problems)) {
				attributesOnly(
					affinity, "Affinity", {"start", "rise", "most", "driftPerGameHour", "traitShift", "baselineMost", "tendencyAt"}, source, problems
				);
				episodes.affinity = {
					.start = atLeastZero(affinity, "Affinity", "start"),
					.rise = atLeastZero(affinity, "Affinity", "rise"),
					.most = atLeastZero(affinity, "Affinity", "most"),
					.driftPerGameHour = atLeastZero(affinity, "Affinity", "driftPerGameHour"),
					.traitShift = atLeastZero(affinity, "Affinity", "traitShift"),
					.baselineMost = atLeastZero(affinity, "Affinity", "baselineMost"),
					.tendencyAt = atLeastZero(affinity, "Affinity", "tendencyAt"),
				};
				// A baseline lies between where every affinity starts and the cap on the whole.
				if (episodes.affinity.baselineMost < episodes.affinity.start) {
					reader.refuseAttribute("<Affinity>", affinity, "baselineMost", "at least start");
				}
				if (episodes.affinity.most < episodes.affinity.baselineMost) {
					reader.refuseAttribute("<Affinity>", affinity, "most", "at least baselineMost");
				} else if (episodes.affinity.tendencyAt <= episodes.affinity.baselineMost) {
					// A tendency is learned: no baseline alone is one, and an affinity can rise past where one begins.
					reader.refuseAttribute("<Affinity>", affinity, "tendencyAt", "above baselineMost");
				} else if (episodes.affinity.most <= episodes.affinity.tendencyAt) {
					reader.refuseAttribute("<Affinity>", affinity, "most", "above tendencyAt");
				}
			}
			if (const pugi::xml_node refusal = onlyChild(node, "Episodes", "Refusal", source, problems)) {
				attributesOnly(refusal, "Refusal", {"text"}, source, problems);
				episodes.refusalText = refusal.attribute("text").as_string();
				if (episodes.refusalText.empty()) {
					reader.refuseAttribute("<Refusal>", refusal, "text", "what the player is told");
				}
			}
			return episodes;
		}

	} // namespace

	MoodConfig& MoodConfig::Get() {
		static MoodConfig instance;
		return instance;
	}

	bool MoodConfig::loadFromFile(const std::filesystem::path& configRoot, const std::filesystem::path& file) {
		clear();

		const std::string	 source = file.generic_string();
		pugi::xml_document	 document;
		const pugi::xml_node root = readRootElement(document, configRoot / file, "Mood", source, problemList);
		if (!root) {
			return false;
		}

		ConfigReader reader(source);

		std::vector<std::string> elementProblems;
		for (const pugi::xml_node node : root.children()) {
			if (node.type() != pugi::node_element) {
				continue;
			}
			const std::string_view element = node.name();
			if (element != "Easing" && element != "NeedPenalty" && element != "Bands" && element != "Episodes") {
				elementProblems.push_back(source + ": unknown element <" + std::string(element) + ">");
			}
		}
		if (const pugi::xml_node episodes = onlyChild(root, "Mood", "Episodes", source, elementProblems)) {
			episodeTuning = readEpisodes(episodes, reader, source, elementProblems);
		}

		easingPointsPerGameHour = reader.attributeNumber(root.child("Easing"), "Easing", "pointsPerGameHour");

		const pugi::xml_node penaltyNode = root.child("NeedPenalty");
		penaltyCurve = {
			.comfortable = reader.attributeNumber(penaltyNode, "NeedPenalty", "comfortable"),
			.warning = reader.attributeNumber(penaltyNode, "NeedPenalty", "warning"),
			.penaltyAtWarning = reader.attributeNumber(penaltyNode, "NeedPenalty", "penaltyAtWarning"),
		};

		const pugi::xml_node bandsNode = root.child("Bands");
		attributesOnly(bandsNode, "Bands", {"quietGameHours", "edgeHold"}, source, elementProblems);
		bandQuiet = reader.attributeNumber(bandsNode, "Bands", "quietGameHours");
		if (bandQuiet < 0.0F) {
			reader.refuseAttribute("<Bands>", bandsNode, "quietGameHours", "0 or more");
		}
		edgeHold = reader.attributeNumber(bandsNode, "Bands", "edgeHold");
		if (edgeHold < 0.0F) {
			reader.refuseAttribute("<Bands>", bandsNode, "edgeHold", "0 or more");
		}
		for (const pugi::xml_node bandNode : bandsNode.children("Band")) {
			attributesOnly(bandNode, "Band", {"name", "from", "toast"}, source, elementProblems);
			MoodBand band{.name = bandNode.attribute("name").as_string(), .from = reader.attributeNumber(bandNode, "Band", "from")};
			if (const pugi::xml_attribute toast = bandNode.attribute("toast")) {
				const auto level = std::ranges::find(kToastLevelNames, std::string_view(toast.value()));
				if (level == kToastLevelNames.end()) {
					reader.refuseAttribute(ConfigReader::describe(bandNode, "Band"), bandNode, "toast", "one of none, warn, crit");
				} else {
					band.toast = static_cast<ToastLevel>(level - kToastLevelNames.begin());
				}
			}
			bandList.push_back(std::move(band));
		}
		std::stable_sort(bandList.begin(), bandList.end(), [](const MoodBand& left, const MoodBand& right) {
			return left.from > right.from;
		});

		std::vector<std::string> problems = std::move(elementProblems);
		const std::vector<std::string> numberProblems = reader.takeProblems();
		problems.insert(problems.end(), numberProblems.begin(), numberProblems.end());
		if (!problems.empty()) {
			clear();
			problemList = std::move(problems);
			LOG_ERROR(Engine, "Mood config %s has %zu problem(s)", source.c_str(), problemList.size());
			return false;
		}
		isLoaded = true;
		LOG_INFO(Engine, "Loaded mood config from %s", source.c_str());
		return true;
	}

	void MoodConfig::clear() {
		isLoaded = false;
		easingPointsPerGameHour = 0.0F;
		penaltyCurve = {};
		bandList.clear();
		bandQuiet = 0.0F;
		edgeHold = 0.0F;
		episodeTuning = {};
		problemList.clear();
	}

	std::size_t MoodConfig::bandIndexFor(float mood) const {
		// ConfigValidator::validateMood rejects a config with no bands, so the last index always names one.
		assert(!bandList.empty() && "bandIndexFor on a mood config that isn't loaded");
		for (std::size_t index = 0; index < bandList.size(); ++index) {
			if (mood >= bandList[index].from) {
				return index;
			}
		}
		return bandList.size() - 1;
	}

	std::size_t MoodConfig::heldBandIndex(float mood, std::size_t held) const {
		// Bands run from the highest mood down, so a higher mood is a lower index.
		const std::size_t best = bandIndexFor(mood + edgeHold);
		const std::size_t worst = bandIndexFor(mood - edgeHold);
		return held >= best && held <= worst ? held : bandIndexFor(mood);
	}

} // namespace assets
