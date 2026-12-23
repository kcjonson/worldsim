#include "OwnedElsewhereModel.h"

#include "scenes/game/ui/adapters/ItemLabel.h"

#include <assets/AssetRegistry.h>
#include <ecs/UniqueItems.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Owner.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/UniqueItem.h>

#include <algorithm>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace world_sim {

	namespace {

		/// The unique items `colonist` has in their hands, on their belt, on their body, and in their pack, and the crate they carry.
		void readWhatIsOn(const ecs::World& world, ecs::EntityID colonist, std::vector<ecs::EntityID>& items) {
			items.clear();
			const auto* inventory = world.getComponent<ecs::Inventory>(colonist);
			if (inventory == nullptr) {
				return;
			}
			ecs::forEachStackIn(colonist, *inventory, [&items](const ecs::PlacedStack& stack) {
				if (stack.uniqueItem != ecs::kInvalidEntity) {
					items.push_back(stack.uniqueItem);
				}
			});
			if (inventory->carryingPackagedEntity.has_value()) {
				items.push_back(static_cast<ecs::EntityID>(*inventory->carryingPackagedEntity));
			}
		}

		std::string defNameOf(const ecs::World& world, ecs::EntityID entity) {
			if (const auto* item = world.getComponent<ecs::UniqueItem>(entity)) {
				return item->defName;
			}
			const auto* appearance = world.getComponent<ecs::Appearance>(entity);
			return appearance != nullptr ? appearance->defName : std::string{};
		}

		std::string placeName(const ecs::World& world, ecs::EntityID holder) {
			if (holder == ecs::kInvalidEntity) {
				return "On the ground";
			}
			if (const auto* colonist = world.getComponent<ecs::Colonist>(holder)) {
				return "With " + colonist->name;
			}
			const std::string owner = ownerName(world, holder);
			return (owner.empty() ? "" : owner + "'s ") + assets::AssetRegistry::Get().labelOf(defNameOf(world, holder));
		}

		OwnedElsewhere readOwned(const ecs::World& world, ecs::EntityID colonist, const std::vector<ecs::EntityID>& onThem) {
			std::unordered_set<ecs::EntityID> unplaced;
			world.visitEach<ecs::Owner>([&](ecs::EntityID thing, const ecs::Owner& owner) {
				if (owner.colonist == colonist && std::ranges::find(onThem, thing) == onThem.end()) {
					unplaced.insert(thing);
				}
				return true;
			});

			const assets::AssetRegistry&								  registry = assets::AssetRegistry::Get();
			std::unordered_map<ecs::EntityID, std::vector<std::string>> thingsAt;
			const auto placeAt = [&](ecs::EntityID holder, ecs::EntityID thing) {
				thingsAt[holder].push_back(kindLabel(registry, defNameOf(world, thing), materialOf(world, thing)));
			};
			const auto found = [&](ecs::EntityID holder, ecs::EntityID thing) {
				if (unplaced.erase(thing) > 0) {
					placeAt(holder, thing);
				}
			};
			if (!unplaced.empty()) {
				world.visitEach<ecs::Inventory>([&](ecs::EntityID holder, const ecs::Inventory& inventory) {
					ecs::forEachStackIn(holder, inventory, [&](const ecs::PlacedStack& stack) { found(holder, stack.uniqueItem); });
					if (inventory.carryingPackagedEntity.has_value()) {
						found(holder, static_cast<ecs::EntityID>(*inventory.carryingPackagedEntity));
					}
					return !unplaced.empty();
				});
			}
			// What no inventory holds is on the ground: a bed or a container where it stands, an item in its pile. An item in
			// neither is between two places, and has one again by the next look.
			for (auto thing = unplaced.begin(); thing != unplaced.end();) {
				if (world.hasComponent<ecs::UniqueItem>(*thing)) {
					++thing;
				} else {
					placeAt(ecs::kInvalidEntity, *thing);
					thing = unplaced.erase(thing);
				}
			}
			if (!unplaced.empty()) {
				world.visitEach<ecs::ResourceStack>([&](ecs::EntityID /*pile*/, const ecs::ResourceStack& pile) {
					found(ecs::kInvalidEntity, pile.uniqueItem);
					return !unplaced.empty();
				});
			}

			OwnedElsewhere owned;
			for (auto& [holder, things] : thingsAt) {
				std::ranges::sort(things);
				owned.total += things.size();
				owned.places.push_back({.holder = holder, .name = placeName(world, holder), .things = std::move(things)});
			}
			std::ranges::sort(owned.places, {}, [&](const OwnedPlace& place) {
				int rank = 1;
				if (place.holder == ecs::kInvalidEntity) {
					rank = 3;
				} else if (world.hasComponent<ecs::Colonist>(place.holder)) {
					rank = 2;
				} else if (ecs::ownerOf(world, place.holder) == colonist) {
					rank = 0;
				}
				return std::tuple(rank, place.name, place.holder);
			});
			return owned;
		}

	} // namespace

	bool OwnedElsewhereModel::refresh(const ecs::World& world, ecs::EntityID colonist, float deltaTime) {
		timeSinceRefresh += deltaTime;
		if (colonist != shownFor) {
			closed.clear();
			shownFor = colonist;
			stale = true;
		}
		readWhatIsOn(world, colonist, onThemNow);
		const std::uint64_t revision = world.revisionOf<ecs::Owner>();
		if (!stale && revision == ownerRevision && onThemNow == onThem && timeSinceRefresh < kRefreshInterval) {
			return false;
		}
		timeSinceRefresh = 0.0F;
		ownerRevision = revision;
		std::swap(onThem, onThemNow);

		OwnedElsewhere now = readOwned(world, colonist, onThem);
		for (OwnedPlace& place : now.places) {
			place.open = !closed.contains(place.holder);
		}
		const bool changed = std::exchange(stale, false) || now != data;
		data = std::move(now);
		return changed;
	}

	void OwnedElsewhereModel::toggle(ecs::EntityID holder) {
		const auto place = std::ranges::find(data.places, holder, &OwnedPlace::holder);
		if (place == data.places.end()) {
			return;
		}
		place->open = !place->open;
		if (place->open) {
			closed.erase(holder);
		} else {
			closed.insert(holder);
		}
	}

} // namespace world_sim
