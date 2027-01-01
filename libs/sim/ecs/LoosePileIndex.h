#pragma once

// Loose ground piles (ResourceStack entities) by place key, the key Memory files the pile under:
// placeKey(position, defNameId). A pickup from a remembered pile finds it with one lookup
// instead of a scan of every pile. ActionSystem owns the one instance; piles enter it through
// makeLoosePile and leave it through destroyWorldEntity (WorldSource.h), which the game and tests share.

#include "EntityID.h"
#include "Ownership.h"
#include "UniqueItems.h"
#include "World.h"
#include "PlaceKey.h"
#include "components/ResourceStack.h"

#include <world/coordinates/WorldPoint.h>

#include <algorithm>
#include <cstdint>
#include <unordered_map>

namespace ecs {

	class LoosePileIndex {
	  public:
		/// File `pile` under its world key. The drop path keeps piles a clearance gap apart, and on a
		/// full floor kStackedPileSpacing between centres, so two in one 0.1 m cell are rare: ground with no such spot
		/// is all that puts them there, and nothing forbids them: both stay filed, and Memory, which keys
		/// the cell once, is served by each in turn until both drain.
		void add(EntityID pile, uint32_t defNameId, world::WorldPoint position) {
			const PlaceKey key = placeKey(position, defNameId);
			remove(pile);
			m_byKey.emplace(key, pile);
			m_keyOf[pile] = key;
		}

		/// Forget `entity` if it is a filed pile; any other entity is ignored.
		void remove(EntityID entity) {
			const auto it = m_keyOf.find(entity);
			if (it == m_keyOf.end()) {
				return;
			}
			auto [first, last] = m_byKey.equal_range(it->second);
			for (; first != last; ++first) {
				if (first->second == entity) {
					m_byKey.erase(first);
					break;
				}
			}
			m_keyOf.erase(it);
		}

		/// The pile of `defNameId` filed at `position`'s world key that still holds something `colonist` may take: one of
		/// his own before a shared one, then the lowest entity id when the cell has several (the multimap's order is the
		/// standard library's). With no colonist, a shared pile alone. One whose item is in `claimed` is left to
		/// whoever claimed it. kInvalidEntity when there is none. A pile drained earlier in the same update stays filed until
		/// its removal is drained, and must not hide a live pile filed under the same cell.
		[[nodiscard]] EntityID find(
			const World& world, uint32_t defNameId, world::WorldPoint position, EntityID colonist = kInvalidEntity, const ItemsClaimed& claimed = {}
		) const {
			return find(world, placeKey(position, defNameId), colonist, claimed);
		}

		/// The same by the key itself, for whoever has only that: the middle of its cell may have another key (placeKeyCentre).
		[[nodiscard]] EntityID find(
			const World& world, const PlaceKey& key, EntityID colonist = kInvalidEntity, const ItemsClaimed& claimed = {}
		) const {
			EntityID	   own = kInvalidEntity;
			const EntityID shared = lowest(world, key, [&](EntityID pile, const ResourceStack& stack) {
				if (stack.uniqueItem == kInvalidEntity) {
					return true;
				}
				if (claimed.holderOf(stack.uniqueItem).has_value()) {
					return false;
				}
				const EntityID owner = ownerOf(world, stack.uniqueItem);
				if (owner != kInvalidEntity && owner == colonist && (own == kInvalidEntity || pile < own)) {
					own = pile;
				}
				return owner == kInvalidEntity;
			});
			return own != kInvalidEntity ? own : shared;
		}

		/// Whether a colonist who remembers a pile there may find one to take by name: a shared one lies there, or it has gone
		/// and nobody has seen that yet.
		[[nodiscard]] bool mayHoldShared(const World& world, uint32_t defNameId, world::WorldPoint position) const {
			return find(world, defNameId, position) != kInvalidEntity || any(world, defNameId, position) == kInvalidEntity;
		}

		/// The pile `item` lies in at `position`'s world key; kInvalidEntity when it isn't there.
		[[nodiscard]] EntityID holding(const World& world, uint32_t defNameId, world::WorldPoint position, EntityID item) const {
			return holding(world, placeKey(position, defNameId), item);
		}
		[[nodiscard]] EntityID holding(const World& world, const PlaceKey& key, EntityID item) const {
			return lowest(world, key, [item](EntityID, const ResourceStack& stack) { return stack.uniqueItem == item; });
		}

		/// A pile filed at `position`'s world key that still holds something, whoever's it is.
		[[nodiscard]] EntityID any(const World& world, uint32_t defNameId, world::WorldPoint position) const {
			return any(world, placeKey(position, defNameId));
		}
		[[nodiscard]] EntityID any(const World& world, const PlaceKey& key) const {
			return lowest(world, key, [](EntityID, const ResourceStack&) { return true; });
		}

		/// The most units any pile filed at `position`'s world key holds, whoever's or claimed it is; 0 when there is none.
		[[nodiscard]] uint32_t mostAt(const World& world, uint32_t defNameId, world::WorldPoint position) const {
			uint32_t most = 0;
			auto [first, last] = m_byKey.equal_range(placeKey(position, defNameId));
			for (; first != last; ++first) {
				const ResourceStack* stack = world.getComponent<ResourceStack>(first->second);
				most = stack != nullptr ? std::max(most, stack->quantity) : most;
			}
			return most;
		}

		[[nodiscard]] size_t size() const { return m_byKey.size(); }

	  private:
		template <typename Accept>
		[[nodiscard]] EntityID lowest(const World& world, const PlaceKey& key, Accept&& accept) const {
			EntityID found = kInvalidEntity;
			auto [first, last] = m_byKey.equal_range(key);
			for (; first != last; ++first) {
				const ResourceStack* stack = world.getComponent<ResourceStack>(first->second);
				if (stack != nullptr && stack->quantity > 0 && accept(first->second, *stack) && (found == kInvalidEntity || first->second < found)) {
					found = first->second;
				}
			}
			return found;
		}

		std::unordered_multimap<PlaceKey, EntityID> m_byKey;
		std::unordered_map<EntityID, PlaceKey>		m_keyOf;
	};

} // namespace ecs
