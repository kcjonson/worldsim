#pragma once

// Loose ground piles (ResourceStack entities) by place key, the key Memory files the pile under:
// placeKey(position, defNameId). A pickup from a remembered pile finds it with one lookup
// instead of a scan of every pile. ActionSystem owns the one instance; piles enter it through
// makeLoosePile and leave it through destroyWorldEntity (WorldSource.h), which the game and tests share.

#include "EntityID.h"
#include "World.h"
#include "PlaceKey.h"
#include "components/ResourceStack.h"

#include <world/coordinates/WorldPoint.h>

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

		/// The pile of `defNameId` filed at `position`'s world key that still holds something, the lowest
		/// entity id when the cell has several (the multimap's order is the standard library's), or
		/// kInvalidEntity. A pile drained earlier in the same update stays filed until its removal is
		/// drained, and must not hide a live pile filed under the same cell.
		[[nodiscard]] EntityID find(const World& world, uint32_t defNameId, world::WorldPoint position) const {
			EntityID found = kInvalidEntity;
			auto [first, last] = m_byKey.equal_range(placeKey(position, defNameId));
			for (; first != last; ++first) {
				const ResourceStack* stack = world.getComponent<ResourceStack>(first->second);
				if (stack != nullptr && stack->quantity > 0 && (found == kInvalidEntity || first->second < found)) {
					found = first->second;
				}
			}
			return found;
		}

		[[nodiscard]] size_t size() const { return m_byKey.size(); }

	  private:
		std::unordered_multimap<PlaceKey, EntityID> m_byKey;
		std::unordered_map<EntityID, PlaceKey>		m_keyOf;
	};

} // namespace ecs
