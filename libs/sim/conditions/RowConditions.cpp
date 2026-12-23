#include "RowConditions.h"

#include "ConditionVocabulary.h"

#include <algorithm>
#include <cassert>
#include <string_view>
#include <utility>
#include <variant>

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

		/// Whether the trees under `firstNode` and `secondNode` are written alike: the same nodes with the same values, in
		/// the same order. A term's count limit is left out, since it follows the comparison the term stands in.
		[[nodiscard]] bool sameTree(const Condition& first, uint16_t firstNode, const Condition& second, uint16_t secondNode) {
			const ConditionNode& one = first.nodes[firstNode];
			const ConditionNode& other = second.nodes[secondNode];
			if (one.kind != other.kind) {
				return false;
			}
			const auto sameChildren = [&] {
				if (one.childCount != other.childCount) {
					return false;
				}
				for (uint16_t child = 0; child < one.childCount; ++child) {
					if (!sameTree(first, first.children[one.firstChild + child], second, second.children[other.firstChild + child])) {
						return false;
					}
				}
				return true;
			};
			switch (one.kind) {
				case NodeKind::And:
				case NodeKind::Or:
					return sameChildren();
				case NodeKind::Not:
					return sameTree(first, one.left, second, other.left);
				case NodeKind::Compare:
					return one.comparison == other.comparison && sameTree(first, one.left, second, other.left) &&
						   sameTree(first, one.right, second, other.right);
				case NodeKind::Is:
					return one.symbol == other.symbol && sameTree(first, one.left, second, other.left);
				case NodeKind::Term:
					return one.term == other.term && sameChildren();
				case NodeKind::NumberLiteral:
					return one.number == other.number;
				case NodeKind::SymbolLiteral:
					return one.symbol == other.symbol;
				case NodeKind::Self:
				case NodeKind::BoundTarget:
					break;
			}
			return true;
		}

		[[nodiscard]] Comparison complementOf(Comparison comparison) {
			switch (comparison) {
				case Comparison::Less:
					return Comparison::GreaterOrEqual;
				case Comparison::LessOrEqual:
					return Comparison::Greater;
				case Comparison::Greater:
					return Comparison::LessOrEqual;
				case Comparison::GreaterOrEqual:
					return Comparison::Less;
				case Comparison::Equal:
					return Comparison::NotEqual;
				case Comparison::NotEqual:
					break;
			}
			return Comparison::Equal;
		}

		[[nodiscard]] bool isNotOf(const Condition& negation, const Condition& negated) {
			const ConditionNode& root = negation.nodes[negation.root()];
			return root.kind == NodeKind::Not && sameTree(negation, root.left, negated, negated.root());
		}

		template <typename Row>
		[[nodiscard]] bool conditionsWhereWritten(const std::vector<std::optional<uint32_t>>& compiled, const std::vector<Row>& written) {
			if (compiled.size() != written.size()) {
				return false;
			}
			for (std::size_t row = 0; row < written.size(); ++row) {
				if (compiled[row].has_value() == written[row].when.empty()) {
					return false;
				}
			}
			return true;
		}

	} // namespace

	bool exactNegations(const Condition& first, const Condition& second) {
		if (isNotOf(first, second) || isNotOf(second, first)) {
			return true;
		}
		const ConditionNode& one = first.nodes[first.root()];
		const ConditionNode& other = second.nodes[second.root()];
		return one.kind == NodeKind::Compare && other.kind == NodeKind::Compare && other.comparison == complementOf(one.comparison) &&
			   sameTree(first, one.left, second, other.left) && sameTree(first, one.right, second, other.right);
	}

	bool RowConditions::holds(uint32_t condition, const ConditionContext& context) const {
		return truthOf(condition, context) == Truth::True;
	}

	Truth RowConditions::truthOf(uint32_t condition, const ConditionContext& context) const {
		assert(vocabulary != nullptr && condition < compiled.size() && "a condition these row conditions compiled");
		return vocabulary->evaluate(compiled[condition], context);
	}

	std::optional<double> RowConditions::number(uint32_t per, const ConditionContext& context) const {
		assert(vocabulary != nullptr && per < compiled.size() && "a per term these row conditions compiled");
		const TermValue value = vocabulary->evaluateNumber(compiled[per], context);
		return value.known() ? std::optional<double>(value.number()) : std::nullopt;
	}

	bool RowConditions::compiledFrom(const assets::EntryLibrary& library) const {
		if (queryRows.size() != library.queries.size() || idleRows.size() != library.behaviors.size() ||
			changeClothesRows.size() != library.behaviors.size() ||
			satisfiedByRows.size() != library.creatures.size() || rateRows.size() != library.creatures.size()) {
			return false;
		}
		for (std::size_t query = 0; query < library.queries.size(); ++query) {
			const std::vector<assets::FactRow>& rows = library.queries[query].rows;
			const auto conditional = std::ranges::count_if(rows, [](const assets::FactRow& row) { return !row.when.empty(); });
			if (!conditionsWhereWritten(queryRows[query], rows) || static_cast<std::size_t>(conditional) > kMaxConditionalQueryRows) {
				return false;
			}
		}
		if (chainStepRows.size() != library.chains.size()) {
			return false;
		}
		for (std::size_t chain = 0; chain < library.chains.size(); ++chain) {
			const std::vector<assets::ChainStep>& steps = library.chains[chain].steps;
			if (chainStepRows[chain].size() != steps.size()) {
				return false;
			}
			for (std::size_t step = 0; step < steps.size(); ++step) {
				const auto* doStep = std::get_if<assets::DoStep>(&steps[step].step);
				if (chainStepRows[chain][step].has_value() != (doStep != nullptr && !doStep->when.empty())) {
					return false;
				}
			}
		}
		if (lowMoodWeightRows.size() != library.behaviors.size() || lowMoodPerTerms.size() != library.behaviors.size() ||
			lowMoodRequirementRows.size() != library.behaviors.size() || lowMoodEndRows.size() != library.behaviors.size()) {
			return false;
		}
		const auto everyRow = [](const Rows& rows, std::size_t count) {
			return rows.size() == count && std::ranges::all_of(rows, [](const std::optional<uint32_t>& row) { return row.has_value(); });
		};
		for (std::size_t behavior = 0; behavior < library.behaviors.size(); ++behavior) {
			const assets::BehaviorEntry& entry = library.behaviors[behavior];
			const bool changesWhen = entry.changeClothes && !entry.changeClothes->when.empty();
			if (!conditionsWhereWritten(idleRows[behavior], entry.idle) || changeClothesRows[behavior].has_value() != changesWhen) {
				return false;
			}
			const std::vector<assets::WeightRow> noWeights;
			const std::vector<std::string>		 noRequirements;
			const std::vector<assets::WeightRow>& weights = entry.lowMood ? entry.lowMood->weights : noWeights;
			const std::vector<std::string>&		  requirements = entry.lowMood ? entry.lowMood->requirements : noRequirements;
			const std::vector<std::string>&		  ends = entry.lowMood ? entry.lowMood->endsWhen : noRequirements;
			if (!conditionsWhereWritten(lowMoodWeightRows[behavior], weights) || lowMoodPerTerms[behavior].size() != weights.size() ||
				!everyRow(lowMoodRequirementRows[behavior], requirements.size()) || !everyRow(lowMoodEndRows[behavior], ends.size())) {
				return false;
			}
			for (std::size_t row = 0; row < weights.size(); ++row) {
				if (lowMoodPerTerms[behavior][row].has_value() == weights[row].per.empty()) {
					return false;
				}
			}
		}
		for (std::size_t creature = 0; creature < library.creatures.size(); ++creature) {
			const std::vector<assets::CreatureNeed>& needs = library.creatures[creature].needs;
			if (satisfiedByRows[creature].size() != needs.size() || rateRows[creature].size() != needs.size()) {
				return false;
			}
			for (std::size_t need = 0; need < needs.size(); ++need) {
				if (!conditionsWhereWritten(satisfiedByRows[creature][need], needs[need].satisfiedBy) ||
					!everyRow(rateRows[creature][need], needs[need].move.rates.size())) {
					return false;
				}
			}
		}
		return true;
	}

	RowConditionsLoad compileRowConditions(const assets::EntryLibrary& library, const ConditionVocabulary& vocabulary) {
		RowConditionsLoad load;
		RowConditions&	  conditions = load.conditions;
		conditions.vocabulary = &vocabulary;
		// Only a <lowMood>'s rows are asked with the query engine, so count_of or a fact anywhere else could only read
		// Unknown; in a <lowMood>'s rows a fact is of the candidate the behavior drew, so it takes `target`.
		const auto checkQueryTerms = [&](uint32_t compiled, const std::string& label, bool lowMoodRow) {
			const Condition& condition = conditions.compiled[compiled];
			if (!lowMoodRow) {
				if (const std::optional<std::string> name = vocabulary.queryTermIn(condition)) {
					load.errors.push_back(label + " reads " + *name + ", which only a <lowMood> row is asked with");
				}
				return;
			}
			for (const ConditionNode& node : condition.nodes) {
				const bool ofTarget = node.childCount == 1 && condition.nodes[condition.children[node.firstChild]].kind == NodeKind::BoundTarget;
				if (node.kind == NodeKind::Term && vocabulary.queryUse(node.term) == QueryUse::TargetFact && !ofTarget) {
					const std::string& name = vocabulary.signature(node.term).name;
					load.errors.push_back(
						label + " reads the fact " + name + " of something other than target; a fact is of the candidate the <target> drew, as " +
						name + "(target)"
					);
					return;
				}
			}
		};
		const auto compile = [&](const std::string& when, const auto& where, bool lowMoodRow) -> std::optional<uint32_t> {
			if (when.empty()) {
				return std::nullopt;
			}
			ParseResult parsed = vocabulary.parse(when);
			if (!parsed.ok()) {
				load.errors.push_back(where() + ": " + parsed.error->describe());
				return std::nullopt;
			}
			conditions.compiled.push_back(std::move(parsed.condition));
			const auto index = static_cast<uint32_t>(conditions.compiled.size() - 1);
			checkQueryTerms(index, where(), lowMoodRow);
			return index;
		};
		// Rows that each add an option are never alternatives: a pair written as each other's else is named.
		const auto warnOfNegations = [&](const RowConditions::Rows& rows, const std::string& entry, std::string_view element) {
			for (std::size_t first = 0; first < rows.size(); ++first) {
				for (std::size_t second = first + 1; second < rows.size(); ++second) {
					if (!rows[first].has_value() || !rows[second].has_value()) {
						continue;
					}
					const Condition& one = conditions.compiled[*rows[first]];
					const Condition& other = conditions.compiled[*rows[second]];
					if (exactNegations(one, other)) {
						load.warnings.push_back(
							entry + " " + rowLabel(first, element) + " and " + rowLabel(second, element) +
							" have conditions that are exact negations of each other ('" + one.text + "' and '" + other.text +
							"'); each row is its own option, never the else of another; when what they ask is Unknown, neither applies"
						);
					}
				}
			}
		};
		const auto satisfiedBy = [&](const std::vector<assets::SatisfiedBy>& written, const std::string& need) {
			RowConditions::Rows rows;
			for (std::size_t row = 0; row < written.size(); ++row) {
				rows.push_back(compile(written[row].when, [&] { return need + " " + rowLabel(row, "satisfiedBy"); }, false));
			}
			warnOfNegations(rows, need, "satisfiedBy");
			return rows;
		};
		// A low-mood row is asked against the behavior's drawn target, so one naming `target` in a behavior that draws
		// none could only read Unknown.
		const auto compileLowMood = [&](const assets::BehaviorEntry& behavior, const std::string& entry) {
			RowConditions::Rows weights;
			RowConditions::Rows perTerms;
			RowConditions::Rows requirements;
			RowConditions::Rows ends;
			if (behavior.lowMood) {
				const assets::LowMoodEntry& lowMood = *behavior.lowMood;
				const std::string			where = entry + " <lowMood>";
				const auto					namesTarget = [&](std::optional<uint32_t> compiled) {
					 return compiled.has_value() && std::ranges::any_of(conditions.compiled[*compiled].nodes, [](const ConditionNode& node) {
								return node.kind == NodeKind::BoundTarget;
							});
				};
				const auto bindsTarget = [&](std::optional<uint32_t> compiled, const std::string& row) {
					if (!lowMood.target.has_value() && namesTarget(compiled)) {
						load.errors.push_back(row + " names target, and the behavior has no <target> to draw one");
					}
				};
				for (std::size_t row = 0; row < lowMood.weights.size(); ++row) {
					const assets::WeightRow& weight = lowMood.weights[row];
					const std::string		 label = where + " " + rowLabel(row, "weight");
					const std::optional<uint32_t> compiled = compile(weight.when, [&] { return label; }, true);
					bindsTarget(compiled, label);
					weights.push_back(compiled);
					std::optional<uint32_t> term;
					if (!weight.per.empty()) {
						ParseResult parsed = vocabulary.parseNumberTerm(weight.per);
						if (parsed.ok()) {
							conditions.compiled.push_back(std::move(parsed.condition));
							term = static_cast<uint32_t>(conditions.compiled.size() - 1);
							checkQueryTerms(*term, label + " per", true);
							bindsTarget(term, label);
						} else {
							load.errors.push_back(label + " per: " + parsed.error->describe());
						}
					}
					perTerms.push_back(term);
				}
				for (std::size_t row = 0; row < lowMood.requirements.size(); ++row) {
					const std::string			  label = where + " " + rowLabel(row, "requires");
					const std::optional<uint32_t> compiled = compile(lowMood.requirements[row], [&] { return label; }, true);
					bindsTarget(compiled, label);
					requirements.push_back(compiled);
				}
				// An end is asked of the colonist alone at each of his decisions; the target was drawn for the roll.
				for (std::size_t row = 0; row < lowMood.endsWhen.size(); ++row) {
					const std::string			  label = where + " " + rowLabel(row, "ends when");
					const std::optional<uint32_t> compiled = compile(lowMood.endsWhen[row], [&] { return label; }, true);
					if (namesTarget(compiled)) {
						load.errors.push_back(label + " names target, which an end is not asked with");
					}
					ends.push_back(compiled);
				}
			}
			conditions.lowMoodWeightRows.push_back(std::move(weights));
			conditions.lowMoodPerTerms.push_back(std::move(perTerms));
			conditions.lowMoodRequirementRows.push_back(std::move(requirements));
			conditions.lowMoodEndRows.push_back(std::move(ends));
		};

		for (const assets::QueryEntry& query : library.queries) {
			const std::string	entry = query.file + ": <query id=\"" + std::string(shortOf(query.id)) + "\">";
			RowConditions::Rows rows;
			for (const assets::FactRow& row : query.rows) {
				rows.push_back(compile(row.when, [&] { return entry + " " + rowLabel(row.row, elementOf(row.kind)); }, false));
			}
			const auto conditional =
				static_cast<std::size_t>(std::ranges::count_if(query.rows, [](const assets::FactRow& row) { return !row.when.empty(); }));
			if (conditional > kMaxConditionalQueryRows) {
				load.errors.push_back(
					entry + " has " + std::to_string(conditional) + " rows with a condition; a query takes at most " +
					std::to_string(kMaxConditionalQueryRows)
				);
			}
			conditions.queryRows.push_back(std::move(rows));
		}

		// A step's condition is asked of the creature alone as the step is reached.
		for (const assets::ChainEntry& chain : library.chains) {
			const std::string	entry = chain.file + ": <chain id=\"" + std::string(shortOf(chain.id)) + "\">";
			RowConditions::Rows rows;
			for (std::size_t step = 0; step < chain.steps.size(); ++step) {
				const auto* doStep = std::get_if<assets::DoStep>(&chain.steps[step].step);
				const std::string label = entry + " step " + std::to_string(step + 1) + " <do> when";
				const std::optional<uint32_t> compiled = doStep != nullptr ? compile(doStep->when, [&] { return label; }, false) : std::nullopt;
				if (compiled.has_value() && std::ranges::any_of(conditions.compiled[*compiled].nodes, [](const ConditionNode& node) {
						return node.kind == NodeKind::BoundTarget;
					})) {
					load.errors.push_back(label + " names target, which a step's condition is not asked with");
				}
				rows.push_back(compiled);
			}
			conditions.chainStepRows.push_back(std::move(rows));
		}

		for (const assets::BehaviorEntry& behavior : library.behaviors) {
			const std::string	entry = behavior.file + ": <behavior id=\"" + std::string(shortOf(behavior.id)) + "\">";
			RowConditions::Rows rows;
			for (std::size_t row = 0; row < behavior.idle.size(); ++row) {
				rows.push_back(compile(behavior.idle[row].when, [&] { return entry + " " + rowLabel(row, "idle"); }, false));
			}
			warnOfNegations(rows, entry, "idle");
			conditions.idleRows.push_back(std::move(rows));
			conditions.changeClothesRows.push_back(
				behavior.changeClothes ? compile(behavior.changeClothes->when, [&] { return entry + " <changeClothes> when"; }, false) : std::nullopt
			);
			compileLowMood(behavior, entry);
		}

		const auto rates = [&](const assets::NeedMove& move, const std::string& need) {
			RowConditions::Rows rows;
			for (std::size_t row = 0; row < move.rates.size(); ++row) {
				rows.push_back(compile(move.rates[row].when, [&] { return need + " <drains> " + rowLabel(row, "rate"); }, false));
			}
			return rows;
		};
		const auto sameRates = [](const assets::NeedMove& one, const assets::NeedMove& other) {
			return std::ranges::equal(one.rates, other.rates, [](const assets::RateRow& first, const assets::RateRow& second) {
				return first.when == second.when && first.multiply == second.multiply;
			});
		};

		// A behavior's need is parsed once, so its fault is one error however many creatures include the behavior; a
		// creature's need a behavior brings has that need's rows, and its rate rows unless the creature's own <drains>
		// replaces them.
		std::vector<RowConditions::Rows> behaviorNeeds;
		std::vector<RowConditions::Rows> behaviorRates;
		for (const assets::NeedEntry& need : library.needs) {
			behaviorNeeds.push_back(satisfiedBy(need.satisfiedBy, need.file + ": " + needLabel(library, need.id)));
			behaviorRates.push_back(rates(need.move, need.file + ": " + needLabel(library, need.id)));
		}
		for (const assets::CreatureEntry& creature : library.creatures) {
			std::vector<RowConditions::Rows> needs;
			std::vector<RowConditions::Rows> needRates;
			for (const assets::CreatureNeed& need : creature.needs) {
				const auto brought =
					need.behavior.valid()
						? std::ranges::find_if(
							  library.needs,
							  [&](const assets::NeedEntry& entry) { return entry.id == need.id && entry.behavior == need.behavior; }
						  )
						: library.needs.end();
				needs.push_back(
					brought != library.needs.end()
						? behaviorNeeds[static_cast<std::size_t>(brought - library.needs.begin())]
						: satisfiedBy(need.satisfiedBy, creature.file + ": <creature> " + needLabel(library, need.id))
				);
				const bool keepsBehaviorRates = brought != library.needs.end() && sameRates(brought->move, need.move);
				needRates.push_back(
					keepsBehaviorRates ? behaviorRates[static_cast<std::size_t>(brought - library.needs.begin())]
									   : rates(need.move, creature.file + ": <creature> " + needLabel(library, need.id))
				);
			}
			conditions.satisfiedByRows.push_back(std::move(needs));
			conditions.rateRows.push_back(std::move(needRates));
		}
		return load;
	}

} // namespace conditions
