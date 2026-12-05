#include "QueryTerms.h"

#include "ConditionVocabulary.h"
#include "QueryAccess.h"
#include "SymbolBindings.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

namespace conditions {

	namespace {

		void record(std::vector<std::string>& errors, std::optional<std::string> refused) {
			if (refused.has_value()) {
				errors.push_back(std::move(*refused));
			}
		}

		/// The facts as terms on `target`. One the conditions files declare keeps their declaration, so a mod's term of that
		/// name is never replaced; an answered fact declared with other types than a Number of one target is refused.
		void provideFactTerms(ConditionVocabulary& vocabulary, std::span<const FactTerm> facts, std::vector<std::string>& errors) {
			assets::ConditionConfig declared;
			for (const FactTerm& fact : facts) {
				if (!vocabulary.findTerm(fact.name).has_value()) {
					declared.terms.push_back({
						.name = std::string(fact.name),
						.result = ValueType::Number,
						.parameters = {{.type = ValueType::Target}},
						.source = "the query facts",
					});
				}
			}
			const std::vector<std::string> refused = vocabulary.declare(declared);
			errors.insert(errors.end(), refused.begin(), refused.end());
			for (const FactTerm& fact : facts) {
				if (!fact.answered) {
					continue;
				}
				const uint16_t index = fact.fact;
				record(errors, vocabulary.provide(fact.name, ValueType::Number, {ValueType::Target}, [index](const TermCall& call) {
					QueryAccess*				queries = call.context.queries;
					const std::optional<double> value = queries != nullptr ? queries->targetFact(index, call.context) : std::nullopt;
					return value.has_value() ? TermValue::fromNumber(*value) : TermValue::unknown();
				}));
			}
		}

		/// count_of(query), the query by its full id.
		void provideCountOf(ConditionVocabulary& vocabulary, std::span<const std::string> queryIds, std::vector<std::string>& errors) {
			record(errors, vocabulary.addOwnedSymbols(assets::kQuerySymbols, queryIds));
			auto bindings = std::make_shared<SymbolBindings<uint32_t>>();
			for (const DeclaredSymbol& symbol : vocabulary.namedSymbols(assets::kQuerySymbols)) {
				const auto found = std::ranges::find(queryIds, symbol.name);
				if (found != queryIds.end()) {
					bindings->bind(symbol.id, static_cast<uint32_t>(found - queryIds.begin()));
				}
			}
			record(errors, vocabulary.provide("count_of", ValueType::Number, {ValueType::Symbol}, [bindings](const TermCall& call) {
				const uint32_t*				  query = bindings->find(call.arguments[0].symbol());
				QueryAccess*				  queries = call.context.queries;
				const std::optional<uint32_t> counted = query != nullptr && queries != nullptr ? queries->count(*query, call.context) : std::nullopt;
				return counted.has_value() ? TermValue::fromNumber(*counted) : TermValue::unknown();
			}));
		}

	} // namespace

	void provideQueryTerms(
		ConditionVocabulary& vocabulary, std::span<const std::string> queryIds, std::span<const FactTerm> facts, std::vector<std::string>& errors
	) {
		provideFactTerms(vocabulary, facts, errors);
		provideCountOf(vocabulary, queryIds, errors);
	}

} // namespace conditions
