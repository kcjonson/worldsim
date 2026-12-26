#pragma once

// The things that hold chunks, and the chunks each holds (docs/technical/world-coordinates.md section 9). One
// registry, the world's: a holder takes its chunks from the ground keeper when it registers and as it moves, through
// setPosition, and gives them back when it goes, so nothing sweeps the holders to rebuild a list. A mover holds by its
// ranges; anything else by its ChunkHolder, the chunks its footprint box covers (ChunkHolding.h writes it).

#include "EntityID.h"
#include "components/ChunkHolder.h"

#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldPoint.h>
#include <world/globe/GroundKeeper.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace ecs {

	class World;

	class ChunkHolds {
	  public:
		ChunkHolds() = default;
		ChunkHolds(const ChunkHolds&) = delete;
		ChunkHolds& operator=(const ChunkHolds&) = delete;
		ChunkHolds(ChunkHolds&& other) noexcept;
		ChunkHolds& operator=(ChunkHolds&& other) noexcept;
		/// Gives every hold back to the keeper, which must outlive the world.
		~ChunkHolds();

		/// Hold every holder's chunks with `ground` from now on, given back to the one before. Null holds nowhere and still
		/// keeps each holder's ask.
		void attach(world::globe::GroundKeeper* ground);

		/// Register `entity`, at `at`, as a mover of range R: it takes the chunks within moverNearRange(R) and gives
		/// back those past moverFarRange(R). Called again with another R, it takes and gives back by the new one.
		void holdAsMover(EntityID entity, world::WorldPoint at, float rangeMeters);

		/// Register `entity`, at `at`, as holding the chunks `footprint` covers there under `kind`, or move its hold to
		/// them; a new kind takes every chunk under itself before the old kind gives them back, so none unloads between.
		/// setChunkHolder's; nothing else calls it.
		void holdFootprint(EntityID entity, world::HoldKind kind, world::WorldPoint at, const Footprint& footprint);

		/// setPosition's hook: a holder that moved takes and gives back its chunks; for an entity that holds nothing it is an
		/// index read.
		void moved(EntityID entity, world::WorldPoint at);

		/// Give back every chunk `entity` holds and forget it; nothing for an entity that holds none.
		void release(EntityID entity);

		[[nodiscard]] bool holds(EntityID entity) const { return find(entity) != nullptr; }

		/// The end-of-tick check: every holder whose Location was written without setPosition, and every ChunkHolder written
		/// past setChunkHolder.
		[[nodiscard]] std::vector<EntityID> strayHolders(const World& world) const;

	  private:
		struct Holder {
			EntityID							entity = kInvalidEntity;
			world::HoldKind						kind = world::HoldKind::Mover;
			world::WorldPoint					at;
			float								rangeMeters = 0.0F;
			/// A footprint holder's box; none for a mover.
			std::optional<Footprint>			footprint;
			/// None while nothing is attached.
			std::optional<world::globe::GroundKeeper::HoldId> hold;
		};

		[[nodiscard]] const Holder* find(EntityID entity) const;
		[[nodiscard]] Holder*		find(EntityID entity);
		Holder&						add(EntityID entity, world::HoldKind kind);

		[[nodiscard]] static world::globe::GroundAsk askOf(const Holder& holder);
		void										 ask(Holder& holder);

		void releaseAll();

		/// A holder's slot in `holders`, plus one, by entity index; zero for none. Read on every setPosition, so no hash.
		std::vector<uint32_t> slotOfIndex;
		std::vector<Holder>	  holders;
		world::globe::GroundKeeper* ground = nullptr;
	};

} // namespace ecs
