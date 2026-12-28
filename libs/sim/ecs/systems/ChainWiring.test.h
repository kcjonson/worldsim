#pragma once

// A behavior library's chains resolved and wired into a test world's decision and actions, as GameScene wires them, and
// what a test asks of the chain a creature runs.

#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "MarkSystem.h"
#include "WorkHistorySystem.h"

#include "../ActionEntries.h"
#include "../ChainEntries.h"
#include "../ShippedConfig.test.h"
#include "../World.h"
#include "../components/Action.h"
#include "../components/Task.h"

#include <conditions/ConditionVocabulary.h>
#include <conditions/RowConditions.h>
#include <queries/Facts.h>
#include <queries/QueryEvaluator.h>

#include <assets/AssetRegistry.h>
#include <assets/Entries.h>
#include <assets/MemoryConfig.h>

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ecs::testing {

	/// What the decision and the actions read of a library's chains. Both hold it, so it outlives the world it is wired into.
	struct WiredChains {
		ChainEntries chains;
		// On the heap, so the evaluator's reference to them survives a move of this.
		std::unique_ptr<conditions::RowConditions> rowConditions = std::make_unique<conditions::RowConditions>();
		std::unique_ptr<queries::QueryEvaluator>   evaluator;
		std::vector<std::string>				   errors;

		/// `library`'s chains resolved against `actions` (and `thoughts`, which a `<think>` step names), its row conditions
		/// compiled against `vocabulary` and checked for the facts they read of a drawn target, and the query evaluator over
		/// them with `kinds` as the vocabulary's `<Kind>` declarations (the shipped ones unless given); `errors` holds what
		/// refused to resolve.
		[[nodiscard]] static WiredChains of(
			const assets::EntryLibrary&				  library,
			const ActionEntries&					  actions,
			const ThoughtTypes*						  thoughts,
			const conditions::ConditionVocabulary&	  vocabulary,
			std::span<const assets::ConditionKindDef> kinds = shippedKinds()
		) {
			WiredChains		 wired;
			ChainEntriesLoad chains = resolveChainEntries(library, actions, thoughts);
			wired.errors = std::move(chains.errors);
			wired.chains = std::move(chains.chains);
			conditions::RowConditionsLoad compiled = conditions::compileRowConditions(library, vocabulary);
			wired.errors.insert(wired.errors.end(), compiled.errors.begin(), compiled.errors.end());
			*wired.rowConditions = std::move(compiled.conditions);
			const std::vector<std::string> facts = queries::targetFactErrors(library, *wired.rowConditions, vocabulary, kinds);
			wired.errors.insert(wired.errors.end(), facts.begin(), facts.end());
			wired.evaluator = std::make_unique<queries::QueryEvaluator>(library, assets::AssetRegistry::Get(), kinds, *wired.rowConditions);
			return wired;
		}
	};

	/// `wired` into the world's AIDecisionSystem and its ActionSystem, each when one is registered, with the loaded memory
	/// config's sighting window, as GameScene wires them.
	inline void wireChains(World& world, const assets::EntryLibrary& library, WiredChains& wired, queries::RegrowthQuery regrowth = {}) {
		auto* ai = world.tryGetSystem<AIDecisionSystem>();
		if (auto* actions = world.tryGetSystem<ActionSystem>()) {
			ChainWiring wiring{
				.library = &library,
				.chains = &wired.chains,
				.evaluator = wired.evaluator.get(),
				.regrowth = std::move(regrowth),
				.recentSightingGameMinutes = assets::MemoryConfig::Get().recentSightingGameMinutes(),
			};
			if (ai != nullptr) {
				wiring.appendClaims = [ai](EntityID creature, const Task& task) { ai->appendClaims(creature, task); };
			}
			actions->setChains(std::move(wiring));
		}
		if (ai != nullptr) {
			ai->setChains(library, *wired.evaluator, *wired.rowConditions);
		}
		if (auto* marks = world.tryGetSystem<MarkSystem>()) {
			marks->setEntries(&library);
		}
		if (auto* workHistory = world.tryGetSystem<WorkHistorySystem>()) {
			workHistory->setEntries(&library);
		}
	}

	/// The one way a test starts a chain (2026-12-14-behavior-data-migration.md, Porting tests): the chain `chain` (its id in
	/// `library`) on `creature` at `step`, through the world's ActionSystem, with the rest of the option as `option` gives
	/// it. A chain the library lacks fails to start.
	inline ChainRun
	startChainAt(World& world, const assets::EntryLibrary& library, EntityID creature, std::string_view chain, uint8_t step, ChainStart option = {}) {
		option.chain = library.findChain(std::string(chain));
		option.step = step;
		foundation::Pcg32 draws = world.drawsFor(creature, DrawPurpose::Decision);
		return world.getSystem<ActionSystem>().startChain(creature, option, draws);
	}

	/// `task` holding the chain `chain` (its id in `library`) at its first step, with nothing run: for a test of a system
	/// that reads a task's chain without running it. A chain the library lacks leaves the task with none.
	[[nodiscard]] inline bool holdChain(Task& task, const assets::EntryLibrary& library, std::string_view chain) {
		const assets::EntryHandle<assets::ChainEntry> handle = library.findChain(std::string(chain));
		if (handle.index >= library.chains.size()) {
			return false;
		}
		task.chain.depth = 1;
		task.chain.frames[0] = {.chain = handle, .step = 0};
		return true;
	}

	/// The task runs the chain `chain` (its id in `library`) as its outermost chain, or as a chain it runs or fetches with
	/// now (a meal's `human/fetch_food`).
	[[nodiscard]] inline bool isRunning(const assets::EntryLibrary& library, const Task& task, std::string_view chain) {
		for (uint8_t depth = 0; depth < task.chain.depth; ++depth) {
			if (library.chains[task.chain.frames[depth].chain.index].id == chain) {
				return true;
			}
		}
		return false;
	}

	/// The action performing is the action entry `action`.
	[[nodiscard]] inline bool isPerforming(const Action& action, std::string_view entry) {
		return action.isActive() && action.values != nullptr && action.values->id == entry;
	}

} // namespace ecs::testing
