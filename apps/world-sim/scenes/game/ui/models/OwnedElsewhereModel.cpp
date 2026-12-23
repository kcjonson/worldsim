#include "OwnedElsewhereModel.h"

#include "scenes/game/ui/adapters/ItemLabel.h"

#include <assets/AssetRegistry.h>
#include <ecs/UniqueItems.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/LaidByPack.h>
#include <ecs/components/Owner.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/UniqueItem.h>

#include <algorithm>
#include <map>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace world_sim {

	namespace {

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
			using CountOfKinds = std::map<std::pair<std::string, std::string>, std::size_t>; // by definition and material
			std::unordered_map<ecs::EntityID, CountOfKinds> kindsAt;
			const auto placeAt = [&](ecs::EntityID holder, ecs::EntityID thing) {
				++kindsAt[holder][{defNameOf(world, thing), materialOf(world, thing)}];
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
			if (!unplaced.empty()) {
				world.visitEach<ecs::LaidByPack>([&](ecs::EntityID pack, const ecs::LaidByPack& laidBy) {
					for (const ecs::ItemStack& stack : laidBy.goods.items) {
						found(pack, stack.uniqueItem);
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
			for (const auto& [holder, kinds] : kindsAt) {
				OwnedPlace place{.holder = holder, .name = placeName(world, holder)};
				for (const auto& [kind, count] : kinds) {
					const auto& [defName, material] = kind;
					place.things.push_back(
						{.name = kindLabel(registry, defName, material), .defName = defName, .material = material, .count = count}
					);
					place.count += count;
				}
				std::ranges::sort(place.things, {}, &OwnedThings::kind);
				owned.total += place.count;
				owned.places.push_back(std::move(place));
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
		ecs::readThingsOn(world, colonist, onThemNow);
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
