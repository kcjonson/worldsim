#include "DecisionTrace.h"

#include "../GoalTaskRegistry.h"
#include "../World.h"
#include "Appearance.h"
#include "Colonist.h"

#include "assets/AssetRegistry.h"
#include "assets/RecipeRegistry.h"

#include <format>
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

		/// A need's option by the need's label: its level, then why it waits or how far its source is, then where what it uses
		/// comes from.
		std::string describeNeed(const World& world, const EvaluatedOption& option, std::string_view label) {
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
				text += std::format(" ({}m away)", static_cast<int>(option.distanceToTarget));
			} else if (option.targetPosition.has_value() && option.targetIsPlace) {
				text += " (using ground)";
			}
			const bool actionable = option.status == OptionStatus::Available || option.status == OptionStatus::Selected;
			if (actionable && *option.fromWhere != '\0') {
				text += std::format(" ({})", option.fromWhere);
			}
			return text;
		}

		/// An entry's own text for its option, its `{}` naming the source its query picked (a blocker, by its label) for an
		/// entry with a source query, else the thing the option's goal works on (a packaged thing, by its label), or "item"
		/// when that thing has no appearance.
		std::string entryText(const World& world, const assets::AssetRegistry& registry, const EvaluatedOption& option) {
			std::string		  text = option.reason;
			const std::size_t at = text.find("{}");
			if (at == std::string::npos) {
				return text;
			}
			if (option.namesSource) {
				text.replace(at, 2, labelOf(registry, option.targetDefNameId.value_or(0)));
				return text;
			}
			const GoalTask* goal = option.chainGoalId != 0 ? GoalTaskRegistry::Get().getGoal(option.chainGoalId) : nullptr;
			const auto*		appearance = goal != nullptr ? world.getComponent<Appearance>(goal->destinationEntity) : nullptr;
			text.replace(at, 2, appearance != nullptr ? registry.labelOf(appearance->defName) : std::string("item"));
			return text;
		}

		/// A chain option names its entry by the entry's label (the need, the work's category, the idle row's behavior). A
		/// need's reads as describeNeed words it; any other names its target when the target's definition has a label.
		std::string describeChain(const World& world, const assets::AssetRegistry& registry, const EvaluatedOption& option) {
			const bool needs = option.needsServed > 0 || option.status == OptionStatus::Satisfied;
			if (needs && option.status != OptionStatus::NoRowApplies) {
				return describeNeed(world, option, option.reason);
			}
			if (option.wholeReason) {
				return entryText(world, registry, option);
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
						text += std::format(" ({}, {}m away)", target, static_cast<int>(option.distanceToTarget));
					} else if (option.distanceToTarget > 0.0F) {
						text += std::format(" ({}m away)", static_cast<int>(option.distanceToTarget));
					}
					break;
			}
			return text;
		}

		std::string describeBase(const World& world, const EvaluatedOption& option) {
			const auto& registry = assets::AssetRegistry::Get();
			switch (option.taskType) {
				case TaskType::Haul: {
					const std::string item = labelOf(registry, option.haulItemDefNameId);
					return std::vformat(option.reason, std::make_format_args(item));
				}
				case TaskType::Harvest: {
					const std::string& source = labelOf(registry, option.targetDefNameId.value_or(0));
					const std::string& yield = labelOf(registry, option.harvestYieldDefNameId);
					std::string		   text = std::vformat(option.reason, std::make_format_args(source, yield));
					if (option.status == OptionStatus::Regrowing) {
						text += " (regrowing)";
					}
					return text;
				}
				case TaskType::Craft: {
					const std::string label = assets::RecipeRegistry::Get().labelOf(option.craftRecipeDefName);
					return std::vformat(option.reason, std::make_format_args(label));
				}
				case TaskType::None:
					break;
				case TaskType::Chain:
					return describeChain(world, registry, option);
			}
			return option.reason;
		}

	} // namespace

	std::string describeOption(const World& world, const EvaluatedOption& option) {
		std::string text = describeBase(world, option);
		// A need names its holder in place of where its source is; everything else adds it.
		const bool needNamesHolder = option.taskType == TaskType::Chain && option.needsServed > 0;
		if (option.status == OptionStatus::Reserved && !needNamesHolder) {
			const std::string holder = holderName(world, option);
			text += option.taskType == TaskType::Craft ? std::format(" (station in use by {})", holder) : std::format(" (reserved by {})", holder);
		}
		return text;
	}

} // namespace ecs
