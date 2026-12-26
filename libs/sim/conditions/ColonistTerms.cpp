#include "ColonistTerms.h"

#include "ConditionVocabulary.h"
#include "SymbolBindings.h"

#include <ecs/ActionEntries.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/InventoryMass.h>
#include <ecs/NeedLevels.h>
#include <ecs/Wearing.h>
#include <ecs/World.h>
#include <ecs/components/Action.h>
#include <ecs/components/Attributes.h>
#include <ecs/components/DecisionTrace.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/LowMood.h>
#include <ecs/components/Mood.h>
#include <ecs/components/Needs.h>
#include <ecs/components/Task.h>
#include <ecs/components/Traits.h>

#include <assets/AssetRegistry.h>
#include <assets/TraitRegistry.h>

#include <algorithm>
#include <memory>
#include <string_view>
#include <utility>

namespace conditions {

	namespace {

		using AttributeMember = float ecs::Attributes::*;

		/// The engine's names for `term`'s first parameter, added to its symbol set and bound to their values.
		/// The set is owned (assets::kOwnedSymbolSets), so these are all the names it holds.
		template <typename Value>
		std::shared_ptr<const SymbolBindings<Value>> bindEngineNames(
			ConditionVocabulary&								vocabulary,
			std::string_view									term,
			const std::vector<std::pair<std::string, Value>>& engineNames,
			std::vector<std::string>&							errors
		) {
			auto bindings = std::make_shared<SymbolBindings<Value>>();
			// A term the files never declared is refused once, by its provide.
			if (!vocabulary.findTerm(term).has_value()) {
				return bindings;
			}
			std::vector<std::string> names;
			for (const auto& [name, value] : engineNames) {
				names.push_back(name);
			}
			if (const std::optional<std::string> refused = vocabulary.addSymbols(term, 0, names)) {
				errors.push_back(*refused);
			}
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
			// Any need of his list, whatever behavior brings it, so an end on "an urgent need" names none of them. One the
			// player forbids him every way of meeting is left out: he can do nothing about it, and it would stay urgent.
			record(errors, vocabulary.provide("any_need_urgent", ValueType::Truth, {}, [](const TermCall& call) {
				const ecs::NeedsComponent* component = call.context.world.getComponent<ecs::NeedsComponent>(call.context.colonist);
				if (component == nullptr) {
					return TermValue::unknown();
				}
				const ecs::NeedMask forbidden = ecs::needsForbiddenTo(call.context.world, call.context.colonist);
				bool				urgent = false;
				for (std::size_t slot = 0; slot < component->all().size(); ++slot) {
					urgent = urgent || (component->at(slot).isUrgent() && (forbidden & ecs::slotBit(slot)) == 0);
				}
				return TermValue::fromTruth(urgent);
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

		/// What a current_task() name stands for: chains of the behavior library by index (sorted), matched by a running
		/// chain's id.
		struct TaskKinds {
			std::vector<uint32_t> chains;

			[[nodiscard]] bool matches(const ecs::Task& task) const {
				return task.chain.active() && std::ranges::binary_search(chains, task.chain.frames[0].chain.index);
			}
		};

		/// Each task group's kinds, from the chain ids it names; mistakes in a group are errors.
		std::vector<std::pair<std::string, TaskKinds>> taskGroups(
			const assets::ConditionConfig&						  config,
			const std::vector<std::pair<std::string, TaskKinds>>& named,
			std::vector<std::string>&							  errors
		) {
			std::vector<std::pair<std::string, TaskKinds>> groups;
			for (const assets::ConditionTaskGroupDef& group : config.taskGroups) {
				const std::string where = "task group '" + group.name + "'";
				if (const auto taken = std::ranges::find(named, group.name, &std::pair<std::string, TaskKinds>::first); taken != named.end()) {
					errors.push_back(where + ": its name is already a chain");
					continue;
				}
				TaskKinds kinds;
				for (const std::string& chainId : group.tasks) {
					const auto found = std::ranges::find(named, chainId, &std::pair<std::string, TaskKinds>::first);
					if (found == named.end()) {
						errors.push_back(where + ": no chain is called '" + chainId + "'");
						continue;
					}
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
			for (std::size_t chain = 0; chain < chainIds.size(); ++chain) {
				names.emplace_back(chainIds[chain], TaskKinds{.chains = {static_cast<uint32_t>(chain)}});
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
		/// hauls inputs for a craft goal: a chain whose root goal is a craft.
		bool isMidCraft(const ecs::Task& task) {
			const ecs::GoalTaskRegistry& goals = ecs::GoalTaskRegistry::Get();
			const uint64_t				 goalId = task.chain.active() ? task.chain.goal.rootGoalId : 0U;
			const ecs::GoalTask*		 root = goalId == 0 ? nullptr : goals.getGoal(goals.rootOf(goalId));
			return root != nullptr && root->type == ecs::GoalType::Craft;
		}

		void provideMidCraft(ConditionVocabulary& vocabulary, std::vector<std::string>& errors) {
			record(errors, vocabulary.provide("mid_craft", ValueType::Truth, {}, [](const TermCall& call) {
				const ecs::Task* task = call.context.world.getComponent<ecs::Task>(call.context.colonist);
				return task == nullptr ? TermValue::unknown() : TermValue::fromTruth(isMidCraft(*task));
			}));
		}

		void provideAsleep(ConditionVocabulary& vocabulary, std::vector<std::string>& errors) {
			record(errors, vocabulary.provide("asleep", ValueType::Truth, {}, [](const TermCall& call) {
				const ecs::Action* action = call.context.world.getComponent<ecs::Action>(call.context.colonist);
				return TermValue::fromTruth(action != nullptr && action->asleep());
			}));
		}

		void provideWearsGear(ConditionVocabulary& vocabulary, std::vector<std::string>& errors) {
			record(errors, vocabulary.provide("wears_gear", ValueType::Truth, {}, [](const TermCall& call) {
				const ecs::Inventory* inventory = call.context.world.getComponent<ecs::Inventory>(call.context.colonist);
				return TermValue::fromTruth(inventory != nullptr && std::ranges::any_of(inventory->worn, ecs::comesOffToSleep, &ecs::ItemStack::defName));
			}));
		}

		void provideBoundForSleep(ConditionVocabulary& vocabulary, std::vector<std::string>& errors) {
			record(errors, vocabulary.provide("bound_for_sleep", ValueType::Truth, {}, [](const TermCall& call) {
				const ecs::Task* task = call.context.world.getComponent<ecs::Task>(call.context.colonist);
				return TermValue::fromTruth(task != nullptr && task->boundForSleep);
			}));
		}

		/// The edible units in the pack and the hands, where an action that consumes takes them from (ecs::ActionSystem::heldEdibleUnit),
		/// less food an episode he is in took to set down: that is the episode's, going down where he stands if it ends.
		void provideCarriedFood(ConditionVocabulary& vocabulary, std::vector<std::string>& errors) {
			record(errors, vocabulary.provide("carried_food", ValueType::Number, {}, [](const TermCall& call) {
				const ecs::Inventory* inventory = call.context.world.getComponent<ecs::Inventory>(call.context.colonist);
				if (inventory == nullptr) {
					return TermValue::unknown();
				}
				const auto& registry = assets::AssetRegistry::Get();
				const auto* episode = call.context.world.getComponent<ecs::LowMoodEpisode>(call.context.colonist);
				uint64_t	units = 0;
				for (const std::string& food : registry.edibleItemNames()) {
					const uint32_t held = ecs::availableQuantity(*inventory, food);
					units += held - std::min(held, ecs::setAsideUnits(episode, registry.getDefNameId(food)));
				}
				return TermValue::fromNumber(static_cast<float>(units));
			}));
		}

		/// The mass of cargo, in kilograms, he can still carry: his carry capacity less what he carries, tools aside
		/// (ecs::carriedCargoMassKg).
		void providePackRoom(ConditionVocabulary& vocabulary, std::vector<std::string>& errors) {
			record(errors, vocabulary.provide("pack_room", ValueType::Number, {}, [](const TermCall& call) {
				const ecs::Inventory* inventory = call.context.world.getComponent<ecs::Inventory>(call.context.colonist);
				if (inventory == nullptr) {
					return TermValue::unknown();
				}
				const float carried = ecs::carriedCargoMassKg(*inventory, assets::AssetRegistry::Get());
				return TermValue::fromNumber(std::max(inventory->carryCapacityKg - carried, 0.0F));
			}));
		}

		/// How the colonist feels, 0 to 100 (ecs::Mood::value); Unknown for a creature with no mood.
		void provideMood(ConditionVocabulary& vocabulary, std::vector<std::string>& errors) {
			record(errors, vocabulary.provide("mood", ValueType::Number, {}, [](const TermCall& call) {
				const ecs::Mood* mood = call.context.world.getComponent<ecs::Mood>(call.context.colonist);
				return mood == nullptr ? TermValue::unknown() : TermValue::fromNumber(mood->value);
			}));
		}

	} // namespace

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
		provideAsleep(vocabulary, errors);
		provideWearsGear(vocabulary, errors);
		provideBoundForSleep(vocabulary, errors);
		provideCarriedFood(vocabulary, errors);
		providePackRoom(vocabulary, errors);
		provideMood(vocabulary, errors);
	}

} // namespace conditions
