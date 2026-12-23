#include "ClothesChange.h"

#include "Ownership.h"
#include "UniqueItems.h"
#include "World.h"
#include "components/Colonist.h"
#include "components/Task.h"
#include "components/UniqueItem.h"

#include <assets/AssetRegistry.h>

#include <algorithm>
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
	} // namespace

	std::vector<EntityID> changeClothes(World& world, EntityID colonist, std::span<const ClothesStep> steps) {
		std::vector<EntityID> refused;
		if (!world.hasComponent<Colonist>(colonist)) {
			std::ranges::transform(steps, std::back_inserter(refused), &ClothesStep::item);
			return refused;
		}
		const auto*				 held = world.getComponent<ClothesChange>(colonist);
		std::vector<ClothesStep> todo;
		if (held != nullptr) {
			std::ranges::copy_if(held->steps, std::back_inserter(todo), [](const ClothesStep& step) {
				return step.laidBy || step.kind == ClothesStep::Kind::PutAway;
			});
		}
		for (const ClothesStep& step : steps) {
			const std::optional<ItemWhere> where = findItem(world, step.item);
			const bool on = where.has_value() && where->place == ItemPlace::Worn && where->holder == colonist;
			const bool onAnother = where.has_value() && where->holder != colonist && world.hasComponent<Colonist>(where->holder);
			if (step.kind == ClothesStep::Kind::PutAway || !isGarment(world, step.item) || !mayTake(world, colonist, step.item) || onAnother) {
				refused.push_back(step.item);
				continue;
			}
			if (on && step.kind == ClothesStep::Kind::PutOn) {
				world.getComponent<UniqueItem>(step.item)->putOnFor = step.putOnFor;
				continue;
			}
			const auto again = std::ranges::find_if(todo, [&step](const ClothesStep& other) { return isFor(other, step.kind, step.item); });
			if (again != todo.end()) {
				again->putOnFor = step.putOnFor;
				continue;
			}
			// One laid by goes on first, with what is in it, and then comes off to be put away.
			const bool laidBy = std::ranges::any_of(todo, [&step](const ClothesStep& other) { return other.laidBy && other.item == step.item; });
			if (!on && !laidBy && step.kind == ClothesStep::Kind::TakeOff) {
				continue;
			}
			// What they put on they no longer put away.
			std::erase_if(todo, [&step](const ClothesStep& other) { return isFor(other, ClothesStep::Kind::PutAway, step.item); });
			todo.push_back({.kind = step.kind, .item = step.item, .putOnFor = step.putOnFor});
		}
		if (todo.empty()) {
			world.removeComponent<ClothesChange>(colonist);
			return refused;
		}
		world.addComponent<ClothesChange>(colonist, ClothesChange{std::move(todo)});
		// Asked for now, so they decide at the next update.
		if (auto* task = world.getComponent<Task>(colonist)) {
			task->timeSinceEvaluation = std::numeric_limits<float>::max();
		}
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

	void fileLaidByStep(World& world, EntityID colonist, EntityID item, std::string putOnFor) {
		ClothesStep back{.kind = ClothesStep::Kind::PutOn, .item = item, .putOnFor = std::move(putOnFor), .laidBy = true};
		if (auto* change = world.getComponent<ClothesChange>(colonist)) {
			change->steps.insert(change->steps.begin(), std::move(back));
		} else {
			world.addComponent<ClothesChange>(colonist, ClothesChange{{std::move(back)}});
		}
	}

	void fileAwayStep(World& world, EntityID colonist, EntityID item) {
		ClothesStep away{.kind = ClothesStep::Kind::PutAway, .item = item};
		if (auto* change = world.getComponent<ClothesChange>(colonist)) {
			change->steps.push_back(std::move(away));
		} else {
			world.addComponent<ClothesChange>(colonist, ClothesChange{{std::move(away)}});
		}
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
