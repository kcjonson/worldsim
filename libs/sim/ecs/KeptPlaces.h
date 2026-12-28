#pragma once

// What somebody never forgets for want of room, though he saw it longest ago: what is marked, what anybody's work has a claim
// on, his own bed, and where his own tools are (docs/design/game-systems/colonists/memory.md, How Much They Remember).
// For every caller that has somebody remember a thing (Memory::rememberWorldEntity).

#include "EntityID.h"
#include "PlaceKey.h"
#include "components/Memory.h"

#include <unordered_map>
#include <unordered_set>

namespace ecs {

	class World;

	/// Of one moment: what anybody's work has a claim on, and everybody's beds. Gathered when first asked.
	class PlacesInUse {
	  public:
		explicit PlacesInUse(const World& world)
			: world(world) {}

		[[nodiscard]] bool isClaimed(const PlaceKey& key);
		[[nodiscard]] bool isBedOf(EntityID colonist, const PlaceKey& key);

	  private:
		void gather();

		const World&											   world;
		bool													   isGathered = false;
		std::unordered_set<PlaceKey>							   claimed;
		std::unordered_map<EntityID, std::unordered_set<PlaceKey>> beds; // by owner
	};

	/// Of one moment too. Nothing is gathered for a memory with room left, since nobody asks.
	class KeptPlaces {
	  public:
		KeptPlaces(const World& world, EntityID holder)
			: world(world),
			  holder(holder),
			  own(world) {}
		/// With `inUse` for all who look in one pass.
		KeptPlaces(const World& world, EntityID holder, PlacesInUse& inUse)
			: world(world),
			  holder(holder),
			  own(world),
			  shared(&inUse) {}

		[[nodiscard]] bool	  contains(const PlaceKey& key);
		[[nodiscard]] Keeping operator()(const PlaceKey& key, const KnownWorldEntity&) { return contains(key) ? Keeping::Always : Keeping::None; }

	  private:
		const World& world;
		EntityID	 holder;
		PlacesInUse	 own;
		PlacesInUse* shared = nullptr;
	};

} // namespace ecs
