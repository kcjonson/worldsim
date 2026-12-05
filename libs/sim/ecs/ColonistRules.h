#pragma once

// The rules from data that colonists are made and think by: the trait definitions, the attribute ranges,
// the condition vocabulary (declared from its own config, then frozen) and the thought types written in it.
// Loaded once per game.

#include "ThoughtTypes.h"
#include "components/Attributes.h"

#include <conditions/ConditionVocabulary.h>
#include <conditions/SimTerms.h>

#include <assets/ConditionConfig.h>
#include <assets/CreatureConfigFiles.h>
#include <assets/Entries.h>
#include <assets/MoodConfig.h>
#include <assets/TraitRegistry.h>

#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace ecs {

	/// Held by pointer so what holds a part (the types their vocabulary, the systems their types, the Bio tab
	/// the traits) keeps it wherever the rules are moved.
	struct ColonistRules {
		std::unique_ptr<assets::TraitRegistry>			 traits;
		std::unique_ptr<AttributeRolls>					 attributes;
		std::unique_ptr<conditions::ConditionVocabulary> vocabulary;
		std::unique_ptr<ThoughtTypes>					 thoughtTypes;
		/// The condition config's `<Kind>` declarations, which a query's `<from kind>` rows name.
		std::vector<assets::ConditionKindDef> kinds;
	};

	struct ColonistRulesLoad {
		ColonistRules			 rules;
		std::vector<std::string> errors;
	};

	/// Fill `rolls` from the attribute config in `files` (named relative to `folder`), one range for every
	/// attribute in kAttributeFields. An empty error list means it is ready; that is logged with the attribute
	/// count.
	[[nodiscard]] std::vector<std::string>
	loadAttributeRolls(AttributeRolls& rolls, const std::vector<std::filesystem::path>& files, const std::filesystem::path& folder);

	/// Declare `vocabulary` from the condition config in `folder`, answer it with the sim's terms (trait
	/// names from `traits`, and the owned names in `names`), and freeze it, with the config's `<Kind>` declarations
	/// into `kinds`. An empty error list means it is ready; that is logged with its term count.
	[[nodiscard]] std::vector<std::string> loadConditionVocabulary(
		conditions::ConditionVocabulary&	   vocabulary,
		std::vector<assets::ConditionKindDef>& kinds,
		const std::filesystem::path&		   folder,
		const assets::TraitRegistry&		   traits,
		const conditions::SimNames&			   names
	);

	/// Build `types` from the thought config in `folder`. An empty error list means they are ready; that is
	/// logged with the feeling, thought type, and source counts.
	[[nodiscard]] std::vector<std::string> loadThoughtTypes(ThoughtTypes& types, const std::filesystem::path& folder);

	/// `library`'s chain ids, by index, which current_task names.
	[[nodiscard]] std::vector<std::string> chainIdsOf(const assets::EntryLibrary& library);

	/// `library`'s query ids, by index, which count_of names.
	[[nodiscard]] std::vector<std::string> queryIdsOf(const assets::EntryLibrary& library);

	/// Each name the mood episodes give that `rules` lack, one error each: a shift row's attribute or trait, and the
	/// thought type relief ends. Run once the rules have loaded.
	[[nodiscard]] std::vector<std::string> checkEpisodeNames(const assets::MoodEpisodes& episodes, const ColonistRules& rules);

	/// Load the traits and the attribute ranges from `human`'s <Traits> and <Attributes> files, build the
	/// vocabulary from `configRoot`/conditions with the names `library` gives its owned sets (its chain ids, need ids,
	/// low-mood behaviors, and query ids), the query facts as terms, and the thought type ids of `configRoot`/thoughts, then the thought types, stopping at the
	/// first stage with errors. `library` is null when the behavior library failed to load: the names it supplies are then
	/// unknown, not wrong, so the stages that check them (the vocabulary and the thought types) do not run, and the traits,
	/// the attribute ranges, and the reading of the thought and condition files are all this checks. `human` must have no errors and a file of
	/// each kind this reads (asserted): a caller with a broken human folder reports its errors and loads nothing. Errors
	/// name their stage; an empty list with a library means all are ready. Every part of the rules exists either way; a
	/// stage that failed or never ran is empty.
	[[nodiscard]] ColonistRulesLoad
	loadColonistRules(const std::filesystem::path& configRoot, const assets::CreatureConfigFiles& human, const assets::EntryLibrary* library);

} // namespace ecs
