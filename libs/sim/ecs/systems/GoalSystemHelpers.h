#pragma once

// Shared helpers for the goal-generating systems (CraftingGoalSystem, StorageGoalSystem,
// ConstructionSystem). Each was duplicated across two systems; this is the single home so
// "does any colonist know a source" and "does the colony know this storage container" have one definition.

#include "../ColonyMembership.h"
#include "../InventoryMass.h"
#include "../World.h"
#include "../components/Appearance.h"
#include "../components/Inventory.h"
#include "../components/Memory.h"
#include "../components/StorageConfiguration.h"
#include "../components/Transform.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>

#include <cstdint>
#include <string>
#include <vector>

namespace ecs {

	/// What the colony knows: its members' memories. A human who left the colony fetches nothing for its goals.
	[[nodiscard]] inline auto colonyMemories(World& world) {
		return world.view<Memory, ColonyMember>();
	}

	/// The storage containers any colonist remembers. A storage-to-storage pull may only source from a
	/// storage container the colony actually knows about (no god-view), mirroring how a loose pickup is gated
	/// on the pile being in memory. A storage container is recorded in memory by its Appearance defName +
	/// Position (the same key VisionSystem's Pass 2 uses when it sees it). A colony-placed/-built storage
	/// container is normally already in memory.
	///
	/// A memo for one pass (an AI update, a UI model refresh): a storage container's answer is worked out the
	/// first time it is asked about after invalidate(), one probe of each colonist's memory, and later
	/// questions about it read the memo. Storage containers nobody asks about cost nothing. Indexed by entity index
	/// and stamped with the pass, so a warm memo allocates nothing.
	class ColonyStorageKnowledge {
	  public:
		void invalidate() { ++m_pass; }

		[[nodiscard]] bool knows(World& world, const assets::AssetRegistry& reg, EntityID container) {
			const uint32_t index = getIndex(container);
			if (index >= m_answers.size()) {
				m_answers.resize(index + 1);
			}
			Answer& answer = m_answers[index];
			if (answer.pass != m_pass || answer.container != container) {
				answer = {m_pass, container, workOut(world, reg, container)};
			}
			return answer.known;
		}

#ifdef DEVELOPMENT_BUILD
		/// Storage containers worked out since construction; tests read it to show each asked one is worked
		/// out once per pass, and unasked ones not at all.
		uint64_t workedOut = 0;
#endif

	  private:
		struct Answer {
			uint64_t pass = 0;
			EntityID container = kInvalidEntity;
			bool	 known = false;
		};

		[[nodiscard]] bool workOut(World& world, const assets::AssetRegistry& reg, EntityID container) {
#ifdef DEVELOPMENT_BUILD
			++workedOut;
#endif
			const auto* appearance = world.getComponent<Appearance>(container);
			const auto* containerPos = world.getComponent<Position>(container);
			if (appearance == nullptr || containerPos == nullptr || world.getComponent<StorageConfiguration>(container) == nullptr) {
				return false;
			}
			const uint32_t defNameId = reg.getDefNameId(appearance->defName);
			if (defNameId == 0) {
				return false;
			}
			for (auto [colonist, memory, member] : colonyMemories(world)) {
				(void)colonist;
				if (memory.knowsWorldEntity(containerPos->value, defNameId)) {
					return true;
				}
			}
			return false;
		}

		uint64_t			m_pass = 1;
		std::vector<Answer> m_answers;
	};

	/// Does any colonist remember a harvestable whose yield is this item (e.g. a tree for Wood)?
	/// Colony "availability" = the union of colonist memories (no god-view). A goal created from
	/// this is still only fulfilled by a colonist that actually remembers the source.
	[[nodiscard]] inline bool colonyKnowsHarvestableSource(World* world, const assets::AssetRegistry& reg, uint32_t yieldDefNameId) {
		const auto harvestable = static_cast<uint16_t>(1U << static_cast<size_t>(assets::CapabilityType::Harvestable));
		for (auto [colonist, memory, member] : colonyMemories(*world)) {
			(void)colonist;
			for (uint32_t source : reg.harvestablesYielding(yieldDefNameId)) {
				for (uint64_t key : memory.worldEntitiesOfDef(source)) {
					if ((memory.getWorldEntity(key)->capabilityMask & harvestable) != 0) {
						return true;
					}
				}
			}
		}
		return false;
	}

	/// Does a colonist hold a tool of this type in a hand, on the belt, or in the pack? It is inventoryHoldsToolType,
	/// the test WorkSources puts to the colonist deciding a cut, asked of every colonist. Colonists never fetch a
	/// tool, so one in a storage container or on the ground cuts nothing. An empty type needs no tool.
	[[nodiscard]] inline bool colonyHoldsToolType(World& world, const assets::AssetRegistry& reg, const std::string& toolType) {
		if (toolType.empty()) {
			return true;
		}
		for (auto [colonist, inventory, member] : world.view<Inventory, ColonyMember>()) {
			(void)colonist;
			if (inventoryHoldsToolType(inventory, reg, toolType)) {
				return true;
			}
		}
		return false;
	}

} // namespace ecs
