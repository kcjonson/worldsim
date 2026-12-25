#pragma once

// Vision System for Colonist Observation
// Updates colonist Memory components by observing nearby world entities.
// Also discovers shore points (land beside water) that can fulfill needs.
// See /docs/design/game-systems/colonists/memory.md for design details.

#include "../ISystem.h"
#include "../PlaceKey.h"
#include "../EntityID.h"
#include "../spatial/PointIndex.h"

#include <vision/SightTunables.h>

#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace assets {
	class PlacementExecutor;
	class SpatialIndex;
}

namespace construction {
	class ConstructionWorld;
}

namespace world::globe {
	class GroundKeeper;
}

namespace ecs {

struct Appearance;
struct Knowledge;
struct Memory;

/// Updates colonist Memory by observing nearby world entities and terrain features.
/// Queries PlacementExecutor for PlacedEntities within each colonist's sight radius.
/// Also scans chunks for shore points (land beside water) with the Drinkable and Washable capabilities.
/// Priority: 45 (runs early, before needs decay and AI decisions)
///
/// Needs a TimeSystem in the same world: a mover's sighting is stamped with the game clock.
///
/// Performance: Throttled to run every N frames (default 5) since colonists don't
/// move fast enough to need per-frame vision updates.
///
/// Every observer sees the whole disc of his sight radius: nothing stands in its way until vision::globe's bodies are
/// joined here.
class VisionSystem : public ISystem {
  public:
	void update(float deltaTime) override;

	/// The sight tunables (sight-softening.md 9). The setter clamps every field to its range.
	[[nodiscard]] const vision::SightTunables& sightTunables() const { return tunables; }
	void setSightTunables(const vision::SightTunables& next) { tunables = vision::clampedToRanges(next); }

	[[nodiscard]] int priority() const override { return 45; }
	[[nodiscard]] const char* name() const override { return "Vision"; }

	/// Set how often vision updates run (default: every 5 frames)
	/// At 60fps, 5 frames = 12 vision updates/second, which is plenty
	void setUpdateInterval(uint32_t frames) { m_updateInterval = frames; }
	[[nodiscard]] uint32_t updateInterval() const { return m_updateInterval; }

	/// The game time (TimeSystem::simulationSeconds) of the last pass, which stamps every mover it saw with it: a sighting
	/// stamped then is one an observer's sight holds now. None before the first pass.
	[[nodiscard]] std::optional<double> lastPassAt() const { return m_lastPassAt; }

	/// Set the placement executor for entity queries, read only in chunks the chunk manager has placed
	/// (GroundKeeper::isPlaced). Must be called, with the ground, before update() can function
	void setPlacementData(assets::PlacementExecutor* executor) { m_placementExecutor = executor; }

	/// Set the chunk manager for shore discovery and for which chunks are placed
	void setGround(const world::globe::GroundKeeper* chunkGround) { ground = chunkGround; }

	enum class DiscoveryKind : uint8_t { NewKind, Recipe };

	/// A colonist saw a kind of thing for the first time, or learned a recipe by it ("Aha!").
	struct Discovery {
		EntityID	  colonist = kInvalidEntity;
		DiscoveryKind kind = DiscoveryKind::NewKind;
		/// NewKind: the AssetRegistry id of the kind seen. Recipe: of the recipe's first output.
		uint32_t definition = 0;
		/// Recipe: its label.
		std::string recipeLabel;
	};
	using DiscoveryObserver = std::function<void(const Discovery& discovery)>;

	/// Hears the discoveries each pass of update() makes, once the pass is over. rememberArea's look is silent.
	void addDiscoveryObserver(DiscoveryObserver observer) { m_discoveryObservers.push_back(std::move(observer)); }

	/// The walls and openings a colonist remembers once he has seen them. Null: none.
	void setConstructionWorld(const construction::ConstructionWorld* world) { constructionWorld = world; }

	/// An observer's sight as of vision's last pass.
	struct SightShape {
		world::WorldPoint center;
		float			  radius = 0.0F; // meters

		/// Whether `point` is in his sight while he stands at `standing`.
		[[nodiscard]] bool holds(world::WorldPoint standing, world::WorldPoint point) const;
	};

	/// Empty for an entity vision has not observed.
	[[nodiscard]] std::optional<SightShape> sightShape(EntityID observer) const;

	/// Give `observer` the things in the plain disc of `radiusMeters` round `center`, silently: what he
	/// learns there is told to no discovery observer. The landing crew's memory of the landing area
	/// (player-visibility.md 3.8): no occluder is read and no shape built, so it agrees with the plain
	/// disc the seen record commits (sight-softening.md 5.3). Leaves his sight shape alone.
	void rememberArea(EntityID observer, world::WorldPoint center, float radiusMeters);

  private:
	/// Ensure synthetic terrain definitions are registered (called once on first update)
	void ensureTerrainDefinitionsRegistered();

	/// The built walls and openings within `radiusMeters` of `center`, into memory (vision-architecture D4).
	void rememberStructures(world::WorldPoint center, float radiusMeters, Memory& memory) const;

	/// What the disc of `radiusMeters` round `center` shows, into memory: reconciliation, then placed entities, ECS
	/// entities (movers among them, stamped with the game time), and shore.
	void lookOver(EntityID observer, world::WorldPoint center, float radiusMeters, Memory& memory, Knowledge* knowledge);

	assets::PlacementExecutor*							  m_placementExecutor = nullptr;
	const world::globe::GroundKeeper*					  ground = nullptr;

	// Cached defNameId for shore points (registered on first update)
	uint32_t m_shoreDefNameId = 0;
	uint16_t m_shoreCapabilityMask = 0;
	bool	 m_terrainDefsRegistered = false;

	/// The observer learns `defNameId`; when it is new, it and the recipe it unlocks join m_learnedScratch.
	void learn(EntityID observer, Knowledge& knowledge, uint32_t defNameId);

	std::vector<DiscoveryObserver> m_discoveryObservers;
	// What lookOver learned, until update() tells the observers or rememberArea drops it.
	std::vector<Discovery> m_learnedScratch;

	const construction::ConstructionWorld* constructionWorld = nullptr;
	vision::SightTunables				   tunables;
	std::unordered_map<EntityID, SightShape> shapes; // the last pass's observers

	// A remembered entity in view that the placement index doesn't hold: forgotten unless pass 2
	// sees it in the ECS. Sorted by key for pass 2's lookup; reused across observers.
	struct StaleCandidate {
			PlaceKey		  key;
		world::WorldPoint position;
		uint32_t  defNameId = 0;
		bool	  seen = false;
	};
	std::vector<StaleCandidate> m_staleScratch;

	// The ECS entities with an Appearance, in the view's order, and where they stand, taken once before a pass's looks
	// (nothing a look does moves or adds one), with an index of them by place, so a look's pass 2 reads only those near
	// it rather than every one in the world.
	struct Seeable {
		EntityID		  entity = 0;
		world::WorldPoint point;
		const Appearance* appearance = nullptr;
	};
	void				  gatherSeeables();
	std::vector<Seeable>  seeables;
	PointIndex			  seeableIndex{*world::CellSize::fromMillimeters(32'000)};
	std::vector<std::uint64_t> nearSeeables;
	// The chunks within a look's sight, reused across looks.
	std::vector<world::ChunkCoordinate> chunksInSightScratch;
	struct PlacedChunk {
		world::ChunkCoordinate		coordinate;
		const assets::SpatialIndex* index = nullptr;
	};
	std::vector<PlacedChunk> placedInSightScratch;

	// The game time movers seen this pass are stamped with, read from the clock at the first such sighting.
	std::optional<double> m_sightingTime;
	// The game time of the last pass; none before the first.
	std::optional<double> m_lastPassAt;

	// Throttling: only update every N frames to reduce CPU overhead
	// Initialize to interval so first update() call executes immediately
	uint32_t m_frameCounter = 5;
	uint32_t m_updateInterval = 5; // Every 5 frames: 12 passes a second at 60 fps, 24 at 120
};

} // namespace ecs
