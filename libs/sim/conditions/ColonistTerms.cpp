#include "ColonistTerms.h"

#include "ConditionVocabulary.h"
#include "SymbolBindings.h"

#include <ecs/GoalTaskRegistry.h>
#include <ecs/NeedLevels.h>
#include <ecs/World.h>
#include <ecs/components/Attributes.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Needs.h>
#include <ecs/components/Task.h>
#include <ecs/components/Traits.h>

#include <assets/AssetRegistry.h>
#include <assets/TraitRegistry.h>
#include <assets/WorkConfig.h>

#include <algorithm>
#include <cctype>
#include <limits>
#include <memory>
#include <string_view>
#include <utility>

namespace conditions {

	namespace {

		using AttributeMember = float ecs::Attributes::*;

		/// One bit per TaskType: the task types a current_task() name stands for.
		using TaskMask = uint16_t;
		static_assert(
			static_cast<unsigned>(ecs::TaskType::Chain) < std::numeric_limits<TaskMask>::digits,
			"TaskMask has a bit for every TaskType"
		);
		// Every task type but Chain has a name: a running chain matches no task type name.
		static_assert(
			assets::kTaskTypeNames.size() + 1 == static_cast<std::size_t>(ecs::TaskType::Chain),
			"a name for every TaskType but Chain"
		);

		/// The engine's names for `term`'s first parameter, added to its symbol set and bound to their values.
		/// The set is owned (assets::kOwnedSymbolSets), so these are all the names it holds.
		template <typename Value>
		std::shared_ptr<const SymbolBindings<Value>> bindEngineNames(
			ConditionVocabulary&								vocabulary,
			std::string_view									term,
			const std::vector<std::pair<std::string, Value>>& engineNames,
			std::vector<std::string>&							errors
		) {
			std::vector<std::string> names;
			for (const auto& [name, value] : engineNames) {
				names.push_back(name);
			}
			if (const std::optional<std::string> refused = vocabulary.addSymbols(term, 0, names)) {
				errors.push_back(*refused);
			}
			auto bindings = std::make_shared<SymbolBindings<Value>>();
			for (const DeclaredSymbol& symbol : vocabulary.parameterSymbols(term, 0)) {
				const auto found = std::ranges::find(engineNames, symbol.name, &std::pair<std::string, Value>::first);
				if (found != engineNames.end()) {
					bindings->bind(symbol.id, found->second);
				}
			}
			return bindings;
		}

		std::vector<std::pair<std::string, AttributeMember>> engineAttributes() {
			std::vector<std::pair<std::string, AttributeMember>> attributes;
			for (const ecs::AttributeField& field : ecs::kAttributeFields) {
				attributes.emplace_back(std::string(field.id), field.value);
			}
			return attributes;
		}

		TaskMask maskOf(ecs::TaskType type) {
			return static_cast<TaskMask>(1U << static_cast<unsigned>(type));
		}

		std::vector<std::pair<std::string, TaskMask>> engineTaskTypes() {
			std::vector<std::pair<std::string, TaskMask>> types;
			for (std::size_t index = 0; index < assets::kTaskTypeNames.size(); ++index) {
				types.emplace_back(conditionName(assets::kTaskTypeNames[index]), maskOf(static_cast<ecs::TaskType>(index + 1)));
			}
			return types;
		}

		void record(std::vector<std::string>& errors, std::optional<std::string> refused) {
			if (refused.has_value()) {
				errors.push_back(std::move(*refused));
			}
		}

		/// need(id) and seeking(id) take every need id of the behavior library, bound to its interned id, which a colonist's
		/// need list resolves to its slot (ecs::NeedSlots); a colonist without that need reads unknown. need is the level,
		/// seeking whether it is below the need's seek level.
		void provideNeed(ConditionVocabulary& vocabulary, std::span<const std::string> needIds, std::vector<std::string>& errors) {
			std::vector<std::pair<std::string, assets::NeedId>> names;
			for (std::size_t index = 0; index < needIds.size(); ++index) {
				names.emplace_back(needIds[index], assets::NeedId{static_cast<uint16_t>(index)});
			}
			auto needs = bindEngineNames(vocabulary, assets::kNeedSymbols, names, errors);
			auto slots = std::make_shared<ecs::NeedSlots>();
			slots->wire(std::vector<std::string>(needIds.begin(), needIds.end()));
			const auto needOf = [needs, slots](const TermCall& call) -> const ecs::Need* {
				const assets::NeedId*	   needId = needs->find(call.arguments[0].symbol());
				const ecs::NeedsComponent* component = call.context.world.getComponent<ecs::NeedsComponent>(call.context.colonist);
				const uint8_t			   slot = needId != nullptr && component != nullptr ? slots->slotOf(*component, *needId) : ecs::kNoNeedSlot;
				return slot != ecs::kNoNeedSlot ? &component->at(slot) : nullptr;
			};
			record(errors, vocabulary.provide("need", ValueType::Number, {ValueType::Symbol}, [needOf](const TermCall& call) {
				const ecs::Need* need = needOf(call);
				return need != nullptr ? TermValue::fromNumber(need->value) : TermValue::unknown();
			}));
			record(errors, vocabulary.provide("seeking", ValueType::Truth, {ValueType::Symbol}, [needOf](const TermCall& call) {
				const ecs::Need* need = needOf(call);
				return need != nullptr ? TermValue::fromTruth(need->needsAttention()) : TermValue::unknown();
			}));
		}

		void provideAttribute(ConditionVocabulary& vocabulary, std::vector<std::string>& errors) {
			auto attributes = bindEngineNames(vocabulary, assets::kAttributeSymbols, engineAttributes(), errors);
			record(errors, vocabulary.provide("attribute", ValueType::Number, {ValueType::Symbol}, [attributes](const TermCall& call) {
				const AttributeMember* field = attributes->find(call.arguments[0].symbol());
				const ecs::Attributes* component = call.context.world.getComponent<ecs::Attributes>(call.context.colonist);
				if (field == nullptr || component == nullptr) {
					return TermValue::unknown();
				}
				return TermValue::fromNumber(component->*(*field));
			}));
		}

		void provideTrait(ConditionVocabulary& vocabulary, const assets::TraitRegistry& registry, std::vector<std::string>& errors) {
			std::vector<std::pair<std::string, std::string>> ids;
			for (const assets::TraitDef& trait : registry.traits()) {
				ids.emplace_back(trait.id, trait.id);
			}
			auto traits = bindEngineNames(vocabulary, assets::kTraitSymbols, ids, errors);
			record(errors, vocabulary.provide("trait", ValueType::Truth, {ValueType::Symbol}, [traits](const TermCall& call) {
				const std::string* id = traits->find(call.arguments[0].symbol());
				const ecs::Traits* component = call.context.world.getComponent<ecs::Traits>(call.context.colonist);
				if (id == nullptr || component == nullptr) {
					return TermValue::unknown();
				}
				return TermValue::fromTruth(std::ranges::find(component->ids, *id) != component->ids.end());
			}));
		}

		/// What a current_task() name stands for: task types, and chains of the behavior library by index (sorted). A
		/// running chain matches by its chain id, never by a task type name.
		struct TaskKinds {
			TaskMask			  mask = 0;
			std::vector<uint32_t> chains;

			[[nodiscard]] bool matches(const ecs::Task& task) const {
				if (task.type == ecs::TaskType::Chain) {
					return task.chain.active() && std::ranges::binary_search(chains, task.chain.frames[0].chain.index);
				}
				return (mask & maskOf(task.type)) != 0;
			}
		};

		/// Each task group's kinds, from the engine task types and the chain ids it names; mistakes in a group are errors.
		std::vector<std::pair<std::string, TaskKinds>> taskGroups(
			const assets::ConditionConfig&						  config,
			const std::vector<std::pair<std::string, TaskKinds>>& named,
			std::vector<std::string>&							  errors
		) {
			std::vector<std::pair<std::string, TaskKinds>> groups;
			for (const assets::ConditionTaskGroupDef& group : config.taskGroups) {
				const std::string where = "task group '" + group.name + "'";
				if (const auto taken = std::ranges::find(named, group.name, &std::pair<std::string, TaskKinds>::first); taken != named.end()) {
					errors.push_back(where + (taken->second.chains.empty() ? ": its name is already a task type" : ": its name is already a chain"));
					continue;
				}
				TaskKinds kinds;
				for (const std::string& task : group.tasks) {
					const auto found = std::ranges::find(named, task, &std::pair<std::string, TaskKinds>::first);
					if (found == named.end()) {
						errors.push_back(where + ": the sim has no task type '" + task + "'");
						continue;
					}
					kinds.mask |= found->second.mask;
					kinds.chains.insert(kinds.chains.end(), found->second.chains.begin(), found->second.chains.end());
				}
				std::ranges::sort(kinds.chains);
				groups.emplace_back(group.name, std::move(kinds));
			}
			return groups;
		}

		void provideCurrentTask(
			ConditionVocabulary&		   vocabulary,
			const assets::ConditionConfig& config,
			std::span<const std::string>   chainIds,
			std::vector<std::string>&	   errors
		) {
			std::vector<std::pair<std::string, TaskKinds>> names;
			for (const auto& [name, mask] : engineTaskTypes()) {
				names.emplace_back(name, TaskKinds{.mask = mask, .chains = {}});
			}
			for (std::size_t chain = 0; chain < chainIds.size(); ++chain) {
				names.emplace_back(chainIds[chain], TaskKinds{.mask = 0, .chains = {static_cast<uint32_t>(chain)}});
			}
			std::vector<std::pair<std::string, TaskKinds>> groups = taskGroups(config, names, errors);
			names.insert(names.end(), std::make_move_iterator(groups.begin()), std::make_move_iterator(groups.end()));
			auto kinds = bindEngineNames(vocabulary, "current_task", names, errors);
			record(errors, vocabulary.provide("current_task", ValueType::Truth, {ValueType::Symbol}, [kinds](const TermCall& call) {
				const TaskKinds* named = kinds->find(call.arguments[0].symbol());
				const ecs::Task* task = call.context.world.getComponent<ecs::Task>(call.context.colonist);
				if (named == nullptr || task == nullptr) {
					return TermValue::unknown();
				}
				return TermValue::fromTruth(named->matches(*task));
			}));
		}

		/// A craft is under way while the colonist works its recipe at the station, and while he harvests or
		/// hauls inputs for a craft goal.
		bool isMidCraft(const ecs::Task& task) {
			const auto servesCraft = [](uint64_t goalId) {
				const ecs::GoalTaskRegistry& goals = ecs::GoalTaskRegistry::Get();
				const ecs::GoalTask*		 root = goalId == 0 ? nullptr : goals.getGoal(goals.rootOf(goalId));
				return root != nullptr && root->type == ecs::GoalType::Craft;
			};
			switch (task.type) {
				case ecs::TaskType::Craft:
					return !task.craftRecipeDefName.empty();
				case ecs::TaskType::Haul:
					return servesCraft(task.haulGoalId);
				case ecs::TaskType::Harvest:
					return servesCraft(task.harvestGoalId);
				case ecs::TaskType::Chain:
					return servesCraft(task.chain.goal.rootGoalId);
				default:
					return false;
			}
		}

		void provideMidCraft(ConditionVocabulary& vocabulary, std::vector<std::string>& errors) {
			record(errors, vocabulary.provide("mid_craft", ValueType::Truth, {}, [](const TermCall& call) {
				const ecs::Task* task = call.context.world.getComponent<ecs::Task>(call.context.colonist);
				return task == nullptr ? TermValue::unknown() : TermValue::fromTruth(isMidCraft(*task));
			}));
		}

		/// The edible units in the pack, where an action that consumes takes them from (ecs::ActionSystem::heldEdibleUnit).
		void provideCarriedFood(ConditionVocabulary& vocabulary, std::vector<std::string>& errors) {
			record(errors, vocabulary.provide("carried_food", ValueType::Number, {}, [](const TermCall& call) {
				const ecs::Inventory* inventory = call.context.world.getComponent<ecs::Inventory>(call.context.colonist);
				if (inventory == nullptr) {
					return TermValue::unknown();
				}
				uint64_t units = 0;
				for (const std::string& food : assets::AssetRegistry::Get().edibleItemNames()) {
					units += inventory->getQuantity(food);
				}
				return TermValue::fromNumber(static_cast<float>(units));
			}));
		}

	} // namespace

	std::string conditionName(std::string_view engineName) {
		std::string name;
		for (const char character : engineName) {
			const bool upper = std::isupper(static_cast<unsigned char>(character)) != 0;
			if ((character == ' ' || upper) && !name.empty() && name.back() != '_') {
				name += '_';
			}
			if (character != ' ') {
				name += static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
			}
		}
		return name;
	}

	void provideColonistTerms(
		ConditionVocabulary&		   vocabulary,
		const assets::ConditionConfig& config,
		const assets::TraitRegistry&   traits,
		std::span<const std::string>   chainIds,
		std::span<const std::string>   needIds,
		std::vector<std::string>&	   errors
	) {
		provideNeed(vocabulary, needIds, errors);
		provideAttribute(vocabulary, errors);
		provideTrait(vocabulary, traits, errors);
		provideCurrentTask(vocabulary, config, chainIds, errors);
		provideMidCraft(vocabulary, errors);
		provideCarriedFood(vocabulary, errors);
	}

} // namespace conditions
