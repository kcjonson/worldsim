#include "Facts.h"

#include <conditions/ConditionVocabulary.h>
#include <conditions/RowConditions.h>
#include <ecs/ColonyMembership.h>

#include <algorithm>
#include <utility>

namespace queries {

	namespace {

		[[nodiscard]] constexpr bool namesMatchTheLoaders() {
			for (std::size_t index = 0; index < kFactSpecs.size(); ++index) {
				if (kFactSpecs[index].name != assets::kFacts[index].name) {
					return false;
				}
			}
			return true;
		}
		static_assert(namesMatchTheLoaders(), "kFactSpecs lists assets::kFacts in the same order");

		/// A weigh or scale row on an unanswered fact gives every candidate the same 0; an exclude or prefer row
		/// would draw its line on a value the sim does not have, so the query is not walked.
		[[nodiscard]] std::string
		usedUnanswered(const assets::QueryEntry& query, uint16_t position, std::string_view element, uint16_t factIndex) {
			const std::string_view shortId = std::string_view(query.id).substr(query.id.rfind('/') + 1);
			const bool			   weighs = element == "weigh" || element == "scale";
			return query.file + ": <query id=\"" + std::string(shortId) + "\"> row " + std::to_string(position + 1) + " <" +
				   std::string(element) + "> fact \"" + std::string(kFactSpecs[factIndex].name) + "\" is answered by nothing" +
				   (weighs ? ", so it reads 0 for every candidate" : ", so the query answers that the fact is not answered");
		}

	} // namespace

	std::vector<std::string> unansweredFactUses(const assets::EntryLibrary& library) {
		std::vector<std::string> lines;
		for (const assets::QueryEntry& query : library.queries) {
			for (const assets::FactRow& row : query.rows) {
				if (!kFactSpecs[row.fact.fact].answered) {
					const char* element = row.kind == assets::FactRowKind::Weigh	 ? "weigh"
										  : row.kind == assets::FactRowKind::Exclude ? "exclude"
																					 : "prefer";
					lines.push_back(usedUnanswered(query, row.row, element, row.fact.fact));
				}
			}
			for (const assets::ScaleRow& scale : query.scales) {
				if (!kFactSpecs[scale.fact.fact].answered) {
					lines.push_back(usedUnanswered(query, scale.row, "scale", scale.fact.fact));
				}
			}
		}
		return lines;
	}

	std::vector<conditions::FactTerm> factTerms() {
		std::vector<conditions::FactTerm> terms;
		for (uint16_t index = 0; index < kFactSpecs.size(); ++index) {
			terms.push_back({.name = kFactSpecs[index].name, .fact = index, .answered = kFactSpecs[index].answered});
		}
		return terms;
	}

	namespace {

		/// The kinds of candidate a `<from>` row draws (describes::): a `<from kind>` the vocabulary maps to a capability draws
		/// things, one mapped to a mover's definition (or the colonist kind it maps to nothing) movers, and one mapped to
		/// neither nothing.
		[[nodiscard]] uint8_t kindsDrawn(const assets::FromRow& row, std::span<const assets::ConditionKindDef> kinds) {
			switch (row.source) {
				case assets::CandidateSource::Capability:
				case assets::CandidateSource::Item:
				case assets::CandidateSource::Yields:
				case assets::CandidateSource::Pile:
					return describes::kThing;
				case assets::CandidateSource::GoalMarked:
					return describes::kThing | describes::kMover;
				case assets::CandidateSource::StorageContainer:
					return describes::kStorageContainer;
				case assets::CandidateSource::PlaceHere:
				case assets::CandidateSource::PlaceAround:
				case assets::CandidateSource::PlaceSlept:
				case assets::CandidateSource::PlaceAte:
				case assets::CandidateSource::PlaceWorked:
				case assets::CandidateSource::GoalSpots:
				case assets::CandidateSource::GoalStrips:
					return describes::kPlace;
				case assets::CandidateSource::GoalDestination:
					return describes::kAny;
				case assets::CandidateSource::Kind:
					break;
			}
			const auto kind = std::ranges::find(kinds, row.kind, &assets::ConditionKindDef::name);
			if (kind == kinds.end()) {
				return 0;
			}
			if (kind->capability.has_value()) {
				return describes::kThing;
			}
			return !kind->mover.empty() || kind->name == ecs::kColonistKind ? describes::kMover : uint8_t{0};
		}

		/// "things, storage containers, and places", for the kinds `bits` names.
		[[nodiscard]] std::string kindsText(uint8_t bits) {
			static constexpr std::array<std::pair<uint8_t, std::string_view>, 4> kNames = {{
				{describes::kThing, "things"},
				{describes::kStorageContainer, "storage containers"},
				{describes::kMover, "movers"},
				{describes::kPlace, "places"},
			}};
			std::vector<std::string_view> named;
			for (const auto& [bit, name] : kNames) {
				if ((bits & bit) != 0) {
					named.push_back(name);
				}
			}
			std::string text;
			for (std::size_t index = 0; index < named.size(); ++index) {
				const bool last = index + 1 == named.size();
				text += std::string(index == 0 ? "" : (last ? (named.size() > 2 ? ", and " : " and ") : ", ")) + std::string(named[index]);
			}
			return text;
		}

	} // namespace

	std::vector<std::string> targetFactErrors(
		const assets::EntryLibrary&				  library,
		const conditions::RowConditions&		  rowConditions,
		const conditions::ConditionVocabulary&	  vocabulary,
		std::span<const assets::ConditionKindDef> kinds
	) {
		std::vector<std::string> errors;
		for (std::size_t behavior = 0; behavior < library.behaviors.size(); ++behavior) {
			const assets::BehaviorEntry& entry = library.behaviors[behavior];
			if (!entry.lowMood || !entry.lowMood->target.has_value()) {
				continue;
			}
			const assets::QueryEntry& target = library.queries[entry.lowMood->target->handle.index];
			uint8_t					  drawn = 0;
			for (const assets::FromRow& row : target.from) {
				drawn |= kindsDrawn(row, kinds);
			}
			const std::string_view shortId = std::string_view(entry.id).substr(entry.id.rfind('/') + 1);
			const std::string	   where = entry.file + ": <behavior id=\"" + std::string(shortId) + "\"> <lowMood> ";
			// Only the weight, per, and requirement rows may name target (the compile refuses it elsewhere), and a fact on
			// anything but target is the compile's error too.
			const auto check = [&](std::optional<uint32_t> compiled, const std::string& row) {
				if (!compiled.has_value()) {
					return;
				}
				const conditions::Condition& condition = rowConditions.condition(*compiled);
				for (const conditions::ConditionNode& node : condition.nodes) {
					if (node.kind != conditions::NodeKind::Term || vocabulary.queryUse(node.term) != conditions::QueryUse::TargetFact) {
						continue;
					}
					const std::string& name = vocabulary.signature(node.term).name;
					const uint16_t	   fact = factIndex(name);
					if (fact >= kFactSpecs.size() || !kFactSpecs[fact].answered) {
						continue;
					}
					const FactSpec& spec = kFactSpecs[fact];
					if (spec.readsGoal) {
						errors.push_back(where + row + " reads " + name + "(target), which reads the goal a work option serves, and an episode serves none");
					} else if ((spec.describes & drawn) == 0) {
						errors.push_back(
							where + row + " reads " + name + "(target), which describes " + kindsText(spec.describes) + ", and query \"" + target.id +
							"\" draws none of them"
						);
					}
				}
			};
			const auto rowLabel = [](std::size_t row, const char* element) {
				return "row " + std::to_string(row + 1) + " <" + element + ">";
			};
			for (std::size_t row = 0; row < entry.lowMood->weights.size(); ++row) {
				check(rowConditions.ofLowMoodWeight(behavior, row), rowLabel(row, "weight"));
				check(rowConditions.perOfLowMoodWeight(behavior, row), rowLabel(row, "weight") + " per");
			}
			for (std::size_t row = 0; row < entry.lowMood->requirements.size(); ++row) {
				check(rowConditions.ofLowMoodRequirement(behavior, row), rowLabel(row, "requires"));
			}
		}
		return errors;
	}

} // namespace queries
