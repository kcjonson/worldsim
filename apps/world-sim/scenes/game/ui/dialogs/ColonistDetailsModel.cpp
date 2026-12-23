#include "ColonistDetailsModel.h"

#include "scenes/game/ui/adapters/ColonistAdapter.h"
#include "scenes/game/ui/adapters/GlobalTaskAdapter.h"
#include "scenes/game/ui/adapters/ItemLabel.h"
#include "scenes/game/ui/models/GlobalTaskListModel.h"

#include <assets/AssetRegistry.h>
#include <assets/MoodConfig.h>
#include <assets/figure/FigureDef.h>
#include <cassert>
#include <format>
#include <ecs/components/Appearance.h>
#include <ecs/components/Body.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Location.h>
#include <ecs/components/LowMood.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Mood.h>
#include <ecs/components/Needs.h>
#include <ecs/components/Task.h>
#include <ecs/components/Traits.h>
#include <ecs/components/Transform.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/ThoughtSystem.h>
#include <ecs/systems/TimeSystem.h>

#include <ecs/InventoryMass.h>
#include <ecs/Wearing.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <functional>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace world_sim {

	namespace {
		/// Makes `kept` what `now` points at, none for null. True, and a copy, only when it was something else.
		template <typename Component>
		bool copyIfChanged(std::optional<Component>& kept, const Component* now) {
			if (now == nullptr ? !kept.has_value() : kept == *now) {
				return false;
			}
			if (now != nullptr) {
				kept = *now;
			} else {
				kept.reset();
			}
			return true;
		}

		/// What `inventory` has on the back, a pack or anything else; null for a bare back.
		const ecs::ItemStack* wornOnBack(const ecs::Inventory& inventory) {
			for (const ecs::ItemStack& garment : std::views::reverse(inventory.worn)) {
				const assets::AssetDefinition* def = assets::AssetRegistry::Get().getDefinition(garment.defName);
				if (def != nullptr && def->garment != nullptr &&
					std::ranges::find(def->garment->places, assets::GarmentPlace::Back) != def->garment->places.end()) {
					return &garment;
				}
			}
			return nullptr;
		}

		/// The label of the first need a need chain serves; none for any other task.
		std::optional<std::string> servedNeedLabel(const ecs::World& world, ecs::EntityID colonist, const ecs::Task& task) {
			const auto* needs = world.getComponent<ecs::NeedsComponent>(colonist);
			if (needs == nullptr || !task.chain.active() || task.chain.needs == 0) {
				return std::nullopt;
			}
			const auto slot = static_cast<std::size_t>(std::countr_zero(task.chain.needs));
			return slot < needs->all().size() ? std::optional<std::string>(needs->labelOf(slot)) : std::nullopt;
		}
	} // namespace

	std::vector<TendencyLine> ColonistDetailsModel::tendencyLinesOf(std::vector<ecs::AIDecisionSystem::AffinityReading> readings) {
		std::erase_if(readings, [](const ecs::AIDecisionSystem::AffinityReading& reading) { return reading.tendency == nullptr; });
		std::ranges::stable_sort(readings, std::greater{}, &ecs::AIDecisionSystem::AffinityReading::affinity);
		std::vector<TendencyLine> lines;
		lines.reserve(readings.size());
		for (const ecs::AIDecisionSystem::AffinityReading& reading : readings) {
			std::string earned;
			const std::string window = std::format(" in the last {} days", static_cast<int>(ecs::kTendencyCountDays));
			if (reading.recentPicks == 1) {
				earned = "once" + window;
			} else if (reading.recentPicks > 1) {
				earned = std::to_string(reading.recentPicks) + " times" + window;
			}
			lines.push_back({.name = *reading.tendency, .earned = std::move(earned)});
		}
		return lines;
	}

	ColonistDetailsModel::UpdateType ColonistDetailsModel::refresh(ecs::World& world, ecs::EntityID colonistId, float deltaTime) {
		// Check if colonist changed
		bool colonistChanged = (colonistId != currentColonistId);
		currentColonistId = colonistId;

		// Validate colonist exists
		const auto* colonist = world.getComponent<ecs::Colonist>(colonistId);
		if (colonist == nullptr) {
			valid = false;
			return colonistChanged ? UpdateType::Structure : UpdateType::None;
		}

		valid = true;

		// Extract all data
		extractBioData(world, colonistId);
		extractNeedsData(world, colonistId);
		extractSocialData();
		const bool equippedChanged = extractEquippedData(world, colonistId);
		const bool inventoryChanged = extractInventoryData(world, colonistId);
		extractMemoryData(world, colonistId);
		const bool tasksChanged = extractTasksData(world, colonistId, deltaTime, colonistChanged);

		// Detect what changed
		if (colonistChanged) {
			// Save current values for next comparison
			prevNeeds = needsData.needs;
			prevMood = needsData.mood;
			prevMoodBreakdown = needsData.moodBreakdown;
			prevMemoryCount = memoryData.totalKnown;
			prevBioTask = bioData.currentTask;
			prevTendencies = bioData.tendencies;
			prevCurrentProgress = tasksData.currentProgress;
			return UpdateType::Structure;
		}

		// Check for value changes
		bool valuesChanged = needsData.needs.size() != prevNeeds.size();

		// Check needs
		for (size_t slot = 0; !valuesChanged && slot < needsData.needs.size(); ++slot) {
			valuesChanged = std::abs(needsData.needs[slot].value - prevNeeds[slot].value) > 0.1F;
		}

		// Check mood
		if (std::abs(needsData.mood - prevMood) > 0.5F) {
			valuesChanged = true;
		}

		if (needsData.moodBreakdown != prevMoodBreakdown) {
			valuesChanged = true;
		}

		if (equippedChanged || inventoryChanged) {
			valuesChanged = true;
		}

		// Check memory count
		if (memoryData.totalKnown != prevMemoryCount) {
			valuesChanged = true;
		}

		// Check the Known work rows
		if (tasksChanged) {
			valuesChanged = true;
		}

		// Check the rendered bio task line (driven by the chain, state, navState, and labels).
		// extractBioData ran above, so bioData.currentTask reflects this frame's task.
		if (bioData.currentTask != prevBioTask) {
			valuesChanged = true;
		}

		if (bioData.tendencies != prevTendencies) {
			valuesChanged = true;
		}

		// Check the running action's progress so the "Currently" meter animates as it fills.
		if (std::abs(tasksData.currentProgress - prevCurrentProgress) > 0.01F) {
			valuesChanged = true;
		}

		// Update previous values
		prevNeeds = needsData.needs;
		prevMood = needsData.mood;
		prevMoodBreakdown = needsData.moodBreakdown;
		prevMemoryCount = memoryData.totalKnown;
		prevBioTask = bioData.currentTask;
		prevTendencies = bioData.tendencies;
		prevCurrentProgress = tasksData.currentProgress;

		return valuesChanged ? UpdateType::Values : UpdateType::None;
	}

	void ColonistDetailsModel::extractBioData(const ecs::World& world, ecs::EntityID colonistId) {
		const auto* colonist = world.getComponent<ecs::Colonist>(colonistId);
		if (colonist != nullptr) {
			bioData.name = colonist->name;
		} else {
			bioData.name = "Unknown";
		}

		// Placeholder data
		bioData.age = "--";
		bioData.traits.clear();
		if (const auto* colonistTraits = world.getComponent<ecs::Traits>(colonistId)) {
			for (const std::string& id : colonistTraits->ids) {
				const assets::TraitDef* trait = traits.find(id);
				assert(trait != nullptr && "Every colonist's traits are rolled from the registry the model is given");
				bioData.traits.push_back(trait->name);
			}
		}
		bioData.background = "No background";

		const auto* mood = world.getComponent<ecs::Mood>(colonistId);
		assert(mood != nullptr && "Every colonist is given a Mood at spawn");
		bioData.mood = mood->value;
		bioData.moodLabel = assets::MoodConfig::Get().bands()[mood->band].name;

		const auto& decision = world.getSystem<ecs::AIDecisionSystem>();
		bioData.tendencies = tendencyLinesOf(decision.affinitiesOf(colonistId));

		// Get current task
		const auto*		   task = world.getComponent<ecs::Task>(colonistId);
		const std::string* order = task != nullptr ? decision.orderLabelOf(*task) : nullptr;
		if (task != nullptr && task->isActive()) {
			// For moving tasks, prefer the nav-state vocabulary so the player understands
			// belief-driven navigation ("Re-routing", "Can't find a way") as intent, not bug.
			if (task->state == ecs::TaskState::Moving) {
				const bool briefWait = task->navState == ecs::NavState::AwaitingRoute && task->routeWaitTicks < ecs::Task::kFindingWayTicks;
				switch (briefWait ? ecs::NavState::Traveling : task->navState) {
					case ecs::NavState::AwaitingRoute:
						bioData.currentTask = "Finding a way";
						break;
					case ecs::NavState::Rerouting:
						bioData.currentTask = "Re-routing";
						break;
					case ecs::NavState::CantFindWayTo:
						bioData.currentTask = "Can't find a way to target";
						break;
					case ecs::NavState::AwaitingMesh:
						bioData.currentTask = "Waiting for the area to settle";
						break;
					case ecs::NavState::SearchingLKP:
						bioData.currentTask = "Searching for target";
						break;
					case ecs::NavState::LookingForWayIn:
						bioData.currentTask = "Looking for a way in";
						break;
					case ecs::NavState::Traveling:
					default: {
						// An order reads as the player gave it, on the way as at its spot.
						if (order != nullptr) {
							bioData.currentTask = *order;
							break;
						}
						// A chain serving a need goes to it; one serving none reads as the decision named it, as it does
						// at its spot.
						if (const std::optional<std::string> need = servedNeedLabel(world, colonistId, *task)) {
							bioData.currentTask = "Going to " + *need;
						} else {
							bioData.currentTask = task->reason.empty() ? std::string("Going to target") : task->reason;
						}
						break;
					}
				}
			} else {
				// Not moving (Pending/Arrived): a need chain by the need it serves, an order by its label; any other, the
				// option it was started from, as the decision named it.
				if (const std::optional<std::string> need = servedNeedLabel(world, colonistId, *task)) {
					bioData.currentTask = "Fulfilling " + *need;
				} else if (order != nullptr) {
					bioData.currentTask = *order;
				} else {
					bioData.currentTask = task->reason.empty() ? std::string(ecs::kRunningChainLabel) : task->reason;
				}
			}
		} else {
			// A reason with no task is the hold with no option ("Waiting for the area to settle").
			bioData.currentTask = task != nullptr && !task->reason.empty() ? task->reason : "Idle";
		}
	}

	void ColonistDetailsModel::extractNeedsData(const ecs::World& world, ecs::EntityID colonistId) {
		const auto* needs = world.getComponent<ecs::NeedsComponent>(colonistId);
		assert(needs != nullptr && "every colonist is spawned with needs");
		const auto& decision = world.getSystem<ecs::AIDecisionSystem>();
		needsData.needs.clear();
		for (size_t slot = 0; slot < needs->all().size(); ++slot) {
			const ecs::Need& need = needs->at(slot);
			needsData.needs.push_back({
				.label = needs->labelOf(slot),
				.value = need.value,
				.needsAttention = need.needsAttention(),
				.isCritical = need.isCritical(),
				.actedOn = decision.actsOn(colonistId, slot),
			});
		}
		const auto* mood = world.getComponent<ecs::Mood>(colonistId);
		assert(mood != nullptr && "Every colonist is given a Mood at spawn");
		needsData.mood = mood->value;
		needsData.moodLabel = assets::MoodConfig::Get().bands()[mood->band].name;
		needsData.moodBreakdown = moodBreakdown(
			world.getSystem<ecs::ThoughtSystem>().types(),
			world.getComponent<ecs::Thoughts>(colonistId),
			*needs,
			*mood,
			world.getSystem<ecs::TimeSystem>().simulationSeconds()
		);
	}

	void ColonistDetailsModel::extractSocialData() {
		// Placeholder - no social system yet
		socialData.placeholder = "Relationships not yet tracked";
	}

	bool ColonistDetailsModel::extractEquippedData(const ecs::World& world, ecs::EntityID colonistId) {
		// Compared where they are: the dialog refreshes every frame, whatever tab it shows.
		EquippedPerson&			 person = equippedData.person;
		const auto*				 appearance = world.getComponent<ecs::Appearance>(colonistId);
		const auto*				 inventory = world.getComponent<ecs::Inventory>(colonistId);
		const std::string_view defName = appearance != nullptr ? std::string_view(appearance->defName) : std::string_view();
		bool					 changed = person.defName != defName;
		if (changed) {
			person.defName = defName;
		}
		changed |= copyIfChanged(person.body, world.getComponent<ecs::Body>(colonistId));
		if (person.worn.has_value() != (inventory != nullptr) || (inventory != nullptr && !ecs::wearsExactly(*inventory, wornIds))) {
			changed = true;
			person.worn.reset();
			if (inventory != nullptr) {
				wornIds = ecs::wornItems(*inventory);
				person.worn = ecs::wornLooks(world, *inventory);
			}
		}

		std::vector<ItemName> worn;
		if (inventory != nullptr) {
			const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			const ecs::ItemStack*		 back = wornOnBack(*inventory);
			for (const ecs::ItemStack& garment : std::views::reverse(inventory->worn)) {
				if (&garment != back) {
					worn.push_back(itemNameFor(world, registry, colonistId, garment));
				}
			}
		}
		if (worn != equippedData.worn) {
			changed = true;
			equippedData.worn = std::move(worn);
		}
		return changed;
	}

	bool ColonistDetailsModel::extractInventoryData(const ecs::World& world, ecs::EntityID colonistId) {
		InventoryData now;
		if (const auto* inventory = world.getComponent<ecs::Inventory>(colonistId)) {
			const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			const auto					 carried = [&](const ecs::ItemStack& stack) {
				return CarriedItem{
					.name = itemNameFor(world, registry, colonistId, stack),
					.quantity = stack.quantity,
					.totalKg = registry.getItemMassKg(stack.defName) * static_cast<float>(stack.quantity)
				};
			};
			now.bothHands = inventory->handsHoldOneItem();
			if (inventory->leftHand.has_value()) {
				ecs::ItemStack held = *inventory->leftHand;
				if (inventory->carryingPackagedEntity.has_value()) {
					held.uniqueItem = static_cast<ecs::EntityID>(*inventory->carryingPackagedEntity); // the hands' stack doesn't say which crate
				}
				now.leftHand = carried(held);
			}
			if (inventory->rightHand.has_value() && !now.bothHands) {
				now.rightHand = carried(*inventory->rightHand);
			}
			for (const std::optional<ecs::ItemStack>& tool : inventory->belt) {
				if (tool.has_value()) {
					now.beltTools.push_back(carried(*tool));
				}
			}
			now.beltSlots = inventory->belt.size();
			if (const ecs::ItemStack* back = wornOnBack(*inventory)) {
				now.back = itemNameFor(world, registry, colonistId, *back);
			}
			for (const ecs::ItemStack& stack : inventory->items) {
				now.packStacks.push_back(carried(stack));
			}
			now.packSlots = inventory->maxCapacity;
			now.carriedKg = ecs::carriedMassKg(*inventory, registry);
			now.capacityKg = inventory->carryCapacityKg;
		}
		if (now == inventoryData) {
			return false;
		}
		inventoryData = std::move(now);
		return true;
	}

	void ColonistDetailsModel::extractMemoryData(const ecs::World& world, ecs::EntityID colonistId) {
		memoryData.categories.clear();
		memoryData.totalKnown = 0;

		const auto* memory = world.getComponent<ecs::Memory>(colonistId);
		if (memory == nullptr) {
			memoryData.sightRadius = ecs::kDefaultSightRadius;
			return;
		}

		memoryData.sightRadius = memory->sightRadius;

		// Each remembered place is shown as metres east and north of where the colonist stands.
		const auto*				standing = world.getComponent<ecs::Location>(colonistId);
		const world::WorldPoint here = standing != nullptr ? standing->point : world::WorldPoint{};

		auto& assetRegistry = assets::AssetRegistry::Get();

		// Helper to build category from capability
		auto buildCategory = [&](const std::string& categoryName, assets::CapabilityType capability) {
			MemoryCategory category;
			category.name = categoryName;

			const auto& entityKeys = memory->getEntitiesWithCapability(capability);
			category.count = entityKeys.size();

			// Limit displayed entities to avoid performance issues
			constexpr size_t kMaxDisplayedEntities = 100;
			size_t			 displayed = 0;

			for (const ecs::PlaceKey& key : entityKeys) {
				if (displayed >= kMaxDisplayedEntities) {
					break;
				}

				const auto* entity = memory->getWorldEntity(key);
				if (entity != nullptr) {
					MemoryEntity memEntity;
					memEntity.name = assetRegistry.getDefName(entity->defNameId);
					const glm::vec2 fromHere = world::offset(here, entity->position);
					memEntity.x = fromHere.x;
					memEntity.y = fromHere.y;
					category.entities.push_back(memEntity);
					++displayed;
				}
			}

			return category;
		};

		// Build categories
		memoryData.categories.push_back(buildCategory("Food Sources", assets::CapabilityType::Edible));
		memoryData.categories.push_back(buildCategory("Water Sources", assets::CapabilityType::Drinkable));
		memoryData.categories.push_back(buildCategory("Resources", assets::CapabilityType::Harvestable));

		// Threats category - placeholder (no threat system yet)
		MemoryCategory threats;
		threats.name = "Threats";
		threats.count = 0;
		memoryData.categories.push_back(threats);

		// Movers seen, the latest sighting first, where each was then. A mover no longer alive is named by
		// its kind.
		std::vector<const ecs::KnownDynamicEntity*> sightings;
		sightings.reserve(memory->knownDynamicEntities.size());
		for (const auto& [entityId, knownEntity] : memory->knownDynamicEntities) {
			sightings.push_back(&knownEntity);
		}
		std::ranges::sort(sightings, [](const ecs::KnownDynamicEntity* left, const ecs::KnownDynamicEntity* right) {
			return left->lastSeenAt != right->lastSeenAt ? left->lastSeenAt > right->lastSeenAt : left->entityId < right->entityId;
		});
		MemoryCategory others;
		others.name = "Others Seen";
		others.count = sightings.size();
		for (const ecs::KnownDynamicEntity* sighting : sightings) {
			const auto*	 colonist = world.getComponent<ecs::Colonist>(sighting->entityId);
			MemoryEntity memEntity;
			memEntity.name = colonist != nullptr ? colonist->name : assetRegistry.getDefName(sighting->defNameId);
			const glm::vec2 fromHere = world::offset(here, sighting->lastKnownPosition);
			memEntity.x = fromHere.x;
			memEntity.y = fromHere.y;
			others.entities.push_back(memEntity);
		}
		memoryData.categories.push_back(others);

		// Calculate total from category counts (not totalKnown() which includes entities with no capabilities)
		memoryData.totalKnown = 0;
		for (const auto& category : memoryData.categories) {
			memoryData.totalKnown += category.count;
		}
	}

	bool ColonistDetailsModel::extractTasksData(ecs::World& world, ecs::EntityID colonistId, float deltaTime, bool force) {
		// The "Currently" panel mirrors the bio task line (extractBioData ran first) and
		// adds the running action's progress for the meter.
		tasksData.currentTask = bioData.currentTask;
		tasksData.currentProgress = adapters::getColonistActivity(world, colonistId).progress;

		timeSinceTasksRefresh += deltaTime;
		if (!force && !tasksStale && timeSinceTasksRefresh < GlobalTaskListModel::kRefreshInterval) {
			return false;
		}
		timeSinceTasksRefresh = 0.0F;
		tasksStale = false;

		// Places and distances are from where the colonist stands.
		const auto*									 standing = world.getComponent<ecs::Location>(colonistId);
		std::vector<adapters::GlobalTaskDisplayData> rows =
			adapters::getKnownTasks(world, claimIndex, colonistId, standing != nullptr ? standing->point : world::WorldPoint{});
		adapters::sortTasksForDisplay(rows);
		const bool changed = !std::ranges::equal(rows, tasksData.tasks, [](const auto& now, const auto& before) {
			return now.id == before.id && now.status == before.status && now.statusDetail == before.statusDetail;
		});
		tasksData.tasks = std::move(rows);
		tasksData.totalCount = tasksData.tasks.size();
		return changed;
	}

} // namespace world_sim
