#pragma once

// The game's shipped config for sim tests and benchmarks. A broken shipped config stops the run.

#include "ActionEntries.h"
#include "ColonistRules.h"
#include "NeedLevels.h"
#include "components/Needs.h"

#include "components/Attributes.h"

#include <conditions/ConditionVocabulary.h>
#include <conditions/RowConditions.h>
#include <queries/Facts.h>
#include <test-support/RepoRoot.h>

#include <assets/CreatureConfigFiles.h>
#include <assets/EntryLoader.h>
#include <assets/PriorityConfig.h>
#include <assets/ShippedEntries.test.h>
#include <assets/TraitRegistry.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ecs::testing {

	inline std::filesystem::path repoConfig() {
		return test_support::repoRoot() / "assets" / "config";
	}

	inline std::filesystem::path repoHuman() {
		return repoConfig().parent_path() / "world" / "creatures" / "Human";
	}

	inline void stopOnErrors(const char* what, const std::vector<std::string>& errors) {
		for (const std::string& error : errors) {
			std::fprintf(stderr, "shipped %s: %s\n", what, error.c_str());
		}
		if (!errors.empty()) {
			std::abort();
		}
	}

	/// The shipped human's config files, found as the game finds them.
	inline assets::CreatureConfigFiles shippedHumanConfig() {
		assets::CreatureConfigFiles human = assets::creatureConfigFiles(repoHuman());
		stopOnErrors("human config", human.errors);
		stopOnErrors("human config", assets::missingKinds(human));
		return human;
	}

	/// The shipped traits, loaded fresh for the caller.
	inline assets::TraitRegistry shippedTraits() {
		assets::TraitRegistry traits;
		const assets::CreatureConfigFiles human = shippedHumanConfig();
		stopOnErrors("traits", traits.loadFromFiles(human.traits, human.folder));
		return traits;
	}

	inline const assets::EntryLibrary& shippedEntries();

	/// The shipped library's chain ids, by index, which current_task() and the task groups name.
	inline std::vector<std::string> shippedChainIds() {
		return chainIdsOf(shippedEntries());
	}

	/// The shipped library's names for the vocabulary's owned sets: its chain ids, need ids, low-mood behaviors, and query
	/// ids, with `thoughtTypeIds` as the thought types and the query facts as terms; each a copy the result's spans read,
	/// kept while it is.
	struct LibraryNames {
		std::vector<std::string>				 chainIds;
		std::vector<std::string>				 needIds;
		std::vector<std::string>				 thoughtTypeIds;
		std::vector<conditions::NamedBehavior> lowMoodBehaviors;
		std::vector<std::string>				 queryIds;
		std::vector<conditions::FactTerm>		 facts = queries::factTerms();

		[[nodiscard]] static LibraryNames of(const assets::EntryLibrary& library, std::vector<std::string> thoughtTypeIds = {}) {
			return {
				.chainIds = chainIdsOf(library),
				.needIds = library.needIds,
				.thoughtTypeIds = std::move(thoughtTypeIds),
				.lowMoodBehaviors = conditions::lowMoodBehaviorsOf(library),
				.queryIds = queryIdsOf(library),
			};
		}

		[[nodiscard]] conditions::SimNames names() const {
			return {
				.chainIds = chainIds,
				.needIds = needIds,
				.thoughtTypeIds = thoughtTypeIds,
				.lowMoodBehaviors = lowMoodBehaviors,
				.queryIds = queryIds,
				.facts = facts,
			};
		}
	};

	/// The shipped condition vocabulary with the shipped library's names and no thought type as a mood cause, built once
	/// for the binary.
	/// The shipped vocabulary with its `<Kind>` declarations, loaded once for the binary.
	struct ShippedVocabulary {
		conditions::ConditionVocabulary		  vocabulary;
		std::vector<assets::ConditionKindDef> kinds;
	};

	inline const ShippedVocabulary& shippedVocabularyAndKinds() {
		static const std::unique_ptr<ShippedVocabulary> shipped = [] {
			auto			   built = std::make_unique<ShippedVocabulary>();
			const LibraryNames names = LibraryNames::of(shippedEntries());
			stopOnErrors(
				"condition vocabulary", loadConditionVocabulary(built->vocabulary, built->kinds, repoConfig() / "conditions", shippedTraits(), names.names())
			);
			return built;
		}();
		return *shipped;
	}

	inline const conditions::ConditionVocabulary& shippedVocabulary() {
		return shippedVocabularyAndKinds().vocabulary;
	}

	/// The kinds `<from kind>` and near() look for, as the shipped conditions files declare them.
	inline std::span<const assets::ConditionKindDef> shippedKinds() {
		return shippedVocabularyAndKinds().kinds;
	}

	/// `library`'s row conditions compiled against the shipped vocabulary; a condition that does not parse stops the run.
	inline conditions::RowConditions rowConditionsOf(const assets::EntryLibrary& library) {
		conditions::RowConditionsLoad compiled = conditions::compileRowConditions(library, shippedVocabulary());
		for (const std::string& error : compiled.errors) {
			std::fprintf(stderr, "row conditions: %s\n", error.c_str());
		}
		if (!compiled.errors.empty()) {
			std::abort();
		}
		return std::move(compiled.conditions);
	}

	/// The shipped library's row conditions, compiled once for the binary.
	inline const conditions::RowConditions& shippedRowConditions() {
		static const conditions::RowConditions compiled = rowConditionsOf(shippedEntries());
		return compiled;
	}

	/// Every attribute at `level` but the `overrides`, for tests that set only the ones they read. The
	/// component has no values of its own; a colonist's come from a roll.
	inline Attributes attributesAt(float level, std::initializer_list<std::pair<float Attributes::*, float>> overrides = {}) {
		Attributes attributes{};
		for (const AttributeField& field : kAttributeFields) {
			attributes.*(field.value) = level;
		}
		for (const auto& [member, value] : overrides) {
			attributes.*member = value;
		}
		return attributes;
	}

	/// The shipped behavior library, loaded once, its work entries' rungs read against the shipped ladder (which is
	/// loaded into PriorityConfig for it).
	inline const assets::EntryLibrary& shippedEntries() {
		static const assets::EntryLibrary library = [] {
			if (!assets::PriorityConfig::Get().loadFromFile(repoConfig() / "arbitration", "priority-tuning.xml")) {
				stopOnErrors("arbitration", assets::PriorityConfig::Get().problems());
			}
			const assets::testing::ShippedEntrySources shipped = assets::testing::shippedEntrySources(assets::PriorityConfig::Get().rungs());
			stopOnErrors("creature folders", shipped.errors);
			assets::EntryLoad load = assets::loadEntries(shipped.sources);
			stopOnErrors("entries", load.errors);
			return std::move(load.library);
		}();
		return library;
	}

	/// The shipped thought types, read with the shipped vocabulary and library, loaded once for the binary: what the
	/// `<think>` steps of a library holding the shipped behaviors resolve against.
	inline const ThoughtTypes& shippedThoughtTypes() {
		static const ColonistRules rules = [] {
			ColonistRulesLoad load = loadColonistRules(repoConfig(), shippedHumanConfig(), &shippedEntries());
			stopOnErrors("colonist rules", load.errors);
			return std::move(load.rules);
		}();
		return *rules.thoughtTypes;
	}

	/// The shipped human's need levels, drains, and mood costs, loaded once, so a test's colonists drain and seek as
	/// the game's do.
	inline const NeedLevels& shippedNeedLevels() {
		static const NeedLevels levels = [] {
			NeedLevels loaded;
			stopOnErrors("need levels", loaded.load(shippedEntries(), "Human"));
			return loaded;
		}();
		return levels;
	}

	/// A colonist's needs as the game spawns them.
	inline NeedsComponent shippedNeeds() {
		return NeedsComponent(shippedNeedLevels());
	}

	/// The slot of the need `needId` (hunger) in the shipped human's list, which a colonist with shippedNeeds() has: what
	/// a test compares an option's need slot with. A need the human lacks stops the run.
	inline uint8_t shippedNeedSlot(std::string_view needId) {
		const std::vector<NeedLevel>& needs = shippedNeedLevels().shared()->needs;
		const auto					  found = std::ranges::find(needs, needId, &NeedLevel::name);
		if (found == needs.end()) {
			std::fprintf(stderr, "the shipped human has no need \"%.*s\"\n", static_cast<int>(needId.size()), needId.data());
			std::abort();
		}
		return static_cast<uint8_t>(found - needs.begin());
	}

	/// The shipped action entries the chains' `do` steps and the hands rule read, resolved once.
	inline const ActionEntries& shippedActions() {
		static const ActionEntries actions = [] {
			ActionEntriesLoad load = resolveActionEntries(shippedEntries());
			stopOnErrors("action entries", load.errors);
			return std::move(load.actions);
		}();
		return actions;
	}

} // namespace ecs::testing
