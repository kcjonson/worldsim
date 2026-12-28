#pragma once

// The game's config, loaded once per game by the loading scene: the work config, the behavior library and the
// creatures, the human's config, and the colonist rules. See /docs/technical/config-loading.md.

#include <assets/Entries.h>
#include <conditions/RowConditions.h>
#include <ecs/ActionEntries.h>
#include <ecs/ChainEntries.h>
#include <ecs/ColonistRules.h>
#include <ecs/NeedLevels.h>
#include <ecs/WildAnimals.h>
#include <fields/FieldConfig.h>
#include <outfits/ClothingConditions.h>
#include <outfits/OutfitWeights.h>

#include <filesystem>
#include <string>
#include <vector>

namespace world_sim {

	struct GameConfigLoad {
		ecs::ColonistRules		 rules;
		assets::EntryLibrary	 entries;
		/// The action entries the sim's action factories read, resolved from `entries`.
		ecs::ActionEntries		 actions;
		/// Every chain of `entries` resolved for the chain runner.
		ecs::ChainEntries		 chains;
		/// The human's need levels, drains, and mood costs, which every colonist's needs are built from.
		ecs::NeedLevels			 needLevels;
		/// The wild creatures (every creature but the human) with their need lists.
		ecs::WildAnimals		 wildAnimals;
		/// The `when` of every `<satisfiedBy>`, `<idle>`, and query row of `entries`, compiled against the rules'
		/// vocabulary.
		conditions::RowConditions rowConditions;
		/// The conditions that can trigger an outfit, written in the rules' vocabulary.
		outfits::ClothingConditions clothingConditions;
		outfits::OutfitWeights		outfitWeights;
		fields::FieldConfig			fields;
		std::vector<std::string>  errors;
	};

	/// Find every creature folder's config files under `creaturesRoot`. When any folder has structural errors, or
	/// the human (`creaturesRoot/Human`) lacks a file of any of the four kinds it reads (one error per kind), those
	/// are the load's errors and no loader runs; otherwise load the work config from `configRoot`, then, when it
	/// loaded clean, the behavior library and the creatures with the factories' action entries and the human's need
	/// levels resolved from it, and the colonist rules from `configRoot` and the human's files, with the thought
	/// sources' actions resolved and the entries' row conditions compiled against the vocabulary once both have
	/// loaded, and the clothing conditions once the rules have. An empty error list means everything is loaded and valid.
	/// One error for each mark kind whose badge icon is not in the icon set, and one for each whose colour is not a
	/// theme colour; the badge draws both, so the load checks them once here.
	[[nodiscard]] std::vector<std::string> markKindErrors(const assets::EntryLibrary& entries);

	[[nodiscard]] GameConfigLoad loadGameConfig(const std::filesystem::path& configRoot, const std::filesystem::path& creaturesRoot);

} // namespace world_sim
