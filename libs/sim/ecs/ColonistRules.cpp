#include "ColonistRules.h"

#include <conditions/SimTerms.h>
#include <queries/Facts.h>

#include <assets/AttributeConfig.h>
#include <assets/ConditionConfig.h>
#include <assets/ThoughtConfig.h>

#include <cedar/utils/Log.h>

#include <algorithm>
#include <cassert>
#include <string_view>

namespace ecs {

	namespace {
		void addErrors(std::vector<std::string>& errors, const char* folder, const std::vector<std::string>& found) {
			for (const std::string& error : found) {
				errors.push_back(std::string("[") + folder + "] " + error);
			}
		}
	} // namespace

	std::vector<std::string>
	loadAttributeRolls(AttributeRolls& rolls, const std::vector<std::filesystem::path>& files, const std::filesystem::path& folder) {
		std::vector<std::string_view> names;
		for (const AttributeField& field : kAttributeFields) {
			names.push_back(field.id);
		}
		assets::AttributeConfigLoad config = assets::loadAttributeConfig(files, folder, names);
		if (!config.errors.empty()) {
			return config.errors;
		}
		for (std::size_t index = 0; index < config.ranges.size(); ++index) {
			rolls.ranges[index] = std::move(config.ranges[index]);
		}
		LOG_INFO(Engine, "Loaded %zu attribute ranges from %s", config.ranges.size(), folder.generic_string().c_str());
		return {};
	}

	std::vector<std::string> loadConditionVocabulary(
		conditions::ConditionVocabulary&		vocabulary,
		std::vector<assets::ConditionKindDef>& kinds,
		const std::filesystem::path&			folder,
		const assets::TraitRegistry&			traits,
		const conditions::SimNames&				names
	) {
		const assets::ConditionConfigLoad config = assets::loadConditionConfig(folder);
		if (!config.errors.empty()) {
			return config.errors;
		}
		kinds = config.config.kinds;
		std::vector<std::string> errors = conditions::buildSimVocabulary(vocabulary, config.config, traits, names);
		if (errors.empty()) {
			LOG_INFO(Engine, "Loaded condition vocabulary from %s: %zu terms", folder.generic_string().c_str(), vocabulary.termCount());
		}
		return errors;
	}

	namespace {
		std::vector<std::string> buildThoughtTypes(ThoughtTypes& types, const assets::ThoughtConfig& config, const std::filesystem::path& folder) {
			std::vector<std::string> errors = types.load(config);
			if (errors.empty()) {
				LOG_INFO(
					Engine,
					"Loaded thought config from %s: %zu feelings, %zu thought types, %zu sources",
					folder.generic_string().c_str(),
					config.feelings.size(),
					types.typeCount(),
					types.sources().size()
				);
			}
			return errors;
		}
	} // namespace

	std::vector<std::string> loadThoughtTypes(ThoughtTypes& types, const std::filesystem::path& folder) {
		const assets::ThoughtConfigLoad config = assets::loadThoughtConfig(folder);
		if (!config.errors.empty()) {
			return config.errors;
		}
		return buildThoughtTypes(types, config.config, folder);
	}

	std::vector<std::string> chainIdsOf(const assets::EntryLibrary& library) {
		std::vector<std::string> ids;
		for (const assets::ChainEntry& chain : library.chains) {
			ids.push_back(chain.id);
		}
		return ids;
	}

	std::vector<std::string> queryIdsOf(const assets::EntryLibrary& library) {
		std::vector<std::string> ids;
		for (const assets::QueryEntry& query : library.queries) {
			ids.push_back(query.id);
		}
		return ids;
	}

	std::vector<std::string> checkEpisodeNames(const assets::MoodEpisodes& episodes, const ColonistRules& rules) {
		std::vector<std::string> errors;
		const std::string		 where = "[creatures] mood.xml: <Episodes> ";
		for (const assets::EpisodeShiftAttribute& row : episodes.shift.attributes) {
			if (std::ranges::find(kAttributeFields, std::string_view(row.attribute), &AttributeField::id) == kAttributeFields.end()) {
				errors.push_back(where + "<Shift> <Attribute> name \"" + row.attribute + "\" names no attribute");
			}
		}
		for (const assets::EpisodeShiftTrait& row : episodes.shift.traits) {
			if (rules.traits->find(row.trait) == nullptr) {
				errors.push_back(where + "<Shift> <Trait> id \"" + row.trait + "\" names no trait");
			}
		}
		if (!rules.thoughtTypes->findType(episodes.reliefEnds).has_value()) {
			errors.push_back(where + "<Relief> ends \"" + episodes.reliefEnds + "\" names no thought type");
		}
		return errors;
	}

	ColonistRulesLoad loadColonistRules(const std::filesystem::path& configRoot, const assets::CreatureConfigFiles& human, const assets::EntryLibrary* library) {
		assert(human.errors.empty() && "loadColonistRules takes a human folder with no errors; its errors are the load's");
		assert(!human.traits.empty() && !human.attributes.empty() && "loadColonistRules reads every kind it loads");
		ColonistRulesLoad load;
		load.rules.traits = std::make_unique<assets::TraitRegistry>();
		load.rules.attributes = std::make_unique<AttributeRolls>();
		load.rules.vocabulary = std::make_unique<conditions::ConditionVocabulary>();
		load.rules.thoughtTypes = std::make_unique<ThoughtTypes>(*load.rules.vocabulary);

		addErrors(load.errors, "traits", load.rules.traits->loadFromFiles(human.traits, human.folder));
		if (!load.errors.empty()) {
			return load;
		}
		const assets::TraitRegistry& traits = *load.rules.traits;
		LOG_INFO(Engine, "Loaded %zu traits from %s", traits.traits().size(), human.folder.generic_string().c_str());
		addErrors(load.errors, "attributes", loadAttributeRolls(*load.rules.attributes, human.attributes, human.folder));
		if (!load.errors.empty()) {
			return load;
		}
		// The thought types are written in the vocabulary, and their ids are mood causes it names: their file is read first,
		// and built once the vocabulary is frozen.
		const std::filesystem::path		thoughtFolder = configRoot / "thoughts";
		const assets::ThoughtConfigLoad thoughts = assets::loadThoughtConfig(thoughtFolder);
		addErrors(load.errors, "thoughts", thoughts.errors);
		if (!load.errors.empty()) {
			return load;
		}
		// The vocabulary checks names the library supplies (a task group's chains, a condition's need): with no library
		// they are unknown, not wrong, so the conditions files' own mistakes are all that is reported, and neither the
		// vocabulary nor the thought types written in it are built.
		if (library == nullptr) {
			addErrors(load.errors, "conditions", assets::loadConditionConfig(configRoot / "conditions").errors);
			return load;
		}
		std::vector<std::string> thoughtTypeIds;
		for (const assets::ThoughtTypeDef& type : thoughts.config.types) {
			thoughtTypeIds.push_back(type.id);
		}
		const std::vector<std::string>				  chainIds = chainIdsOf(*library);
		const std::vector<conditions::NamedBehavior> lowMoodBehaviors = conditions::lowMoodBehaviorsOf(*library);
		const std::vector<std::string>				  queryIds = queryIdsOf(*library);
		const std::vector<conditions::FactTerm>		  facts = queries::factTerms();
		const conditions::SimNames					  names{
							 .chainIds = chainIds,
							 .needIds = library->needIds,
							 .thoughtTypeIds = thoughtTypeIds,
							 .lowMoodBehaviors = lowMoodBehaviors,
							 .queryIds = queryIds,
							 .facts = facts,
		 };
		addErrors(load.errors, "conditions", loadConditionVocabulary(*load.rules.vocabulary, load.rules.kinds, configRoot / "conditions", traits, names));
		if (!load.errors.empty()) {
			return load;
		}
		addErrors(load.errors, "thoughts", buildThoughtTypes(*load.rules.thoughtTypes, thoughts.config, thoughtFolder));
		return load;
	}

} // namespace ecs
