#pragma once

// OwnedElsewhereModel - what a colonist owns and doesn't have on them, grouped by where it is: each storage container, a
// colonist who has it, and the ground. The dossier's Inventory tab shows it, and it is read only while that tab is.
// Finding where things are walks every inventory and pile, so it's done again on an interval, and at once when an owner
// changes or the colonist picks up or puts down a unique item.
// See /docs/design/game-systems/colonists/equipment.md (Inventory tab).

#include <ecs/EntityID.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <tuple>
#include <unordered_set>
#include <vector>

namespace ecs {
	class World;
}

namespace world_sim {

	/// Things in one place that are alike: of one definition and one material, which is their colour too.
	struct OwnedThings {
		std::string name; // "Shirt, Material One"
		std::string defName;
		std::string material;
		std::size_t count = 0;

		/// Whether they are alike, however many there are, and their order in a place: by name.
		[[nodiscard]] auto kind() const { return std::tie(name, defName, material); }

		bool operator==(const OwnedThings&) const = default;
	};

	struct OwnedPlace {
		ecs::EntityID			 holder = ecs::kInvalidEntity; // kInvalidEntity is the ground
		std::string				 name;						   // "Ana's Storage Box", "Shelf", "With Bob", "On the ground"
		std::vector<OwnedThings> things;					   // an entry for each kind, by name
		std::size_t				 count = 0;					   // of the things, not the kinds
		bool					 open = true;

		bool operator==(const OwnedPlace&) const = default;
	};

	struct OwnedElsewhere {
		std::vector<OwnedPlace> places; // their own containers, other containers, other colonists, then the ground
		std::size_t				total = 0;

		bool operator==(const OwnedElsewhere&) const = default;
	};

	class OwnedElsewhereModel {
	  public:
		static constexpr float kRefreshInterval = 0.5F;

		/// True when what is owned elsewhere, or where, changed, and on the first call after invalidate() or for another colonist.
		[[nodiscard]] bool refresh(const ecs::World& world, ecs::EntityID colonist, float deltaTime);

		/// Closes an open place, or opens a closed one.
		void toggle(ecs::EntityID holder);

		/// Read it again on the next refresh, whatever the interval.
		void invalidate() { stale = true; }

		[[nodiscard]] const OwnedElsewhere& owned() const { return data; }

	  private:
		OwnedElsewhere					  data;
		std::unordered_set<ecs::EntityID> closed;
		std::vector<ecs::EntityID>		  onThem; // the unique items and the crate they had at the last look
		std::vector<ecs::EntityID>		  onThemNow;
		ecs::EntityID					  shownFor = ecs::kInvalidEntity;
		std::uint64_t					  ownerRevision = 0;
		float							  timeSinceRefresh = 0.0F;
		bool							  stale = true;
	};

} // namespace world_sim
