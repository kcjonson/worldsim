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

		std::optional<conditions::Condition>
		parsed(conditions::ParseResult result, const std::string& where, std::vector<std::string>& errors) {
			if (!result.ok()) {
				errors.push_back(where + ": " + result.error->describe());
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
				condition.when = parsed(vocabulary.parse(when.value()), where + " 'when'", errors);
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
				assets::onlyAttributes(amount, {"effect", "amount"}, what + " <" + amount.name() + ">", source, errors);
				if (condition.amount.has_value() || !condition.when.has_value() || condition.asks != ConditionAsks::Nothing) {
					errors.push_back(where + ": one amount at most, on a condition with a 'when' and no 'asks'");
				}
				std::optional<conditions::Condition> number =
					parsed(vocabulary.parseNumberTerm(amount.attribute("amount").as_string()), where + " 'amount'", errors);
				ConditionAmount read{.effect = amount.attribute("effect").as_string(), .amount = {}, .atMost = element == "atMost"};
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

		/// Two conditions that ask the same of one effect count once, as the stricter.
		void addAmount(std::vector<AmountNow>& amounts, const AmountNow& added) {
			for (AmountNow& known : amounts) {
				if (known.effect == added.effect && known.atMost == added.atMost) {
					known.amount = added.atMost ? std::min(known.amount, added.amount) : std::max(known.amount, added.amount);
					return;
				}
			}
			amounts.push_back(added);
		}

	} // namespace

	const ClothingCondition* ClothingConditions::find(std::string_view id) const {
		const auto found = std::ranges::find(all, id, &ClothingCondition::id);
		return found == all.end() ? nullptr : &*found;
	}

	ClothingConditionsLoad loadClothingConditions(const std::filesystem::path& folder, const conditions::ConditionVocabulary& vocabulary) {
		ClothingConditionsLoad	  load;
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
				if (load.conditions.find(condition->id) != nullptr) {
					load.errors.push_back(source + ": <condition id=\"" + condition->id + "\"> is defined twice");
					continue;
				}
				load.conditions.all.push_back(std::move(*condition));
			}
		}
		return load;
	}

	Moment readMoment(
		const ClothingConditions&			   definitions,
		const conditions::ConditionVocabulary& vocabulary,
		const ecs::World&					   world,
		ecs::EntityID						   colonist,
		std::span<const assets::WorkRow>	   rows
	) {
		Moment							   moment;
		const conditions::ConditionContext context{.world = world, .colonist = colonist};
		for (const ClothingCondition& definition : definitions.all) {
			const bool holds = !definition.when.has_value() || vocabulary.evaluate(*definition.when, context) == conditions::Truth::True;
			moment.holds.push_back(holds);
			if (!holds || !definition.amount.has_value()) {
				continue;
			}
			const conditions::TermValue amount = vocabulary.evaluateNumber(definition.amount->amount, context);
			if (amount.known()) {
				addAmount(
					moment.amounts,
					{.effect = definition.amount->effect, .amount = static_cast<float>(amount.number()), .atMost = definition.amount->atMost}
				);
			}
		}
		if (const auto* task = world.getComponent<ecs::Task>(colonist); task != nullptr && task->chain.active()) {
			for (assets::EntryHandle<assets::WorkRow> row = task->chain.row; row.valid(); row = rows[row.index].parent) {
				moment.work.push_back(rows[row.index].id);
			}
		}
		if (const auto* time = world.tryGetSystem<ecs::TimeSystem>()) {
			moment.hour = time->secondsSinceMidnight() / ecs::kSimulationSecondsPerGameHour;
		}
		return moment;
	}

} // namespace outfits
