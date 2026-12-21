#pragma once

// The things that hold chunks, and the chunks each holds (docs/technical/world-coordinates.md section 9). One
// registry, the world's: a holder takes its chunks from the chunk manager when it registers and as it moves, through
// setPosition, and gives them back when it goes, so nothing sweeps the holders to rebuild a list. A mover holds by its
// ranges; anything else by its ChunkHolder, the chunks its footprint box covers.

#include "EntityID.h"
#include "components/ChunkHolder.h"

#include <world/chunk/ChunkCoordinate.h>
#include <world/chunk/ChunkHold.h>
#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace world {
	class ChunkManager;
}

namespace ecs {

	class World;

	class ChunkHolds {
	  public:
		ChunkHolds() = default;
		ChunkHolds(const ChunkHolds&) = delete;
		ChunkHolds& operator=(const ChunkHolds&) = delete;
		ChunkHolds(ChunkHolds&& other) noexcept;
		ChunkHolds& operator=(ChunkHolds&& other) noexcept;
		/// Gives every hold back to the manager, which must outlive the world.
		~ChunkHolds();

		/// Hold every holder's chunks in `manager` from now on, given back to the one before. Null holds nowhere and
		/// still keeps each holder's chunks.
		void attach(world::ChunkManager* manager);

		/// Register `entity`, at `at`, as a mover of range R: it takes the chunks within moverNearRange(R) and gives
		/// back those past moverFarRange(R). Called again with another R, it takes and gives back by the new one.
		void holdAsMover(EntityID entity, world::WorldPoint at, float rangeMeters);

		/// Register `entity`, at `at`, as holding the chunks `footprint` covers there under `kind`, or move its hold to
		/// them; a new kind gives every chunk back under the old one first. setChunkHolder's; nothing else calls it.
		void holdFootprint(EntityID entity, world::HoldKind kind, world::WorldPoint at, const Footprint& footprint);

		/// setPosition's hook: a holder that moved takes and gives back its chunks. A mover's write that leaves its
		/// spans where they were is two span compares, and one for an entity that holds nothing is an index read; a
		/// footprint holder's box is laid again.
		void moved(EntityID entity, world::WorldPoint at);

		/// Give back every chunk `entity` holds and forget it; nothing for an entity that holds none.
		void release(EntityID entity);

		[[nodiscard]] bool holds(EntityID entity) const { return find(entity) != nullptr; }

		/// The chunks `entity` holds, in the order it took them; empty for one that holds none.
		[[nodiscard]] std::span<const world::ChunkCoordinate> chunksOf(EntityID entity) const;

		/// The end-of-tick check: every holder whose chunks are not what its Location gives, so a position written
		/// without setPosition (a mover's near range's chunks not all held, or a held chunk past its far range; a
		/// footprint holder's chunks not its box's), and every ChunkHolder written past setChunkHolder.
		[[nodiscard]] std::vector<EntityID> strayHolders(const World& world) const;

	  private:
		struct Holder {
			EntityID							entity = kInvalidEntity;
			world::HoldKind						kind = world::HoldKind::Mover;
			float								nearMeters = 0.0F;
			float								farMeters = 0.0F;
			world::ChunkSpan					nearSpan;
			world::ChunkSpan					farSpan;
			/// A footprint holder's box; none for a mover.
			std::optional<Footprint>			footprint;
			std::vector<world::ChunkCoordinate> chunks;
		};

		[[nodiscard]] const Holder* find(EntityID entity) const;
		[[nodiscard]] Holder*		find(EntityID entity);
		Holder&						add(EntityID entity, world::HoldKind kind);

		/// Take the near span's chunks the holder lacks and give back the ones past its far span.
		void reach(Holder& holder, world::WorldPoint at);
		/// Take the chunks the holder's box covers at `at` that it lacks and give back the rest.
		void cover(Holder& holder, world::WorldPoint at);

		void releaseAll();

		/// A holder's slot in `holders`, plus one, by entity index; zero for none. Read on every setPosition, so no hash.
		std::vector<uint32_t> slotOfIndex;
		std::vector<Holder>	  holders;
		world::ChunkManager*  manager = nullptr;
	};

	/// The one write of a ChunkHolder: sets the component and moves the entity's hold to the chunks its footprint covers
	/// round its Location, which it must have. setPosition moves the hold after; a reshape or a turn calls this again.
	void setChunkHolder(World& world, EntityID entity, ChunkHolder holder);

	/// The box round `position` holding it and every point of `outline`, widened by `marginMeters` each side.
	[[nodiscard]] Footprint footprintAround(world::WorldPoint position, std::span<const world::WorldPoint> outline, float marginMeters);

	/// A structure's kind of hold: Site for a removal order or a blueprint not yet built, Building otherwise.
	[[nodiscard]] world::HoldKind structureHoldKind(const World& world, EntityID entity);

	/// Hold the chunks under a structure's outline, as structureHoldKind's kind; it must have its Structure.
	void holdAsStructure(World& world, EntityID entity, std::span<const world::WorldPoint> outline, float marginMeters);

	/// A finished blueprint's site becomes a Building, its footprint kept.
	void holdAsBuilt(World& world, EntityID entity);

	/// Hold the chunks under an item's body at its turn, as a Crate while it is Packaged and as Furniture once installed.
	/// Called again whenever either changes.
	void holdAsItem(World& world, EntityID entity);

} // namespace ecs
