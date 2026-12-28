#include "ClothesChange.h"

#include "ColonyClothing.h"
#include "Ownership.h"
#include "UniqueItems.h"
#include "World.h"
#include "components/Appearance.h"
#include "components/Colonist.h"
#include "components/Inventory.h"
#include "components/LaidByPack.h"
#include "components/Location.h"
#include "components/Memory.h"
#include "components/Owner.h"
#include "components/Task.h"
#include "components/UniqueItem.h"
#include "systems/AIDecisionSystem.h"
#include "systems/ChainClaims.h"

#include <assets/AssetRegistry.h>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <limits>
#include <optional>
#include <utility>

namespace ecs {

	namespace {
		[[nodiscard]] bool isGarment(const World& world, EntityID item) {
			const auto* thing = world.getComponent<UniqueItem>(item);
			const auto* definition = thing != nullptr ? assets::AssetRegistry::Get().getDefinition(thing->defName) : nullptr;
			return definition != nullptr && definition->garment != nullptr;
		}

		[[nodiscard]] bool isFor(const ClothesStep& step, ClothesStep::Kind kind, EntityID item) {
			return step.kind == kind && step.item == item;
		}

		void insertStep(World& world, EntityID colonist, std::size_t at, ClothesStep step) {
			auto* change = world.getComponent<ClothesChange>(colonist);
			if (change == nullptr) {
				world.addComponent<ClothesChange>(colonist, ClothesChange{{std::move(step)}});
				return;
			}
			change->steps.insert(change->steps.begin() + static_cast<std::ptrdiff_t>(std::min(at, change->steps.size())), std::move(step));
		}
	} // namespace

	bool knowsPlaceOf(const World& world, EntityID colonist, EntityID item, EntityID holder) {
		if (holder == colonist || ownerOf(world, item) == colonist) {
			return true;
		}
		const auto* memory = world.getComponent<Memory>(colonist);
		const auto* at = world.getComponent<Location>(holder);
		const auto* appearance = world.getComponent<Appearance>(holder);
		return memory != nullptr && at != nullptr && appearance != nullptr &&
			   memory->knowsWorldEntity(at->point, assets::AssetRegistry::Get().getDefNameId(appearance->defName));
	}

	std::vector<EntityID> changeClothes(World& world, EntityID colonist, std::span<const ClothesStep> steps) {
		std::vector<EntityID> refused;
		if (!world.hasComponent<Colonist>(colonist)) {
			std::ranges::transform(steps, std::back_inserter(refused), &ClothesStep::item);
			return refused;
		}
		std::vector<ClothesStep> todo;
		std::vector<ClothesStep> takenUp;
		if (const auto* held = world.getComponent<ClothesChange>(colonist)) {
			for (const ClothesStep& step : held->steps) {
				if (step.laidBy || step.kind == ClothesStep::Kind::PutAway || step.kind == ClothesStep::Kind::TakeBack) {
					todo.push_back(step);
				} else if (step.kind == ClothesStep::Kind::PutOn && step.taken) {
					takenUp.push_back(step);
				}
			}
		}
		for (const ClothesStep& step : steps) {
			const std::optional<ItemWhere> where = findItem(world, step.item);
			const bool on = where.has_value() && where->place == ItemPlace::Worn && where->holder == colonist;
			const bool onAnother = where.has_value() && where->holder != colonist && world.hasComponent<Colonist>(where->holder) &&
								   !isMovingThing(world, where->holder, step.item);
			// What they have on of somebody else's they may take off.
			const bool may = mayTake(world, colonist, step.item) || (on && step.kind == ClothesStep::Kind::TakeOff);
			const bool asked = step.kind == ClothesStep::Kind::PutOn || step.kind == ClothesStep::Kind::TakeOff;
			if (!asked || !isGarment(world, step.item) || !may || onAnother ||
				(where.has_value() && !knowsPlaceOf(world, colonist, step.item, where->holder))) {
				refused.push_back(step.item);
				continue;
			}
			if (on && step.kind == ClothesStep::Kind::PutOn) {
				world.getComponent<UniqueItem>(step.item)->putOnFor = step.putOnFor;
				setOwner(world, step.item, colonist); // it may have been shared on them
				continue;
			}
			const auto again = std::ranges::find_if(todo, [&step](const ClothesStep& other) { return isFor(other, step.kind, step.item); });
			if (again != todo.end()) {
				again->putOnFor = step.putOnFor;
				again->beforeBed = step.beforeBed;
				continue;
			}
			// One laid by goes on first, with what is in it, and then comes off to be put away.
			const bool laidBy = std::ranges::any_of(todo, [&step](const ClothesStep& other) { return other.laidBy && other.item == step.item; });
			if (!on && !laidBy && step.kind == ClothesStep::Kind::TakeOff) {
				continue;
			}
			// What they put on they no longer put away, or pick up only to carry. It is one they had already: told not to put it
			// on after all, they put it away.
			const bool replaces = std::erase_if(todo, [&step](const ClothesStep& other) {
				return isFor(other, ClothesStep::Kind::PutAway, step.item) || isFor(other, ClothesStep::Kind::TakeBack, step.item);
			}) > 0;
			ClothesStep& next = todo.emplace_back(
				ClothesStep{.kind = step.kind, .item = step.item, .putOnFor = step.putOnFor, .taken = replaces, .beforeBed = step.beforeBed}
			);
			if (const auto up = std::ranges::find(takenUp, step.item, &ClothesStep::item); up != takenUp.end() && step.kind == ClothesStep::Kind::PutOn) {
				next.taken = true;
				next.madeTheirs = up->madeTheirs;
				takenUp.erase(up);
			}
		}
		const outfits::ColonyOutfits* colony = colonyOutfits(std::as_const(world));
		for (const ClothesStep& up : takenUp) {
			const auto* owner = world.getComponent<Owner>(up.item);
			const bool	theyWant = colony != nullptr && colony->toldToWear(up.item) == colonist;
			if (up.madeTheirs && owner != nullptr && owner->colonist == colonist && !owner->given && !theyWant) {
				setOwner(world, up.item, kInvalidEntity);
			}
			todo.push_back({.kind = ClothesStep::Kind::PutAway, .item = up.item, .putOnFor = {}});
		}
		// Asked for now, so they decide at the next update.
		if (auto* task = world.getComponent<Task>(colonist)) {
			requestDecision(*task, DecisionCause::ClothesChange);
		}
		if (todo.empty()) {
			world.removeComponent<ClothesChange>(colonist);
			return refused;
		}
		world.addComponent<ClothesChange>(colonist, ClothesChange{std::move(todo)});
		return refused;
	}

	bool isChanging(const World& world, EntityID colonist) {
		return world.hasComponent<ClothesChange>(colonist);
	}

	const ClothesStep* clothesStepFor(const World& world, EntityID colonist, ClothesStep::Kind kind, EntityID item) {
		const auto* change = world.getComponent<ClothesChange>(colonist);
		if (change == nullptr) {
			return nullptr;
		}
		const auto step = std::ranges::find_if(change->steps, [&](const ClothesStep& each) { return isFor(each, kind, item); });
		return step != change->steps.end() ? &*step : nullptr;
	}

	bool isInClothesSteps(const World& world, EntityID colonist, EntityID item) {
		const auto* change = world.getComponent<ClothesChange>(colonist);
		return change != nullptr && std::ranges::find(change->steps, item, &ClothesStep::item) != change->steps.end();
	}

	bool isLaidBy(const World& world, EntityID item) {
		bool found = false;
		world.visitEach<ClothesChange>([&](EntityID, const ClothesChange& change) {
			found = std::ranges::any_of(change.steps, [item](const ClothesStep& step) { return step.laidBy && step.item == item; });
			return !found;
		});
		return found;
	}

	void fileLaidByStep(World& world, EntityID colonist, EntityID item, outfits::PutOnFor putOnFor) {
		insertStep(world, colonist, 0, {.kind = ClothesStep::Kind::PutOn, .item = item, .putOnFor = std::move(putOnFor), .laidBy = true});
	}

	std::vector<LaidByAt> laidByPacks(const World& world, EntityID colonist) {
		std::vector<LaidByAt> packs;
		const auto*			  change = world.getComponent<ClothesChange>(colonist);
		if (change == nullptr) {
			return packs;
		}
		for (const ClothesStep& step : change->steps) {
			const auto* pack = step.laidBy ? world.getComponent<LaidByPack>(step.item) : nullptr;
			if (pack != nullptr && pack->colonist == colonist && !pack->goods.items.empty() && mayTake(world, colonist, step.item)) {
				packs.push_back({.pack = step.item, .where = findItem(world, step.item)});
			}
		}
		return packs;
	}

	bool hasWayToPack(const World& world, EntityID colonist, const LaidByAt& laidBy) {
		const auto*						 decisions = world.tryGetSystem<AIDecisionSystem>();
		const std::optional<ChainTarget> target =
			decisions != nullptr ? targetOfItem(world, assets::AssetRegistry::Get(), colonist, laidBy.pack, laidBy.where) : std::nullopt;
		return !target.has_value() || decisions->hasWayTo(colonist, *target);
	}

	std::optional<Inventory> withLaidByPacks(const World& world, EntityID colonist, const Inventory& inventory) {
		std::vector<LaidByAt> packs = laidByPacks(world, colonist);
		std::erase_if(packs, [&](const LaidByAt& laidBy) { return !hasWayToPack(world, colonist, laidBy); });
		return withPacksOn(world, inventory, packs);
	}

	std::optional<Inventory> withPacksOn(const World& world, const Inventory& inventory, std::span<const LaidByAt> packs) {
		std::optional<Inventory> whole;
		for (const LaidByAt& laidBy : packs) {
			if (!whole.has_value()) {
				whole = inventory;
			}
			// As Inventory::addItem puts them back: what tops up a stack takes no slot.
			for (ItemStack stack : world.getComponent<LaidByPack>(laidBy.pack)->goods.items) {
				const uint32_t cap = Inventory::itemStackSize(stack.defName);
				for (ItemStack& held : whole->items) {
					if (held.defName == stack.defName && held.quantity < cap) {
						const uint32_t moved = std::min(stack.quantity, cap - held.quantity);
						held.quantity += moved;
						stack.quantity -= moved;
					}
				}
				if (stack.quantity > 0) {
					whole->items.push_back(std::move(stack));
				}
			}
		}
		return whole;
	}

	void fileAwayStep(World& world, EntityID colonist, EntityID item) {
		if (clothesStepFor(world, colonist, ClothesStep::Kind::PutAway, item) == nullptr) {
			insertStep(world, colonist, std::numeric_limits<std::size_t>::max(), {.kind = ClothesStep::Kind::PutAway, .item = item, .putOnFor = {}});
		}
	}

	void noteTakenUp(World& world, EntityID colonist, EntityID item) {
		const bool madeTheirs = ownerOf(world, item) != colonist;
		setOwner(world, item, colonist);
		auto* change = world.getComponent<ClothesChange>(colonist);
		if (change == nullptr) {
			return;
		}
		for (ClothesStep& step : change->steps) {
			if (isFor(step, ClothesStep::Kind::PutOn, item)) {
				step.taken = true;
				step.madeTheirs = step.madeTheirs || madeTheirs;
			}
		}
	}

	void fileTakeBackStep(World& world, EntityID colonist, EntityID item, ClothesStep::Kind kind, EntityID garment) {
		const auto* change = world.getComponent<ClothesChange>(colonist);
		std::size_t after = 0;
		if (change != nullptr) {
			const auto step = std::ranges::find_if(change->steps, [&](const ClothesStep& each) { return isFor(each, kind, garment); });
			after = static_cast<std::size_t>(step - change->steps.begin()) + 1;
		}
		insertStep(world, colonist, after, {.kind = ClothesStep::Kind::TakeBack, .item = item, .putOnFor = {}});
	}

	EntityID thingToSetDown(const World& world, EntityID colonist) {
		const auto* inventory = world.getComponent<Inventory>(colonist);
		EntityID	found = kInvalidEntity;
		if (inventory == nullptr) {
			return found;
		}
		forEachStackIn(colonist, *inventory, [&](const PlacedStack& stack) {
			const bool carried = stack.place != ItemPlace::Worn && stack.place != ItemPlace::BothHands;
			if (found == kInvalidEntity && carried && stack.uniqueItem != kInvalidEntity && ownerOf(world, stack.uniqueItem) == colonist &&
				!isInClothesSteps(world, colonist, stack.uniqueItem)) {
				found = stack.uniqueItem;
			}
		});
		return found;
	}

	void endClothesStep(World& world, EntityID colonist, ClothesStep::Kind kind, EntityID item) {
		auto* change = world.getComponent<ClothesChange>(colonist);
		if (change == nullptr) {
			return;
		}
		std::erase_if(change->steps, [&](const ClothesStep& step) { return isFor(step, kind, item); });
		if (change->steps.empty()) {
			world.removeComponent<ClothesChange>(colonist);
		}
	}

} // namespace ecs
