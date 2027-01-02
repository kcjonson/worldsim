#include "ActionEntries.h"

#include <assets/AssetRegistry.h>

#include <algorithm>
#include <optional>
#include <string_view>
#include <variant>

namespace ecs {

	namespace {

		/// The effect besides `<restore>` and `<spawn>` a row performs, which can take nothing (all but `<work>`, `<till>`, and `<sow>`).
		enum class Performs : uint8_t { Nothing, Consume, Take, Put, Craft, Install, Kill, Wear, Undress, Work, Strip };

		using assets::ActionDuration;
		using assets::CapabilityType;
		using assets::Pays;

		constexpr std::size_t factIndex(std::string_view name) {
			for (std::size_t index = 0; index < assets::kFacts.size(); ++index) {
				if (assets::kFacts[index].name == name) {
					return index;
				}
			}
			return assets::kFacts.size();
		}

		constexpr std::size_t kSleepQualityFact = factIndex("sleep_quality");
		static_assert(kSleepQualityFact < assets::kFacts.size(), "the sim provides the sleep_quality fact");

		/// Each effect row's element, in `assets::EffectRow`'s order.
		constexpr std::array<const char*, 15> kEffectElements =
			{"restore", "consume", "take", "put", "work", "craft", "spawn", "install", "damage", "kill", "wear", "undress", "till", "sow", "reap"};
		static_assert(kEffectElements.size() == std::variant_size_v<assets::EffectRow>, "an element for every effect");

		/// The capabilities whose things need components a `<spawn>` on the ground does not build.
		constexpr std::array<CapabilityType, 3> kBuiltCapabilities =
			{CapabilityType::Harvestable, CapabilityType::Craftable, CapabilityType::Storage};

		[[nodiscard]] std::string_view shortOf(std::string_view id) {
			const std::size_t slash = id.rfind('/');
			return slash == std::string_view::npos ? id : id.substr(slash + 1);
		}

		[[nodiscard]] Performs performedBy(const assets::EffectRow& row) {
			if (std::holds_alternative<assets::ConsumeEffect>(row)) {
				return Performs::Consume;
			}
			if (std::holds_alternative<assets::TakeEffect>(row)) {
				return Performs::Take;
			}
			if (std::holds_alternative<assets::PutEffect>(row)) {
				return Performs::Put;
			}
			if (std::holds_alternative<assets::CraftEffect>(row)) {
				return Performs::Craft;
			}
			if (std::holds_alternative<assets::InstallEffect>(row)) {
				return Performs::Install;
			}
			if (std::holds_alternative<assets::KillEffect>(row)) {
				return Performs::Kill;
			}
			if (std::holds_alternative<assets::WearEffect>(row)) {
				return Performs::Wear;
			}
			if (std::holds_alternative<assets::UndressEffect>(row)) {
				return Performs::Undress;
			}
			if (std::holds_alternative<assets::WorkEffect>(row)) {
				return Performs::Work;
			}
			if (std::holds_alternative<assets::TillEffect>(row) || std::holds_alternative<assets::SowEffect>(row) ||
				std::holds_alternative<assets::ReapEffect>(row)) {
				return Performs::Strip;
			}
			return Performs::Nothing;
		}

		/// A row that can take nothing, which stops the rows after it and leaves the action unfinished.
		[[nodiscard]] bool canFail(const assets::EffectRow& row) {
			const Performs performs = performedBy(row);
			return performs != Performs::Nothing && performs != Performs::Work && performs != Performs::Strip;
		}

		[[nodiscard]] std::string whereOf(const assets::ActionEntry& entry) {
			return entry.file + ": <" + (entry.group ? "actionGroup" : "action") + " id=\"" + std::string(shortOf(entry.id)) + "\">";
		}

		/// The capabilities of `def` a ground spawn does not build the components of, by name; empty when it has none,
		/// or the asset registry does not hold it.
		[[nodiscard]] std::vector<std::string> capabilitiesNeedingComponents(const std::string& def) {
			const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			std::vector<std::string>	 found;
			if (registry.getDefinition(def) == nullptr) {
				return found;
			}
			const uint32_t id = registry.getDefNameId(def);
			for (const CapabilityType capability : kBuiltCapabilities) {
				if (registry.hasCapability(id, capability)) {
					found.emplace_back(assets::capabilityName(capability));
				}
			}
			return found;
		}

		/// `row` as the engine applies it; none for a `<damage>`. A row's need is one some behavior or creature brings (the
		/// loader refuses any other).
		[[nodiscard]] std::optional<EffectRow> resolveRow(const assets::EffectRow& row) {
			if (const auto* restore = std::get_if<assets::RestoreEffect>(&row)) {
				return RestoreRow{
					.need = restore->need,
					.onTarget = restore->onTarget,
					.amount = restore->from ? restore->scale : restore->amount.value_or(0.0F),
					.fromNutrition = restore->from.has_value(),
					.bySleepQuality = restore->scaleBy.has_value() && restore->scaleBy->fact == kSleepQualityFact,
					.seconds = restore->seconds.value_or(0.0F),
					.upTo = restore->upTo.value_or(0.0F)
				};
			}
			if (const auto* consume = std::get_if<assets::ConsumeEffect>(&row)) {
				ConsumeRow resolved{.capability = consume->capability, .count = static_cast<uint32_t>(consume->count)};
				if (consume->upTo) {
					resolved.seconds = *consume->seconds;
					resolved.upTo = *consume->upTo;
					resolved.need = *consume->need;
				}
				return resolved;
			}
			if (std::holds_alternative<assets::TakeEffect>(row)) {
				return TakeRow{};
			}
			if (std::holds_alternative<assets::PutEffect>(row)) {
				return PutRow{};
			}
			if (const auto* work = std::get_if<assets::WorkEffect>(&row)) {
				return WorkRow{.skill = work->rate, .down = work->direction == assets::WorkDirection::Down};
			}
			if (std::holds_alternative<assets::CraftEffect>(row)) {
				return CraftRow{};
			}
			if (const auto* spawn = std::get_if<assets::SpawnEffect>(&row)) {
				return SpawnRow{.def = spawn->def, .intoHands = spawn->intoHands, .unlessAt = spawn->unlessAt};
			}
			if (std::holds_alternative<assets::InstallEffect>(row)) {
				return InstallRow{};
			}
			if (std::holds_alternative<assets::KillEffect>(row)) {
				return KillRow{};
			}
			if (std::holds_alternative<assets::WearEffect>(row)) {
				return WearRow{};
			}
			if (const auto* undress = std::get_if<assets::UndressEffect>(&row)) {
				return UndressRow{.gear = undress->gear};
			}
			if (const auto* till = std::get_if<assets::TillEffect>(&row)) {
				return StripRow{
					.work = fields::StripWork::Till,
					.squareMetersPerHour = till->squareMetersPerHour,
					.stubbleSquareMetersPerHour = till->stubbleSquareMetersPerHour,
					.skill = till->skill
				};
			}
			if (const auto* sow = std::get_if<assets::SowEffect>(&row)) {
				return StripRow{.work = fields::StripWork::Sow, .squareMetersPerHour = sow->squareMetersPerHour, .skill = sow->skill};
			}
			if (const auto* reap = std::get_if<assets::ReapEffect>(&row)) {
				return StripRow{.work = fields::StripWork::Reap, .squareMetersPerHour = reap->squareMetersPerHour, .skill = reap->skill};
			}
			return std::nullopt;
		}

		/// The bound an effect row sets on its action: none for a row that pays once.
		[[nodiscard]] ActionBound boundOf(const EffectRow& row) {
			if (std::holds_alternative<WorkRow>(row)) {
				return ActionBound::Work;
			}
			if (std::holds_alternative<StripRow>(row)) {
				return ActionBound::Strip;
			}
			if (const auto* restore = std::get_if<RestoreRow>(&row); restore != nullptr && restore->seconds > 0.0F) {
				return ActionBound::Restore;
			}
			if (const auto* consume = std::get_if<ConsumeRow>(&row); consume != nullptr && consume->seconds > 0.0F) {
				return ActionBound::Consume;
			}
			return ActionBound::None;
		}

		/// What every action entry has, read as written: its timing, hands, payout, and effect rows.
		void readCommon(const assets::ActionEntry& entry, ActionValues& values) {
			values.id = entry.id;
			values.label = entry.label;
			values.duration = entry.duration;
			values.seconds = entry.seconds;
			values.interruptable = entry.interruptable;
			values.freeHands = entry.hands == assets::Hands::Free;
			values.pays = entry.pays;
			values.curve = entry.curve;
			values.asleep = entry.asleep;
			values.holdsTarget = entry.holdsTarget;
			values.motion = entry.motion;
			if (entry.duration == ActionDuration::FromDurability) {
				values.skill = entry.skill;
			}
			for (const assets::EffectRow& row : entry.effects) {
				std::optional<EffectRow> resolved = resolveRow(row);
				if (!resolved) {
					continue;
				}
				const auto index = static_cast<uint8_t>(values.effects.size());
				if (const auto* work = std::get_if<WorkRow>(&*resolved)) {
					values.skill = work->skill;
				} else if (const auto* strip = std::get_if<StripRow>(&*resolved)) {
					values.skill = strip->skill;
				}
				if (const ActionBound bound = boundOf(*resolved); bound != ActionBound::None && values.bound == ActionBound::None) {
					values.bound = bound;
					values.boundRow = index;
				}
				if (const auto* restore = std::get_if<RestoreRow>(&*resolved);
					restore != nullptr && restore->amount > 0.0F && values.primaryRow == kNoRow) {
					values.primaryRow = index;
				}
				values.effects.push_back(std::move(*resolved));
			}
		}

		/// A craft makes its station's job and nothing else: it is not sleep, its station is its chain's, and it has no
		/// other effect. Its paying along the engine refuses already, since its `<craft>` can take nothing.
		void checkCraftShape(const assets::ActionEntry& entry, const std::string& where, std::vector<std::string>& errors) {
			if (entry.asleep) {
				errors.push_back(where + " asleep must be left out; the sim's Craft action is not sleep");
			}
			if (entry.on) {
				errors.push_back(where + " on must be left out; the sim's Craft action is chosen by no target");
			}
			bool paying = false;
			for (std::size_t index = 0; index < entry.effects.size(); ++index) {
				const assets::EffectRow& row = entry.effects[index];
				const std::string effect = where + " effect " + std::to_string(index + 1) + " <" + kEffectElements[row.index()] + ">";
				// A row that can take nothing written after a restore or spawn, and a damage, are the engine's errors to report.
				const bool engineRefusesOrder = canFail(row) && paying;
				const bool pays = std::holds_alternative<assets::RestoreEffect>(row) || std::holds_alternative<assets::SpawnEffect>(row);
				paying = paying || pays;
				if (std::holds_alternative<assets::DamageEffect>(row)) {
					continue;
				}
				if (pays || (performedBy(row) != Performs::Craft && !engineRefusesOrder)) {
					errors.push_back(effect + " is not an effect the sim's Craft action performs");
				}
			}
		}

		/// The engine's rules for one action entry.
		void checkEngineRules(const assets::ActionEntry& entry, std::vector<std::string>& errors) {
			const std::string		   where = whereOf(entry);
			const bool				   fixedAlong = entry.duration != ActionDuration::OpenEnded && entry.pays == Pays::Along;
			const char*				   paying = nullptr;
			std::size_t				   bounds = 0;
			std::size_t				   crafts = 0;
			bool					   fromNutrition = false;
			std::optional<std::string> countedConsume;
			// A craft makes the station's current job, so its time is that job's work amount.
			const bool makesJob =
				std::ranges::any_of(entry.effects, [](const assets::EffectRow& row) { return std::holds_alternative<assets::CraftEffect>(row); });
			if (makesJob && entry.duration != ActionDuration::FromJob) {
				errors.push_back(where + " takes a duration from the job's work amount (workFrom=\"job\") in the sim's Craft action");
			}
			for (std::size_t index = 0; index < entry.effects.size(); ++index) {
				const assets::EffectRow& row = entry.effects[index];
				const char*				 element = kEffectElements[row.index()];
				const std::string		 effect = where + " effect " + std::to_string(index + 1) + " <" + element + ">";
				if (const auto* restore = std::get_if<assets::RestoreEffect>(&row)) {
					paying = paying != nullptr ? paying : "restore";
					fromNutrition = fromNutrition || restore->from.has_value();
					if (restore->scaleBy && restore->scaleBy->fact != kSleepQualityFact) {
						errors.push_back(
							effect + " scaleBy must be sleep_quality, the one fact of a target the engine scales an action by"
						);
					} else if (restore->upTo && restore->amount.value_or(0.0F) == 0.0F) {
						errors.push_back(effect + " amount must not be 0; an open-ended restore moves its need toward upTo");
					}
				} else if (const auto* spawn = std::get_if<assets::SpawnEffect>(&row)) {
					paying = paying != nullptr ? paying : "spawn";
					if (const std::vector<std::string> built =
							spawn->intoHands ? std::vector<std::string>{} : capabilitiesNeedingComponents(spawn->def);
						!built.empty()) {
						std::string names;
						for (const std::string& name : built) {
							names += (names.empty() ? "" : ", ") + name;
						}
						errors.push_back(
							effect + " def \"" + spawn->def + "\" is " + names +
							", whose components a spawn on the ground does not build; it spawns only a definition that is none of "
							"harvestable, craftable, and storage"
						);
					}
				} else if (std::holds_alternative<assets::DamageEffect>(row)) {
					errors.push_back(effect + " lowers a condition, which nothing in the sim has");
				} else if (canFail(row) && paying != nullptr) {
					errors.push_back(
						effect + " comes after a <" + paying +
						">; a row that can take nothing is written before every <restore> and <spawn>"
					);
				} else if (canFail(row) && fixedAlong) {
					errors.push_back(effect + " can take nothing, so its action cannot pay along; give it pays=\"end\"");
				} else if (const auto* consume = std::get_if<assets::ConsumeEffect>(&row)) {
					if (consume->capability != CapabilityType::Edible) {
						errors.push_back(effect + " capability must be edible, the one capability the engine finds held units of");
					} else if (consume->count != 1) {
						countedConsume = effect;
					}
				} else if (std::holds_alternative<assets::CraftEffect>(row) && ++crafts > 1) {
					// One craft makes one unit of the job.
					errors.push_back(effect + " is a second <craft>; the sim's Craft action performs one");
				}
				if (const std::optional<EffectRow> resolved = resolveRow(row);
					resolved && boundOf(*resolved) != ActionBound::None && ++bounds > 1) {
					errors.push_back(effect + " is a second bound; an open-ended action runs until one");
				}
			}
			if (fromNutrition && countedConsume) {
				errors.push_back(*countedConsume + " count must be 1; a restore from nutrition credits one unit's");
			}
			if (makesJob) {
				checkCraftShape(entry, where, errors);
			}
		}

	} // namespace

	ActionValuesLoad resolveAction(const assets::EntryLibrary& library, assets::EntryHandle<assets::ActionEntry> action) {
		ActionValuesLoad		   load;
		const assets::ActionEntry& entry = library.actions[action.index];
		if (entry.group) {
			load.errors.push_back(whereOf(entry) + " is an action group; the engine performs one action");
			return load;
		}
		load.values.entry = action;
		readCommon(entry, load.values);
		checkEngineRules(entry, load.errors);
		return load;
	}

	ActionEntriesLoad resolveActionEntries(const assets::EntryLibrary& library) {
		ActionEntriesLoad load;
		load.actions.entries.reserve(library.actions.size());
		for (uint32_t index = 0; index < library.actions.size(); ++index) {
			const assets::ActionEntry& entry = library.actions[index];
			if (entry.group) {
				load.actions.entries.emplace_back();
				continue;
			}
			ActionValuesLoad resolved = resolveAction(library, {index});
			load.errors.insert(load.errors.end(), resolved.errors.begin(), resolved.errors.end());
			load.actions.entries.push_back(std::move(resolved.values));
		}
		load.actions.groundSleepQuality = library.factTuning[kSleepQualityFact];
		load.actions.needIds = library.needIds;
		return load;
	}

} // namespace ecs
