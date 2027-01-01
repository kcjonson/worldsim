#include "GameConfig.h"

#include <assets/AssetRegistry.h>
#include <assets/CreatureConfigFiles.h>
#include <assets/EntryLoader.h>
#include <assets/MoodConfig.h>
#include <assets/PriorityConfig.h>
#include <assets/TraitRegistry.h>
#include <assets/WorkConfig.h>
#include <conditions/ConditionVocabulary.h>
#include <ecs/ChainEntries.h>
#include <ecs/NeedLevels.h>
#include <ecs/ThoughtTypes.h>
#include <ecs/components/Attributes.h>
#include <ecs/figure/MoodPosture.h>
#include <queries/Facts.h>
#include <theme/Icons.h>
#include <theme/Theme.h>
#include <cedar/utils/Log.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <system_error>
#include <utility>

namespace world_sim {

	namespace {
		/// The creature every colonist is: its folder's name, and its definition's.
		constexpr const char* kHuman = "Human";

		/// Every effect some garment has.
		std::vector<std::string> garmentEffects(const assets::AssetRegistry& definitions) {
			std::vector<std::string> effects;
			for (const std::string& name : definitions.getDefinitionNames()) {
				if (const auto& garment = definitions.getDefinition(name)->garment) {
					std::ranges::transform(garment->effects, std::back_inserter(effects), &assets::GarmentEffectDef::name);
				}
			}
			return effects;
		}
	} // namespace

	std::vector<std::string> markKindErrors(const assets::EntryLibrary& entries) {
		std::vector<std::string> errors;
		for (const assets::MarkEntry& kind : entries.marks) {
			if (std::ranges::none_of(::theme::iconAtlas().names, [&](const sitka::IconName& icon) { return icon.name == kind.icon; })) {
				errors.push_back(std::format("[orders] mark {}: no icon named \"{}\" in the icon set", kind.id, kind.icon));
			}
			if (!::theme::colorNamed(kind.colour).has_value()) {
				errors.push_back(std::format("[orders] mark {}: no theme colour named \"{}\"", kind.id, kind.colour));
			}
		}
		return errors;
	}

	GameConfigLoad loadGameConfig(const std::filesystem::path& configRoot, const std::filesystem::path& creaturesRoot) {
		GameConfigLoad load;

		std::vector<std::filesystem::path> folders;
		std::error_code					   error;
		for (std::filesystem::directory_iterator entry(creaturesRoot, error), end; !error && entry != end; entry.increment(error)) {
			std::error_code typeError;
			if (entry->is_directory(typeError)) {
				folders.push_back(entry->path());
			}
		}
		if (error) {
			load.errors.push_back("[creatures] " + creaturesRoot.generic_string() + ": " + error.message());
			return load;
		}
		std::ranges::sort(folders);

		std::vector<assets::CreatureConfigFiles> creatures;
		for (const std::filesystem::path& folder : folders) {
			assets::CreatureConfigFiles files = assets::creatureConfigFiles(folder);
			load.errors.insert(load.errors.end(), files.errors.begin(), files.errors.end());
			creatures.push_back(std::move(files));
		}
		if (!load.errors.empty()) {
			return load;
		}
		const auto human =
			std::ranges::find_if(creatures, [](const assets::CreatureConfigFiles& files) { return files.folder.filename() == kHuman; });
		if (human == creatures.end()) {
			load.errors.push_back("[creatures] creatures/Human: missing; the human's folder holds its definition and config");
			return load;
		}
		// The human reads all four kinds; a creature folder in general need not have them.
		load.errors = assets::missingKinds(*human);
		if (!load.errors.empty()) {
			return load;
		}

		load.errors = assets::loadWorkConfig(configRoot, *human);
		const bool				 workConfigLoaded = load.errors.empty();
		bool					 libraryLoaded = false;
		std::vector<std::string> entryWarnings;
		if (workConfigLoaded) {
			const assets::AssetRegistry& definitions = assets::AssetRegistry::Get();
			const auto					 definitionId = [&definitions](std::string_view name) -> std::optional<uint32_t> {
				  const uint32_t id = definitions.getDefNameId(std::string(name));
				  return definitions.getDefinitionById(id) == nullptr ? std::nullopt : std::optional<uint32_t>(id);
			};
			// A work entry's rung names a rung of the ladder the arbitration file just declared.
			assets::EntrySources sources{
				.configRoot = configRoot,
				.creatures = creatures,
				.rungs = assets::PriorityConfig::Get().rungs(),
			};
			sources.definitionId = definitionId;
			assets::EntryLoad entries = assets::loadEntries(sources);
			libraryLoaded = entries.errors.empty();
			load.errors = std::move(entries.errors);
			load.entries = std::move(entries.library);
			entryWarnings = std::move(entries.warnings);
			if (load.errors.empty()) {
				ecs::ActionEntriesLoad actions = ecs::resolveActionEntries(load.entries);
				load.errors = std::move(actions.errors);
				load.actions = std::move(actions.actions);
				// place_to_sleep takes any sleepable thing over the ground, so one must sleep better than the ground.
				for (const std::string& name : definitions.getDefinitionNames()) {
					const assets::AssetDefinition* def = definitions.getDefinition(name);
					if (def->capabilities.sleepable.has_value() && def->capabilities.sleepQuality() <= load.actions.groundSleepQuality) {
						load.errors.push_back(std::format(
							"[assets] {}: its sleepable quality {:g} sleeps no better than the ground ({:g})",
							name,
							def->capabilities.sleepable->quality,
							load.actions.groundSleepQuality * assets::kQualityHighest
						));
					}
					// A harvestable is marked by the kind its order names, one that takes harvestables.
					if (def->capabilities.harvestable.has_value()) {
						const std::string&							 order = def->capabilities.harvestable->orderKind;
						const assets::EntryHandle<assets::MarkEntry> kind = load.entries.findMark(order);
						if (!kind.valid() || load.entries.marks[kind.index].on != assets::CapabilityType::Harvestable) {
							load.errors.push_back(
								std::format(
									"[assets] {}: its harvestable order \"{}\" names no mark kind that takes harvestables", name, order
								)
							);
						}
						const std::string& becomes = def->capabilities.harvestable->becomes;
						if (!becomes.empty() && definitions.getDefinition(becomes) == nullptr) {
							load.errors.push_back(std::format("[assets] {}: its harvestable becomes \"{}\", which is no asset", name, becomes));
						}
					}
					// The order tools count what they mark by it.
					if ((def->capabilities.harvestable.has_value() || def->capabilities.huntable.has_value()) && def->noun.empty()) {
						load.errors.push_back(std::format("[assets] {}: a harvestable or huntable needs a <noun one other>", name));
					}
					// A hunt leaves its yield where the creature fell, as an item storage hauls.
					if (def->capabilities.huntable.has_value()) {
						const assets::AssetDefinition* yield = definitions.getDefinition(def->capabilities.huntable->yieldDefName);
						if (yield == nullptr || !yield->itemProperties.has_value()) {
							load.errors.push_back(
								std::format(
									"[assets] {}: its huntable yield \"{}\" is no item", name, def->capabilities.huntable->yieldDefName
								)
							);
						}
					}
				}
				std::vector<std::string> markErrors = markKindErrors(load.entries);
				load.errors.insert(load.errors.end(), markErrors.begin(), markErrors.end());
				// Every colonist's needs are built from the human's.
				std::vector<std::string> needErrors = load.needLevels.load(load.entries, kHuman);
				load.errors.insert(load.errors.end(), needErrors.begin(), needErrors.end());
				std::vector<std::string> wildErrors = load.wildAnimals.load(load.entries);
				load.errors.insert(load.errors.end(), wildErrors.begin(), wildErrors.end());
			}
		}
		const bool entriesLoaded = workConfigLoaded && load.errors.empty();
		// current_task takes the chains' ids, need the needs', and affinity the low-mood behaviors'. A library that failed
		// supplies none, and the names it would have are unknown, not wrong: the rules check nothing against them.
		ecs::ColonistRulesLoad colonistRules = ecs::loadColonistRules(configRoot, *human, libraryLoaded ? &load.entries : nullptr);
		load.errors.insert(load.errors.end(), colonistRules.errors.begin(), colonistRules.errors.end());
		load.rules = std::move(colonistRules.rules);
		// The episodes name attributes, traits, and a thought type, and a figure's posture table feelings, which the
		// colonist rules just loaded; with no library they built no thought types.
		if (libraryLoaded && colonistRules.errors.empty()) {
			const assets::AssetRegistry& figures = assets::AssetRegistry::Get();
			for (const std::string& name : figures.getDefinitionNames()) {
				if (const assets::AssetDefinition* def = figures.getDefinition(name); def->figure != nullptr) {
					for (std::string& error : ecs::postureFeelingProblems(name, *def->figure, *load.rules.thoughtTypes)) {
						load.errors.push_back(std::move(error));
					}
				}
			}
			for (std::string& error : ecs::checkEpisodeNames(assets::MoodConfig::Get().episodes(), load.rules)) {
				load.errors.push_back(std::move(error));
			}
		}

		if (libraryLoaded && colonistRules.errors.empty()) {
			const std::vector<std::string>	effects = garmentEffects(assets::AssetRegistry::Get());
			outfits::ClothingConditionsLoad clothing =
				outfits::loadClothingConditions(configRoot / "outfits" / "conditions", *load.rules.vocabulary, effects);
			for (const std::string& error : clothing.errors) {
				load.errors.push_back("[outfits] " + error);
			}
			for (const std::string& warning : clothing.warnings) {
				entryWarnings.push_back("[outfits] " + warning);
			}
			load.clothingConditions = std::move(clothing.conditions);
			outfits::OutfitWeightsLoad weights = outfits::loadOutfitWeights(configRoot / "outfits" / "weights.xml");
			for (const std::string& error : weights.errors) {
				load.errors.push_back("[outfits] " + error);
			}
			load.outfitWeights = weights.weights;
		}

		fields::FieldConfigLoad fields = fields::loadFieldConfig(configRoot / "fields" / "fields.xml");
		for (const std::string& error : fields.errors) {
			load.errors.push_back("[fields] " + error);
		}
		load.fields = fields.config;

		// Entries name traits, kinds, and thought types, which the colonist rules load after them.
		if (entriesLoaded && colonistRules.errors.empty()) {
			const ecs::ColonistRules&	  rules = load.rules;
			const std::optional<uint32_t> kindSet = rules.vocabulary->findSymbolSet("kind");
			bool						  kindsKnown = true;
			const assets::EntryNameSets	  names{
				  .isTrait = [&rules](std::string_view name) { return rules.traits->find(name) != nullptr; },
				  .isAttribute =
					  [](std::string_view name) {
						  return std::ranges::find(ecs::kAttributeFields, name, &ecs::AttributeField::id) != ecs::kAttributeFields.end();
					  },
				  .isKind =
					  [&rules, kindSet, &kindsKnown](std::string_view name) {
						  const bool known =
							  kindSet && std::ranges::any_of(rules.vocabulary->symbolSet(*kindSet), [name](const auto& symbol) {
								  return symbol.name == name;
							  });
						  kindsKnown = kindsKnown && known;
						  return known;
					  },
				  .isThought = [&rules](std::string_view name) { return rules.thoughtTypes->findType(name).has_value(); },
			  };
			std::vector<std::string> nameErrors = assets::checkEntryNames(load.entries, names);
			const bool				 namesKnown = nameErrors.empty();
			load.errors.insert(load.errors.end(), nameErrors.begin(), nameErrors.end());
			// Thought sources name the need and action entries, which load before them.
			for (const std::string& error : load.rules.thoughtTypes->resolveEntries(load.entries)) {
				load.errors.push_back("[thoughts] " + error);
			}
			// A row's `when` is written in the vocabulary, which the colonist rules just froze.
			conditions::RowConditionsLoad rowConditions = conditions::compileRowConditions(load.entries, *load.rules.vocabulary);
			load.errors.insert(load.errors.end(), rowConditions.errors.begin(), rowConditions.errors.end());
			entryWarnings.insert(entryWarnings.end(), rowConditions.warnings.begin(), rowConditions.warnings.end());
			// The checks below read names the entries give, so each runs only once those names are known: a wrong name is
			// the name check's one error. A low-mood row's facts read the candidate its <target> query drew, which the
			// query's <from kind> rows decide.
			if (kindsKnown) {
				for (std::string& error :
					 queries::targetFactErrors(load.entries, rowConditions.conditions, *load.rules.vocabulary, load.rules.kinds)) {
					load.errors.push_back(std::move(error));
				}
			}
			if (namesKnown) {
				// The chain runner's rules, checked here so a chain it cannot run never loads; its <think> steps name thought types.
				ecs::ChainEntriesLoad chains = ecs::resolveChainEntries(load.entries, load.actions, load.rules.thoughtTypes.get());
				for (std::string& error : chains.errors) {
					load.errors.push_back(std::move(error));
				}
				load.chains = std::move(chains.chains);
			}
			load.rowConditions = std::move(rowConditions.conditions);
		}
		if (!load.errors.empty()) {
			load.entries = assets::EntryLibrary{};
			load.actions = ecs::ActionEntries{};
			load.chains = ecs::ChainEntries{};
			load.rowConditions = conditions::RowConditions{};
			load.clothingConditions = outfits::ClothingConditions{};
			load.needLevels = ecs::NeedLevels{};
			load.wildAnimals = ecs::WildAnimals{};
			return load;
		}
		// A warning is worth reading only about a config that loaded; a failed load's errors say what to fix first.
		for (const std::string& warning : entryWarnings) {
			LOG_WARNING(Game, "%s", warning.c_str());
		}
		for (const std::string& unanswered : queries::unansweredFactUses(load.entries)) {
			LOG_INFO(Game, "%s", unanswered.c_str());
		}
		for (const std::string& unanswered : ecs::unansweredNeedProviders(load.entries, kHuman)) {
			LOG_INFO(Game, "%s", unanswered.c_str());
		}
		return load;
	}

} // namespace world_sim
