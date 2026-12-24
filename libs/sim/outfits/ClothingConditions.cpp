#include "ClothingConditions.h"

#include <ecs/World.h>
#include <ecs/components/Task.h>
#include <ecs/systems/TimeSystem.h>

#include <assets/ConfigFiles.h>
#include <assets/ConfigXml.h>

#include <pugixml.hpp>

#include <algorithm>
#include <cstddef>
#include <utility>

namespace outfits {

	namespace {

		std::optional<conditions::Condition> parsed(
			conditions::ParseResult					result,
			const conditions::ConditionVocabulary&	vocabulary,
			const std::string&						where,
			std::vector<std::string>&				errors
		) {
			if (!result.ok()) {
				errors.push_back(where + ": " + result.error->describe());
				return std::nullopt;
			}
			if (const std::optional<std::string> name = vocabulary.queryTermIn(result.condition)) {
				errors.push_back(where + " reads " + *name + ", which nobody asks about clothes with");
				return std::nullopt;
			}
			return std::move(result.condition);
		}

		std::optional<ClothingCondition> readCondition(
			pugi::xml_node node, const conditions::ConditionVocabulary& vocabulary, const std::string& source, std::vector<std::string>& errors
		) {
			const size_t	  errorsBefore = errors.size();
			ClothingCondition condition{
				.id = node.attribute("id").as_string(),
				.label = node.attribute("label").as_string(),
				.group = node.attribute("group").as_string(),
				.when = std::nullopt,
				.asks = ConditionAsks::Nothing,
				.amount = std::nullopt
			};
			const std::string what = "<condition id=\"" + condition.id + "\">";
			const std::string where = source + ": " + what;
			assets::onlyAttributes(node, {"id", "label", "group", "when", "asks"}, what, source, errors);
			assets::onlyChildren(node, {"atLeast", "atMost"}, what, source, errors);
			if (condition.id.empty() || condition.label.empty() || condition.group.empty()) {
				errors.push_back(where + " needs an 'id', a 'label', and a 'group'");
			}
			if (const pugi::xml_attribute when = node.attribute("when")) {
				condition.when = parsed(vocabulary.parse(when.value()), vocabulary, where + " 'when'", errors);
			}
			if (const pugi::xml_attribute asks = node.attribute("asks")) {
				const std::string_view name = asks.value();
				if (name != "work" && name != "hours") {
					errors.push_back(where + ": 'asks' is work or hours");
				}
				condition.asks = name == "work" ? ConditionAsks::Work : ConditionAsks::Hours;
			}
			for (const pugi::xml_node amount : node.children()) {
				const std::string_view element = amount.name();
				if (element != "atLeast" && element != "atMost") {
					continue;
				}
				assets::onlyAttributes(amount, {"effect", "amount", "staysOn"}, what + " <" + amount.name() + ">", source, errors);
				if (condition.amount.has_value()) {
					errors.push_back(where + " has two amounts, and can have one");
				}
				if (node.attribute("when").empty()) {
					errors.push_back(where + " has an amount, so it needs a 'when'");
				}
				if (condition.asks != ConditionAsks::Nothing) {
					errors.push_back(where + " has an amount, so it can't have an 'asks'");
				}
				const std::string_view staysOn = amount.attribute("staysOn").as_string("false");
				if (staysOn != "true" && staysOn != "false") {
					errors.push_back(where + ": 'staysOn' is true or false, not \"" + std::string(staysOn) + "\"");
				}
				std::optional<conditions::Condition> number =
					parsed(vocabulary.parseNumberTerm(amount.attribute("amount").as_string()), vocabulary, where + " 'amount'", errors);
				ConditionAmount read{
					.effect = amount.attribute("effect").as_string(),
					.amount = {},
					.atMost = element == "atMost",
					.staysOn = staysOn == "true"
				};
				if (read.effect.empty()) {
					errors.push_back(where + " <" + amount.name() + "> needs an 'effect'");
				}
				if (number.has_value()) {
					read.amount = std::move(*number);
				}
				condition.amount = std::move(read);
			}
			return errors.size() == errorsBefore ? std::optional(std::move(condition)) : std::nullopt;
		}

	} // namespace

	const ClothingCondition* ClothingConditions::find(std::string_view id) const {
		const auto found = std::ranges::find(all, id, &ClothingCondition::id);
		return found == all.end() ? nullptr : &*found;
	}

	ClothingConditionsLoad loadClothingConditions(
		const std::filesystem::path& folder, const conditions::ConditionVocabulary& vocabulary, std::span<const std::string> garmentEffects
	) {
		ClothingConditionsLoad	  load;
		std::vector<std::string>  sources; // Of each condition in it.
		const assets::ConfigFiles found = assets::configFilesIn(folder);
		if (found.error.has_value()) {
			load.errors.push_back(*found.error);
		}
		for (const std::filesystem::path& file : found.files) {
			const std::string		   source = assets::configFileName(file, folder);
			pugi::xml_document		   document;
			const pugi::xml_node	   root = assets::readRootElement(document, file, "ClothingConditions", source, load.errors);
			assets::onlyChildren(root, {"condition"}, "<ClothingConditions>", source, load.errors);
			for (const pugi::xml_node node : root.children("condition")) {
				std::optional<ClothingCondition> condition = readCondition(node, vocabulary, source, load.errors);
				if (!condition.has_value()) {
					continue;
				}
				const std::string where = source + ": <condition id=\"" + condition->id + "\">";
				if (const ClothingCondition* first = load.conditions.find(condition->id)) {
					load.errors.push_back(where + " is defined already, in " + sources[static_cast<size_t>(first - load.conditions.all.data())]);
					continue;
				}
				if (condition->amount.has_value() && std::ranges::find(garmentEffects, condition->amount->effect) == garmentEffects.end()) {
					load.warnings.push_back(where + ": no garment has the effect \"" + condition->amount->effect + "\"");
				}
				load.conditions.all.push_back(std::move(*condition));
				sources.push_back(source);
			}
		}
		return load;
	}

	Moment readMoment(const ReadMomentArgs& args) {
		Moment							   moment;
		const conditions::ConditionContext context{.world = args.world, .colonist = args.colonist};
		for (const ClothingCondition& definition : args.definitions.all) {
			const bool holds = !definition.when.has_value() || args.vocabulary.evaluate(*definition.when, context) == conditions::Truth::True;
			moment.holds.push_back(holds);
			if (!holds || !definition.amount.has_value()) {
				continue;
			}
			const conditions::TermValue amount = args.vocabulary.evaluateNumber(definition.amount->amount, context);
			if (amount.known()) {
				moment.amounts.push_back({.definition = moment.holds.size() - 1, .amount = static_cast<float>(amount.number())});
			}
		}
		if (const auto* task = args.world.getComponent<ecs::Task>(args.colonist); task != nullptr && task->chain.active()) {
			for (assets::EntryHandle<assets::WorkRow> row = task->chain.row; row.valid(); row = args.rows[row.index].parent) {
				moment.work.push_back(args.rows[row.index].id);
			}
		}
		if (const auto* time = args.world.tryGetSystem<ecs::TimeSystem>()) {
			moment.hour = time->secondsSinceMidnight() / ecs::kSimulationSecondsPerGameHour;
		}
		return moment;
	}

} // namespace outfits
