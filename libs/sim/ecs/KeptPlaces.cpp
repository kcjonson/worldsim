#include "KeptPlaces.h"

#include "UniqueItems.h"
#include "World.h"
#include "components/Appearance.h"
#include "components/Location.h"
#include "components/Owner.h"
#include "components/Packaged.h"
#include "components/Task.h"
#include "systems/AIDecisionSystem.h"
#include "systems/MarkSystem.h"

#include <assets/AssetRegistry.h>

#include <algorithm>
#include <optional>
#include <utility>

namespace ecs {

	namespace {
		/// The key a thing in the world is remembered by; none for a crate, which is known by its entity.
		std::optional<PlaceKey> placeKeyOfEntity(const World& world, EntityID entity) {
			const auto* location = world.getComponent<Location>(entity);
			const auto* appearance = world.getComponent<Appearance>(entity);
			if (location == nullptr || appearance == nullptr || world.hasComponent<Packaged>(entity)) {
				return std::nullopt;
			}
			return placeKey(location->point, assets::AssetRegistry::Get().getDefNameId(appearance->defName));
		}
	} // namespace

	bool KeptPlaces::contains(const PlaceKey& key) {
		if (const auto* marks = world.tryGetSystem<MarkSystem>(); marks != nullptr && marks->registry().marked(key)) {
			return true;
		}
		const auto* memory = world.getComponent<Memory>(holder);
		if (memory != nullptr && std::ranges::any_of(memory->ownToolPlaces, [&](const Memory::OwnToolPlace& each) {
				return each.place == key && ownerOf(world, each.tool) == holder;
			})) {
			return true;
		}
		PlacesInUse& inUse = shared != nullptr ? *shared : own;
		return inUse.isClaimed(key) || inUse.isBedOf(holder, key);
	}

	bool PlacesInUse::isClaimed(const PlaceKey& key) {
		gather();
		return claimed.contains(key);
	}

	bool PlacesInUse::isBedOf(EntityID colonist, const PlaceKey& key) {
		gather();
		const auto found = beds.find(colonist);
		return found != beds.end() && found->second.contains(key);
	}

	void PlacesInUse::gather() {
		if (std::exchange(isGathered, true)) {
			return;
		}
		const auto keepClaimed = [&](const auto& claims) {
			for (const Claim& claim : claims) {
				claim.target().match(
					[&](const PlaceKey& key) { claimed.insert(key); },
					[&](EntityID entity) {
						if (const std::optional<PlaceKey> key = placeKeyOfEntity(world, entity)) {
							claimed.insert(*key);
						}
					},
					[](GoalId) {},
					[](const AnimalKey&) {},
					[](const fields::StripKey&) {}
				);
			}
		};
		const auto keepWork = [&](const Task& task) {
			keepClaimed(task.claims);
			for (const SuspendedWork& record : task.load) {
				keepClaimed(record.claims);
			}
		};
		world.visitEach<Task>([&](EntityID, const Task& task) {
			keepWork(task);
			return true;
		});
		if (const auto* decisions = world.tryGetSystem<AIDecisionSystem>()) {
			decisions->visitHeldJobs([&](EntityID, const Task& job) { keepWork(job); });
		}

		world.visitEach<Owner>([&](EntityID thing, const Owner& owner) {
			if (isBed(world, thing)) {
				if (const std::optional<PlaceKey> key = placeKeyOfEntity(world, thing)) {
					beds[owner.colonist].insert(*key);
				}
			}
			return true;
		});
	}

} // namespace ecs
