#pragma once

// RegionClearing - keeps ground clear through marks (MarkRegistry): a building site's, a field's, a part of a floor's
// being taken up, and a built door's doorway. A region goes by the entity it belongs to. Every look reads its ground in full, and all
// the looks of one pass share one walk over the loose piles and crates. Between passes only what the last look found is
// kept.

#include "../EntityID.h"
#include "../GoalTaskRegistry.h"
#include "../SpawnedThings.h"

#include <globe/SpaceGrid.h>
#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace world::globe {
	class GroundKeeper;
} // namespace world::globe

namespace assets {
	class PlacementExecutor;
} // namespace assets

namespace construction {
	class ConstructionWorld;
} // namespace construction

namespace fields {
	class FieldStore;
} // namespace fields

namespace ecs {

	class World;
	struct ResourceStack;

	/// How far past a foundation site's ring its scan for blockers reads: the farthest any placed collider reaches, so a
	/// trunk standing outside with its foot on the site is found. A site holds its chunks out to it, so no chunk its scan
	/// reads unloads under it.
	[[nodiscard]] float siteScanReachMeters();

	/// The box round `site` widened by `reach` on every side: its corners, in its own frame.
	[[nodiscard]] world::PointRing siteCorners(const FootprintBounds& site, float reach);

	/// The outline of every field, in id order.
	[[nodiscard]] std::vector<FootprintBounds> fieldFootprints(const fields::FieldStore& fieldStore);

	/// The ground what is carried off is not set down on: the construction sites, the built doors' doorways, and the fields.
	[[nodiscard]] std::vector<FootprintBounds>
	groundKeptClear(const construction::ConstructionWorld& constructionWorld, const fields::FieldStore* fieldStore);

	/// What keeps a field from being clear.
	struct FieldLeft {
		struct Kind {
			uint32_t defNameId = 0;
			uint32_t count = 0;
		};
		std::vector<Kind> standing;	 // in the order they were met
		uint32_t		  loose = 0; // piles, crates, and small stones, those that wait to be hauled to storage included
		bool			  isKnown = false; // the field was looked over, with every chunk under it placed
	};

	/// How far past the edge of the ground kept clear a thing taken off it goes.
	inline constexpr float kSetDownMarginMeters = 0.5F;

	class RegionClearing {
	  public:
		struct Left {
			bool nothingStanding = true; // nothing to harvest, and every chunk under it placed
			bool nothingLoose = true;	 // nothing to carry off
		};

		void setConstructionWorld(const construction::ConstructionWorld* newConstructionWorld) { constructionWorld = newConstructionWorld; }
		void setFields(const fields::FieldStore* newFieldStore) { fieldStore = newFieldStore; }
		void setPlacementData(const assets::PlacementExecutor* placement, const world::globe::GroundKeeper* chunkGround) {
			placementExecutor = placement;
			ground = chunkGround;
		}

		/// Round a pass over every region. What a cancelled site changes during one has the set-down spots found again at
		/// the next, since others were judged before it.
		void beginPass(World& world);
		void endPass();

		/// Look over the ground of `owner`, a building site (its blueprint's) or a part of a floor.
		///
		/// On a site stands every harvestable on it (FootprintBounds::overlappedBy), placed flora and spawned harvestables
		/// alike, those outside the ring with a body over it included. Loose is a crate, or a pile or a placed thing that can
		/// be carried, that the blueprint asks for no more of. On a part of a floor only piles and crates are looked for.
		Left follow(World& world, EntityID owner, const FootprintBounds& outline, MarkedFor purpose);

		/// Look over the field `owner` stands for. It goes by where a thing stands, so a trunk leaning in from outside is
		/// left. Goods storage would take are left to ordinary hauling, and gear laid by to sleep to the sleeper.
		void followField(World& world, EntityID owner, const world::PointRing& outline);
		/// What the last look at that field found.
		[[nodiscard]] FieldLeft leftOn(EntityID owner) const;
		/// What a field of `outline` would have to clear now. Nothing is kept or marked.
		[[nodiscard]] FieldLeft wouldClear(World& world, const world::PointRing& outline);

		/// Match the marks of `owner` to what the last look found, each a child of `rootGoalId`: its umbrella, its
		/// Deconstruct goal, or its field's; a doorway has none. Where a loose thing goes is found as it is marked, and again
		/// when the structures or the fields' outlines change or while nowhere was. Nothing with no mark system.
		void mark(World& world, EntityID owner, std::optional<uint64_t> rootGoalId);

		/// Let go every mark `owner` holds, and forget its ground.
		void drop(World& world, EntityID owner);

		/// Have what lies in a built door's doorway carried off, as from a site (doors.md).
		void clearDoorways(World& world);

		/// Times ground was looked for to set a loose thing down on, since construction.
		[[nodiscard]] std::uint64_t setDownSearches() const { return setDownSearchCount; }

	  private:
		struct OnRegion {
			uint32_t		  defNameId = 0;
			world::WorldPoint position;
			EntityID		  crate = kInvalidEntity; // the crate it is, if one
		};
		struct Region {
			EntityID			  owner = kInvalidEntity;
			FootprintBounds		  outline;
			MarkedFor			  purpose = MarkedFor::BuildSite;
			std::vector<OnRegion> standing;
			std::vector<OnRegion> loose;
			uint32_t			  leftLying = 0; // loose things on a field that somebody else sees to
			bool				  isPlaced = false; // every chunk under it
		};
		/// What the set-down spots depend on. The nav mesh's epoch counts for a thing with no spot alone.
		struct SpotTriggers {
			std::uint64_t structures = 0;
			std::uint64_t fields = 0;
			std::uint64_t closedDoors = 0;
			std::uint64_t meshEpoch = 0;
		};

		struct Lying {
			EntityID				  thing = kInvalidEntity;
			world::WorldPoint		  point;
			geometry::globe::SpaceBox box; // round the point
		};

		struct ClearedDoorway {
			EntityID		 door = kInvalidEntity;
			world::PointRing corners;
		};

		[[nodiscard]] static FieldLeft leftOf(const Region& region);

		/// The doorway `thing`, a pile or a crate, is to be carried out of; none where it reaches into none, or the door is
		/// ordered down.
		[[nodiscard]] std::optional<ClearedDoorway> doorwayClearedOf(const World& world, EntityID thing) const;

		/// Find all there is on `region` anew.
		void read(World& world, Region& region);
		/// Every pile and crate there is, into `piles` and `crates`; once in a pass, and anew for each look outside one.
		void lookAtLoose(World& world);
		/// Those of them that are to be carried off, each into the region `regionOf` gives for it; null where there is none.
		template <typename RegionOf>
		void findLoose(World& world, const RegionOf& regionOf);
		void findPile(World& world, Region& region, const Lying& pile);
		/// Whether ordinary hauling takes `stack`, lying on a field, to storage, or a sleeper takes it up again.
		bool isSeenToByOthers(const World& world, const ResourceStack& stack, uint32_t defNameId, const world::WorldPoint& at);
		/// Whether ordinary hauling takes shared goods of `defNameId` lying at `at` to storage, a pile's or a placed thing.
		bool isTakenToStorage(const World& world, uint32_t defNameId, const world::WorldPoint& at);
		/// Any but one to be installed there or where it lies. One in somebody's arms is still where he lifted it, until he
		/// sets it down or carries it to its placement: work begun before then would have him set it down off that ground,
		/// metres away.
		void findCrate(World& world, Region& region, const Lying& crate) const;
		/// What was placed or spawned on a building site or a field; false when a chunk under it has no flora placed yet.
		bool findPlaced(World& world, Region& region);

		[[nodiscard]] SpotTriggers triggersNow(World& world) const;

		const construction::ConstructionWorld* constructionWorld = nullptr;
		const fields::FieldStore*			   fieldStore = nullptr;
		const assets::PlacementExecutor*	   placementExecutor = nullptr;
		const world::globe::GroundKeeper*	   ground = nullptr;

		std::map<EntityID, Region> regions;
		std::vector<Lying>		   piles; // each in its view's order
		std::vector<Lying>		   crates;
		/// Where the storage stands that takes each kind of goods asked about since the piles were looked at.
		std::map<uint32_t, std::vector<world::WorldPoint>> storageByKind;
		bool					   isPassing = false;
		bool					   hasLooked = false; // in this pass
		SpawnedHarvestables		   spawnedHarvestables;
		SpotTriggers			   spotsFoundAt;
		SpotTriggers			   passBeganAt;
		std::uint64_t			   setDownSearchCount = 0;
		bool					   warnedNoMarks = false;
	};

} // namespace ecs
