#include "DecisionTrace.h"

#include "../World.h"
#include "Appearance.h"
#include "Colonist.h"

#include "assets/AssetRegistry.h"
#include "assets/RecipeRegistry.h"

#include <format>

namespace ecs {

	namespace {

		/// A definition's label, or its name when it has none.
		const std::string& labelOf(const assets::AssetRegistry& registry, uint32_t defNameId) {
			const auto* def = registry.getDefinitionById(defNameId);
			return def != nullptr && !def->label.empty() ? def->label : registry.getDefName(defNameId);
		}

		/// Who holds a Reserved option's target, by name.
		std::string holderName(const World& world, const EvaluatedOption& option) {
			const auto* colonist = world.getComponent<Colonist>(option.reservedBy);
			return colonist != nullptr && !colonist->name.empty() ? colonist->name : "another colonist";
		}

		std::string describeNeed(const World& world, const EvaluatedOption& option) {
			std::string text = std::format("{} at {}%", needLabel(option.needType), static_cast<int>(option.needValue));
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
			} else if (option.targetPosition.has_value()) {
				text += " (using ground)";
			}
			const bool actionable = option.status == OptionStatus::Available || option.status == OptionStatus::Selected;
			if (actionable && *option.reason != '\0') {
				text += std::format(" ({})", option.reason);
			}
			return text;
		}

		/// A chain option names its entry by the entry's label (the need, the work's category, the idle row's behavior),
		/// a need's level, and its target.
		std::string describeChain(const assets::AssetRegistry& registry, const EvaluatedOption& option) {
			std::string text = option.reason;
			if (option.needsServed > 0) {
				text += std::format(" at {}%", static_cast<int>(option.needValue));
			}
			const std::string target = option.targetDefNameId.has_value() ? labelOf(registry, *option.targetDefNameId) : std::string();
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
				case TaskType::FulfillNeed:
					return option.gathersFood ? std::string(option.reason) : describeNeed(world, option);
				case TaskType::Haul:
					return std::vformat(option.reason, std::make_format_args(registry.getDefName(option.haulItemDefNameId)));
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
					const auto*		   recipe = assets::RecipeRegistry::Get().getRecipe(option.craftRecipeDefName);
					const std::string& label = recipe != nullptr ? recipe->label : option.craftRecipeDefName;
					return std::vformat(option.reason, std::make_format_args(label));
				}
				case TaskType::PlacePackaged: {
					const auto*		   appearance = world.getComponent<Appearance>(static_cast<EntityID>(option.placePackagedEntityId));
					static const std::string kUnknown = "item";
					const std::string& name = appearance != nullptr ? appearance->defName : kUnknown;
					return std::vformat(option.reason, std::make_format_args(name));
				}
				case TaskType::Build:
				case TaskType::Deconstruct:
				case TaskType::Wander:
				case TaskType::None:
					break;
				case TaskType::Chain:
					return describeChain(registry, option);
			}
			return option.reason;
		}

	} // namespace

	std::string describeOption(const World& world, const EvaluatedOption& option) {
		std::string text = describeBase(world, option);
		// A need names its holder in place of where its source is; everything else adds it.
		const bool needNamesHolder = option.taskType == TaskType::FulfillNeed && !option.gathersFood;
		if (option.status == OptionStatus::Reserved && !needNamesHolder) {
			const std::string holder = holderName(world, option);
			text += option.taskType == TaskType::Craft ? std::format(" (station in use by {})", holder) : std::format(" (reserved by {})", holder);
		}
		return text;
	}

} // namespace ecs
