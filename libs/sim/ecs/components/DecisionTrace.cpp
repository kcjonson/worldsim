#include "DecisionTrace.h"

#include "../GoalTaskRegistry.h"
#include "../WorkPriorities.h"
#include "../World.h"
#include "Appearance.h"
#include "Colonist.h"
#include "WorkQueue.h"

#include "assets/AssetRegistry.h"
#include "assets/RecipeRegistry.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <span>
#include <string_view>

namespace ecs {

	namespace {

		/// A definition's label by its id (AssetRegistry::labelOf).
		std::string labelOf(const assets::AssetRegistry& registry, uint32_t defNameId) {
			return registry.labelOf(registry.getDefName(defNameId));
		}

		/// Who holds a Reserved option's target, by name.
		std::string holderName(const World& world, const EvaluatedOption& option) {
			const auto* colonist = world.getComponent<Colonist>(option.reservedBy);
			return colonist != nullptr && !colonist->name.empty() ? colonist->name : "another colonist";
		}

		/// An option to eat (EvaluatedOption::fromWhere) is told by what he does, and how far off.
		std::string describeEating(const EvaluatedOption& option) {
			const std::string_view from = option.fromWhere;
			if (from == "from inventory") {
				return "Eating carried food";
			}
			std::string text = std::format("Eating {}", from == "harvest" ? "harvested food" : from);
			if (option.distanceToTarget > 0.0F) {
				text += std::format(" ({}m away)", std::lround(option.distanceToTarget));
			}
			return text;
		}

		/// A need's option by the need's label: its level, then why it waits or how far its source is. One to eat that can be
		/// done is told by the eating instead.
		std::string describeNeed(const World& world, const EvaluatedOption& option, std::string_view label) {
			const bool actionable = option.status == OptionStatus::Available || option.status == OptionStatus::Selected;
			if (actionable && *option.fromWhere != '\0') {
				return describeEating(option);
			}
			std::string text = std::format("{} at {}%", label, static_cast<int>(option.needValue));
			if (option.status == OptionStatus::NoSource && !option.targetPosition.has_value()) {
				text += " (no known source)";
			} else if (option.status == OptionStatus::Regrowing) {
				text += " (source regrowing)";
			} else if (option.status == OptionStatus::Reserved) {
				text += std::format("{} (reserved by {})", option.critical ? " (critical)" : "", holderName(world, option));
			} else if (option.critical) {
				text += " (critical)";
			} else if (option.status == OptionStatus::Satisfied) {
				text += " (satisfied)";
			} else if (option.distanceToTarget > 0.0F) {
				text += std::format(" ({}m away)", std::lround(option.distanceToTarget));
			} else if (option.targetPosition.has_value() && option.targetIsPlace) {
				text += " (using ground)";
			}
			return text;
		}

		/// An entry's own text for its option (workEntryText).
		std::string entryText(const World& world, const EvaluatedOption& option) {
			return workEntryText(
				world,
				option.reason,
				{.source = option.targetDefNameId.value_or(0), .item = option.chainItem, .goalId = option.chainGoalId, .namesSource = option.namesSource}
			);
		}

		/// A chain option names its entry by the entry's label (the need; the work, or the row its category names; the idle
		/// row's behavior). A need's reads as describeNeed words it; any other names its target when the target's definition
		/// has a label.
		std::string describeChain(const World& world, const assets::AssetRegistry& registry, const EvaluatedOption& option) {
			const bool needs = option.needsServed > 0 || option.status == OptionStatus::Satisfied;
			if (needs && option.status != OptionStatus::NoRowApplies) {
				return describeNeed(world, option, option.reason);
			}
			if (option.wholeReason) {
				return entryText(world, option);
			}
			std::string text = option.reason;
			if (option.needsServed > 0) {
				text += std::format(" at {}%", static_cast<int>(option.needValue));
			}
			const auto*		  definition = option.targetDefNameId.has_value() ? registry.getDefinitionById(*option.targetDefNameId) : nullptr;
			const std::string target = definition != nullptr ? definition->label : std::string();
			switch (option.status) {
				case OptionStatus::NoSource:
					text += target.empty() ? " (no known target)" : std::format(" ({} out of reach)", target);
					break;
				case OptionStatus::Regrowing:
					text += std::format(" ({} regrowing)", target);
					break;
				case OptionStatus::NoRoom:
					text += " (no room to carry)";
					break;
				case OptionStatus::NoRowApplies:
					text += option.critical ? " (critical) (no way to meet it now)" : " (no way to meet it now)";
					break;
				case OptionStatus::Reserved:
				case OptionStatus::Satisfied:
					break;
				case OptionStatus::Selected:
				case OptionStatus::Available:
					if (option.critical) {
						text += " (critical)";
					}
					if (!target.empty() && option.distanceToTarget > 0.0F) {
						text += std::format(" ({}, {}m away)", target, std::lround(option.distanceToTarget));
					} else if (option.distanceToTarget > 0.0F) {
						text += std::format(" ({}m away)", std::lround(option.distanceToTarget));
					}
					break;
			}
			return text;
		}

		/// `written` with each of `placeholders` in it given as `named` gives it. One pass, left to right: a name put in is
		/// never read for a placeholder again.
		template <typename Named>
		std::string fillIn(std::string_view written, std::span<const std::string_view> placeholders, const Named& named) {
			std::string text;
			std::size_t from = 0;
			while (from < written.size()) {
				const std::size_t open = written.find('{', from);
				if (open == std::string_view::npos) {
					break;
				}
				text.append(written, from, open - from);
				const auto placeholder = std::ranges::find_if(placeholders, [&](std::string_view candidate) {
					return written.substr(open).starts_with(candidate);
				});
				if (placeholder == placeholders.end()) {
					text.push_back('{');
					from = open + 1;
					continue;
				}
				text += named(*placeholder);
				from = open + placeholder->size();
			}
			if (from < written.size()) {
				text.append(written, from);
			}
			return text;
		}

		std::string describeBase(const World& world, const EvaluatedOption& option) {
			if (option.lowMoodLabel) {
				return lowMoodLabelText(option.reason, option.labelTarget);
			}
			return describeChain(world, assets::AssetRegistry::Get(), option);
		}

	} // namespace

	std::string lowMoodTargetName(const World& world, const ChainTarget& target) {
		const auto& registry = assets::AssetRegistry::Get();
		if (target.kind() == ChainTarget::Kind::StorageContainer && target.item != 0) {
			return labelOf(registry, target.item);
		}
		if (const auto* colonist = world.getComponent<Colonist>(target.entity()); colonist != nullptr && !colonist->name.empty()) {
			return colonist->name;
		}
		return labelOf(registry, target.defNameId);
	}

	std::string lowMoodLabelText(std::string_view label, const std::string* targetName) {
		const std::string_view placeholder = assets::kLowMoodLabelPlaceholders[0];
		std::string			   text(label);
		if (targetName == nullptr) {
			return text;
		}
		for (std::size_t at = text.find(placeholder); at != std::string::npos; at = text.find(placeholder, at + targetName->size())) {
			text.replace(at, placeholder.size(), *targetName);
		}
		return text;
	}

	NeedMask needsForbiddenTo(const World& world, EntityID colonist) {
		const auto* trace = world.getComponent<DecisionTrace>(colonist);
		if (trace == nullptr || trace->needsOff.needs == 0 || trace->needsOff.tableRevision != workPrioritiesRevision(world)) {
			return 0;
		}
		return trace->needsOff.needs;
	}

	std::string workEntryText(const World& world, std::string_view written, const WorkTextNames& names) {
		const auto& registry = assets::AssetRegistry::Get();
		const auto	source = [&] { return labelOf(registry, names.source); };
		const auto	named = [&](std::string_view placeholder) {
			if (placeholder == "{source}") {
				return source();
			}
			if (placeholder == "{item}") {
				return labelOf(registry, names.item);
			}
			if (names.namesSource) {
				return source();
			}
			const GoalTask* goal = names.goalId != 0 ? GoalTaskRegistry::Get().getGoal(names.goalId) : nullptr;
			// What a craft works on is its station's current job, by its recipe's label.
			if (goal != nullptr && goal->type == GoalType::Craft) {
				const auto*		   queue = world.getComponent<WorkQueue>(goal->destinationEntity);
				const CraftingJob* job = queue != nullptr ? queue->getNextJob() : nullptr;
				return job != nullptr ? assets::RecipeRegistry::Get().labelOf(job->recipeDefName) : std::string("item");
			}
			const auto* appearance = goal != nullptr ? world.getComponent<Appearance>(goal->destinationEntity) : nullptr;
			return appearance != nullptr ? registry.labelOf(appearance->defName) : std::string("item");
		};
		return fillIn(written, assets::kWorkTextPlaceholders, named);
	}

	std::string taskReason(const assets::EntryLibrary& library, const Task& task) {
		const ChainProgress& chain = task.chain;
		const bool bringsIn = chain.active() && chain.entryKind == ChainEntryKind::Work && chain.goal.stocks && (chain.goodsTaken || chain.goal.carried);
		if (!bringsIn || task.load.empty()) {
			return task.reason;
		}
		const auto carryIn = std::ranges::find_if(library.work, &assets::WorkEntry::sourceCarried);
		if (carryIn == library.work.end()) {
			return task.reason;
		}
		const auto row = std::ranges::find(carryIn->rootTexts, assets::WorkRoot::Storage, &assets::WorkRootText::root);
		if (row == carryIn->rootTexts.end()) {
			return task.reason;
		}
		const std::string& written = task.load.size() == 1 ? row->twoKinds : row->moreKinds;
		if (written.empty()) {
			return task.reason;
		}
		const auto& registry = assets::AssetRegistry::Get();
		return fillIn(written, assets::kLoadTextPlaceholders, [&](std::string_view placeholder) {
			return placeholder == "{item}"	  ? labelOf(registry, chain.goal.item)
				   : placeholder == "{other}" ? labelOf(registry, task.load.front().itemDefNameId)
											  : std::to_string(task.load.size());
		});
	}

	std::string describeOption(const World& world, const EvaluatedOption& option) {
		std::string text = describeBase(world, option);
		// A need names its holder in place of where its source is; everything else adds it.
		if (option.status == OptionStatus::Reserved && option.needsServed == 0) {
			const std::string holder = holderName(world, option);
			text += option.stationInUse ? std::format(" (station in use by {})", holder) : std::format(" (reserved by {})", holder);
		}
		return text;
	}

} // namespace ecs
