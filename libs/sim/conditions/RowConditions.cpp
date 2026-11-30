#include "RowConditions.h"

#include "ConditionVocabulary.h"

#include <queries/Facts.h>

#include <cassert>
#include <string_view>
#include <utility>

namespace conditions {

	namespace {

		[[nodiscard]] std::string_view shortOf(std::string_view id) {
			const std::size_t slash = id.rfind('/');
			return slash == std::string_view::npos ? id : id.substr(slash + 1);
		}

		[[nodiscard]] std::string rowLabel(std::size_t index, std::string_view element) {
			return "row " + std::to_string(index + 1) + " <" + std::string(element) + ">";
		}

		[[nodiscard]] std::string needLabel(const assets::EntryLibrary& library, assets::NeedId need) {
			return "<need id=\"" + library.needIds[need.index] + "\">";
		}

		[[nodiscard]] const char* elementOf(assets::FactRowKind kind) {
			switch (kind) {
				case assets::FactRowKind::Weigh:
					return "weigh";
				case assets::FactRowKind::Exclude:
					return "exclude";
				case assets::FactRowKind::Prefer:
					break;
			}
			return "prefer";
		}

	} // namespace

	bool RowConditions::holds(uint32_t condition, const ConditionContext& context) const {
		assert(vocabulary != nullptr && condition < compiled.size() && "a condition these row conditions compiled");
		return vocabulary->evaluate(compiled[condition], context) == Truth::True;
	}

	RowConditionsLoad compileRowConditions(const assets::EntryLibrary& library, const ConditionVocabulary& vocabulary) {
		RowConditionsLoad load;
		RowConditions&	  conditions = load.conditions;
		conditions.vocabulary = &vocabulary;
		const auto compile = [&](const std::string& when, const auto& where) -> std::optional<uint32_t> {
			if (when.empty()) {
				return std::nullopt;
			}
			ParseResult parsed = vocabulary.parse(when);
			if (!parsed.ok()) {
				load.errors.push_back(where() + ": " + parsed.error->describe());
				return std::nullopt;
			}
			conditions.compiled.push_back(std::move(parsed.condition));
			return static_cast<uint32_t>(conditions.compiled.size() - 1);
		};
		const auto satisfiedBy = [&](const std::vector<assets::SatisfiedBy>& written, const std::string& need) {
			RowConditions::Rows rows;
			for (std::size_t row = 0; row < written.size(); ++row) {
				rows.push_back(compile(written[row].when, [&] { return need + " " + rowLabel(row, "satisfiedBy"); }));
			}
			return rows;
		};

		for (const assets::QueryEntry& query : library.queries) {
			RowConditions::Rows rows;
			for (std::size_t row = 0; row < query.rows.size(); ++row) {
				rows.push_back(compile(query.rows[row].when, [&] {
					return query.file + ": <query id=\"" + std::string(shortOf(query.id)) + "\"> " +
						   rowLabel(queries::writtenPositionOfFactRow(query, row), elementOf(query.rows[row].kind));
				}));
			}
			conditions.queryRows.push_back(std::move(rows));
		}

		for (const assets::BehaviorEntry& behavior : library.behaviors) {
			RowConditions::Rows rows;
			for (std::size_t row = 0; row < behavior.idle.size(); ++row) {
				rows.push_back(compile(behavior.idle[row].when, [&] {
					return behavior.file + ": <behavior id=\"" + std::string(shortOf(behavior.id)) + "\"> " + rowLabel(row, "idle");
				}));
			}
			conditions.idleRows.push_back(std::move(rows));
		}

		// A behavior's need is parsed once, so its fault is one error however many creatures include the behavior; a
		// creature's need a behavior brings has that need's rows.
		std::vector<RowConditions::Rows> behaviorNeeds;
		for (const assets::NeedEntry& need : library.needs) {
			behaviorNeeds.push_back(satisfiedBy(need.satisfiedBy, need.file + ": " + needLabel(library, need.id)));
		}
		for (const assets::CreatureEntry& creature : library.creatures) {
			std::vector<RowConditions::Rows> needs;
			for (const assets::CreatureNeed& need : creature.needs) {
				std::optional<std::size_t> brought;
				for (std::size_t index = 0; index < library.needs.size() && need.behavior.valid(); ++index) {
					if (library.needs[index].id == need.id && library.needs[index].behavior == need.behavior) {
						brought = index;
					}
				}
				needs.push_back(
					brought.has_value()
						? behaviorNeeds[*brought]
						: satisfiedBy(
							  need.satisfiedBy,
							  "[creatures] " + creature.name + "/" + creature.name + ".xml: <creature> " + needLabel(library, need.id)
						  )
				);
			}
			conditions.satisfiedByRows.push_back(std::move(needs));
		}
		return load;
	}

} // namespace conditions
