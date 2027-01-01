// Recipe Registry Implementation
// Handles XML parsing with pugixml for recipe definitions.

#include "assets/RecipeRegistry.h"
#include "assets/AssetRegistry.h"
#include "assets/ConfigFiles.h"
#include "assets/ConfigNumber.h"
#include "assets/ConfigXml.h"
#include "assets/figure/FigureDef.h"

#include <cedar/utils/Log.h>

#include <pugixml.hpp>

#include <algorithm>
#include <cctype>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>

namespace assets {

	namespace {

		/// The <input> or <output> lines of `list`, each naming a thing, or an input any item of a group, and an optional count.
		template <typename Line>
		std::vector<Line> linesFrom(
			pugi::xml_node			  list,
			const char*				  lineName,
			const std::string&		  what,
			const std::string&		  source,
			ConfigReader&			  reader,
			std::vector<std::string>& errors
		) {
			std::vector<Line> lines;
			for (const pugi::xml_node node : list.children()) {
				if (node.type() != pugi::node_element) {
					continue;
				}
				if (std::string_view(node.name()) != lineName) {
					errors.push_back(source + ": " + what + ": unknown element <" + node.name() + "> in <" + list.name() + ">");
					continue;
				}
				const std::string lineWhat = what + " <" + lineName + "> " + std::to_string(lines.size() + 1);
				Line line;
				line.defName = node.attribute("thing").as_string();
				if constexpr (std::is_same_v<Line, RecipeInput>) {
					onlyAttributes(node, {"thing", "group", "count"}, lineWhat, source, errors);
					line.group = node.attribute("group").as_string();
					if (line.defName.empty() == line.group.empty()) {
						errors.push_back(source + ": " + lineWhat + (line.group.empty() ? " has no thing and no group" : " has a thing and a group"));
					}
				} else {
					onlyAttributes(node, {"thing", "count"}, lineWhat, source, errors);
					if (line.defName.empty()) {
						errors.push_back(source + ": " + lineWhat + " has no thing");
					}
				}
				if (node.attribute("count")) {
					const std::size_t problemsBefore = reader.problemCount();
					const int		  count = reader.labeledInteger(lineWhat, node, "count");
					if (count < 1 && reader.problemCount() == problemsBefore) {
						reader.refuseAttribute(lineWhat, node, "count", "a whole number, 1 or more");
					}
					line.count = static_cast<uint32_t>(count);
				}
				lines.push_back(std::move(line));
			}
			return lines;
		}

		/// The recipe a <RecipeDef> file holds; nothing when it has any mistake, each added to `errors`.
		std::optional<RecipeDef>
		recipeFrom(const std::filesystem::path& file, const std::string& source, std::vector<std::string>& errors) {
			pugi::xml_document	 document;
			const pugi::xml_node node = readRootElement(document, file, "RecipeDef", source, errors);
			if (!node) {
				return std::nullopt;
			}
			const std::size_t errorsBefore = errors.size();
			ConfigReader	  reader(source);
			const std::string what = ConfigReader::describe(node, "RecipeDef");
			onlyAttributes(node, {}, what, source, errors);

			RecipeDef recipe;
			for (const pugi::xml_node child : node.children()) {
				if (child.type() != pugi::node_element) {
					continue;
				}
				const std::string_view element = child.name();
				if (element == "defName") {
					recipe.defName = child.text().as_string();
				} else if (element == "label") {
					recipe.label = child.text().as_string();
				} else if (element == "description") {
					recipe.description = child.text().as_string();
				} else if (element == "inputs") {
					recipe.inputs = linesFrom<RecipeInput>(child, "input", what, source, reader, errors);
				} else if (element == "outputs") {
					recipe.outputs = linesFrom<RecipeOutput>(child, "output", what, source, reader, errors);
				} else if (element == "station") {
					recipe.stationDefName = child.text().as_string();
				} else if (element == "skill") {
					recipe.skillDefName = child.text().as_string();
				} else if (element != "workAmount" && element != "innate") {
					errors.push_back(source + ": " + what + ": unknown element <" + std::string(element) + ">");
				}
			}
			if (recipe.defName.empty()) {
				errors.push_back(source + ": the <RecipeDef> has no <defName>");
			}
			if (recipe.label.empty()) {
				recipe.label = recipe.defName;
			}
			recipe.workAmount = reader.childNumber(node, "RecipeDef", "workAmount");
			if (recipe.workAmount < 0.0F) {
				reader.refuseChild(node, "RecipeDef", "workAmount", "a number of work ticks, 0 or more");
			}
			recipe.innate = reader.childBoolean(node, "RecipeDef", "innate").value_or(false);

			std::vector<std::string> numbers = reader.takeProblems();
			errors.insert(errors.end(), numbers.begin(), numbers.end());
			if (errors.size() != errorsBefore) {
				return std::nullopt;
			}
			return recipe;
		}

		/// The materials of an item group a colonist can carry, by name: ids come in the order the definitions were hashed.
		std::vector<uint32_t> materialsOf(const std::string& group) {
			const AssetRegistry&  definitions = AssetRegistry::Get();
			std::vector<std::string> names = definitions.getGroupMembers(group);
			std::ranges::sort(names);
			std::vector<uint32_t> items;
			for (const std::string& name : names) {
				const AssetDefinition* definition = definitions.getDefinition(name);
				if (definition != nullptr && definition->isMaterialOf(group) && definition->capabilities.carryable.has_value()) {
					items.push_back(definitions.getDefNameId(name));
				}
			}
			return items;
		}

		/// Sets the interned ids of the things and station `recipe` names from AssetRegistry's index; a name with
		/// no loaded definition is added to `errors`. The index also holds names with none: a harvest yield no
		/// definition defines, and the synthetic terrain names.
		void resolveNames(RecipeDef& recipe, const std::string& source, std::vector<std::string>& errors) {
			const AssetRegistry& definitions = AssetRegistry::Get();
			const std::string	 what = source + ": <RecipeDef defName=\"" + recipe.defName + "\"> ";
			const auto			 resolve = [&](const char* role, const std::string& defName) {
				  const uint32_t id = definitions.getDefNameId(defName);
				  if (definitions.getDefinitionById(id) == nullptr) {
					  errors.push_back(what + role + " \"" + defName + "\" names no definition");
				  }
				  return id;
			};
			const std::size_t  errorsBefore = errors.size();
			const std::string* group = nullptr;
			for (RecipeInput& input : recipe.inputs) {
				if (input.group.empty()) {
					input.items = {resolve("input thing", input.defName)};
					continue;
				}
				input.items = materialsOf(input.group);
				if (!definitions.hasGroup(input.group)) {
					errors.push_back(what + "input group \"" + input.group + "\" names no group");
				} else if (input.items.empty()) {
					errors.push_back(what + "input group \"" + input.group + "\" has no material a colonist can carry");
				}
				// One material settles a craft, so a second choice would have nothing to settle it.
				if (group != nullptr && *group != input.group) {
					errors.push_back(what + "takes any of \"" + *group + "\" and any of \"" + input.group + "\": a recipe has one group");
				}
				group = &input.group;
			}
			const bool inputsFound = errors.size() == errorsBefore;
			for (RecipeOutput& output : recipe.outputs) {
				output.defNameId = resolve("output thing", output.defName);
				const AssetDefinition* made = definitions.getDefinitionById(output.defNameId);
				if (made == nullptr || made->garment == nullptr) {
					continue;
				}
				const std::string& materialGroup = made->garment->materialGroup;
				const auto		   isItsMaterial = [&](uint32_t item) {
					const AssetDefinition* definition = definitions.getDefinitionById(item);
					return definition != nullptr && definition->isMaterialOf(materialGroup);
				};
				// The cloth there is a choice of is what the garment is made of, before a named one it also takes.
				output.madeOf.reset();
				for (std::size_t line = 0; line < recipe.inputs.size(); ++line) {
					const RecipeInput& input = recipe.inputs[line];
					const bool		   preferred = !output.madeOf.has_value() || (recipe.inputs[*output.madeOf].group.empty() && !input.group.empty());
					if (preferred && !input.items.empty() && std::ranges::all_of(input.items, isItsMaterial)) {
						output.madeOf = line;
					}
				}
				if (!output.madeOf.has_value() && inputsFound) {
					errors.push_back(what + "makes the garment \"" + output.defName + "\" from no material of its group \"" + materialGroup + "\"");
				}
			}
			if (!recipe.isStationless()) {
				recipe.stationDefNameId = resolve("station", recipe.stationDefName);
			}
		}

		/// Whether the player places what `output` makes: a parts def (PlacementSystem::isPartsDef).
		bool isPlaceable(const RecipeOutput& output) {
			const AssetDefinition* made = AssetRegistry::Get().getDefinitionById(output.defNameId);
			return made != nullptr && made->parts != nullptr;
		}

	} // namespace

	RecipeRegistry& RecipeRegistry::Get() {
		static RecipeRegistry instance;
		return instance;
	}

	bool RecipeRegistry::loadRecipesFromFolder(const std::filesystem::path& folder) {
		clear();

		const ConfigFiles found = configFilesIn(folder);
		if (found.error.has_value()) {
			m_problems.push_back(*found.error);
			return false;
		}
		std::unordered_map<std::string, std::string> madeBy; // the recipe of each placeable item
		for (const std::filesystem::path& file : found.files) {
			const std::string		 source = configFileName(file, folder);
			std::optional<RecipeDef> recipe = recipeFrom(file, source, m_problems);
			if (!recipe.has_value()) {
				continue;
			}
			resolveNames(*recipe, source, m_problems);
			const std::string defName = recipe->defName;
			for (const RecipeOutput& output : recipe->outputs) {
				if (!isPlaceable(output)) {
					continue;
				}
				if (const auto [other, isFirst] = madeBy.emplace(output.defName, defName); !isFirst) {
					m_problems.push_back(
						source + ": <RecipeDef defName=\"" + defName + "\"> makes \"" + output.defName + "\", as \"" + other->second +
						"\" does: a placeable item has one recipe"
					);
				}
			}
			if (!m_recipes.emplace(defName, std::move(*recipe)).second) {
				m_problems.push_back(source + ": <RecipeDef defName=\"" + defName + "\"> is declared in another file too");
			}
		}
		if (!m_problems.empty()) {
			m_recipes.clear();
			LOG_ERROR(Engine, "Recipes in %s have %zu problem(s)", folder.generic_string().c_str(), m_problems.size());
			return false;
		}

		for (const auto& [_, recipe] : m_recipes) {
			index(recipe);
		}
		LOG_INFO(Engine, "Loaded %zu recipes from %s", m_recipes.size(), folder.generic_string().c_str());
		return true;
	}

	void RecipeRegistry::index(const RecipeDef& recipe) {
		m_byStation[recipe.stationDefName].push_back(&recipe);
		if (recipe.innate) {
			m_innateRecipes.push_back(&recipe);
		}
		for (const RecipeOutput& output : recipe.outputs) {
			if (isPlaceable(output)) {
				m_byPlaceable.emplace(output.defName, &recipe);
			}
		}
	}

	void RecipeRegistry::clear() {
		m_recipes.clear();
		m_byStation.clear();
		m_innateRecipes.clear();
		m_byPlaceable.clear();
		m_problems.clear();
	}

	std::string RecipeRegistry::labelOf(const std::string& defName) const {
		const RecipeDef* recipe = getRecipe(defName);
		return recipe != nullptr && !recipe->label.empty() ? recipe->label : defName;
	}

	std::string RecipeRegistry::labelOf(const RecipeInput& input) {
		if (input.group.empty()) {
			return AssetRegistry::Get().labelOf(input.defName);
		}
		std::string words = "Any";
		bool		starts = true;
		for (const char letter : input.group) {
			if (letter == '-' || letter == '_') {
				starts = true;
				continue;
			}
			if (starts) {
				words += ' ';
			}
			words += starts ? static_cast<char>(std::toupper(static_cast<unsigned char>(letter))) : letter;
			starts = false;
		}
		return words;
	}

	const RecipeDef* RecipeRegistry::getRecipe(const std::string& defName) const {
		auto it = m_recipes.find(defName);
		if (it != m_recipes.end()) {
			return &it->second;
		}
		return nullptr;
	}

	const RecipeDef* RecipeRegistry::recipeMaking(const std::string& defName) const {
		const auto found = m_byPlaceable.find(defName);
		return found != m_byPlaceable.end() ? found->second : nullptr;
	}

	std::vector<const RecipeDef*> RecipeRegistry::getRecipesForStation(const std::string& stationDefName) const {
		auto it = m_byStation.find(stationDefName);
		if (it != m_byStation.end()) {
			return it->second;
		}
		return {};
	}

	std::vector<const RecipeDef*> RecipeRegistry::getAvailableRecipes(const std::unordered_set<uint32_t>& knownDefs) const {

		std::vector<const RecipeDef*> available;

		for (const auto& [name, recipe] : m_recipes) {
			if (recipe.inputsKnown([&](uint32_t item) { return knownDefs.contains(item); })) {
				available.push_back(&recipe);
			}
		}

		return available;
	}

	const std::vector<const RecipeDef*>& RecipeRegistry::getInnateRecipes() const {
		return m_innateRecipes;
	}

	std::vector<std::string> RecipeRegistry::getRecipeNames() const {
		std::vector<std::string> names;
		names.reserve(m_recipes.size());
		for (const auto& [name, _] : m_recipes) {
			names.push_back(name);
		}
		return names;
	}

	const std::unordered_map<std::string, RecipeDef>& RecipeRegistry::allRecipes() const {
		return m_recipes;
	}

	size_t RecipeRegistry::size() const {
		return m_recipes.size();
	}

	void RecipeRegistry::registerTestRecipe(RecipeDef recipe) {
		const std::string defName = recipe.defName;
		// What a test left undefined stays out of the ids; a load would refuse it.
		std::vector<std::string> undefined;
		resolveNames(recipe, "test recipe", undefined);
		auto [it, inserted] = m_recipes.emplace(defName, std::move(recipe));
		if (inserted) {
			index(it->second);
		}
	}

} // namespace assets
