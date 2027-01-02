#pragma once

// RegionClearing - keeps ground clear through marks (MarkRegistry): a building site's, a field's, a part of a floor's
// being taken up, a built door's doorway, and the spot a crate is to be installed at. A region goes by the entity it
// belongs to. Every look at any but a field reads its ground in full, and all the looks of one pass share one walk over
// the loose piles and crates. Between passes only what the last look found is kept. A field can be of any size, so it is
// looked over a tile at a time, each tile's marks matched as it is read, and what is placed on one is read again only
// once something it was read from moved (fields-architecture.md, Rounds over the fields).

#include "../EntityID.h"
#include "../GoalTaskRegistry.h"
#include "../GroundOffSites.h"
#include "../MarkRegistry.h"
#include "../SetDownSpotCallback.h"
#include "../SpawnedThings.h"
#include "../WhereItGoes.h"
#include "../components/ResourceStack.h"

#include <assets/placement/RemovalCursor.h>
#include <globe/SpaceGrid.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldPoint.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <utility>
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

	class MarkSystem;
	class World;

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
		std::vector<Kind> standing;	 // in the order they were met, a rock nobody can clear included
		uint32_t		  loose = 0; // piles, crates, and small stones, those that wait to be hauled to storage included
		bool			  isKnown = false; // the field was looked over whole, with every chunk under it placed

		[[nodiscard]] bool isClear() const { return isKnown && standing.empty() && loose == 0; }
	};

	/// Something in the way of work on a field, whoever is to clear it: a tree, a plant, a boulder, furniture, loose goods.
	struct GroundTaken {
		world::WorldPoint position;
		world::PointRing  outline; // what it blocks, as the nav mesh cuts it; empty where it blocks nothing and takes its position alone

		auto operator<=>(const GroundTaken&) const = default;
	};

	/// A tile of a field as its round last read it.
	struct TileGround {
		world::PointRing		 corners;
		std::uint32_t			 revision = 0;	// moves with `taken` and nothing else
		bool					 known = false; // read, with every chunk placed that something could lean in from
		/// On every tile an outline reaches: what was placed or installed, then plants that are entities and loose goods,
		/// each in the order of their places.
		std::vector<GroundTaken> taken;
	};

	/// How far past the edge of the ground kept clear a thing taken off it goes.
	inline constexpr float kSetDownMarginMeters = 0.5F;

	class RegionClearing {
	  public:
		struct Left {
			bool nothingStanding = true; // nothing to harvest, and every chunk under it placed
			bool nothingLoose = true;	 // nothing to carry off
		};

		void setConstructionWorld(const construction::ConstructionWorld* newConstructionWorld) {
			constructionWorld = newConstructionWorld;
			offFields.reset();
		}
		void setFields(const fields::FieldStore* newFieldStore) {
			fieldStore = newFieldStore;
			offFields.reset();
		}
		void setPlacementData(assets::PlacementExecutor* placement, const world::globe::GroundKeeper* chunkGround) {
			placementExecutor = placement;
			ground = chunkGround;
			removals = {};
			for (auto& [owner, field] : followedFields) {
				for (KeptTile& tile : field.kept) {
					tile.from.reset();
				}
			}
		}

		/// The ground a pile or a crate covers as it is drawn, about its point. Unset: its point alone.
		using ThingGround = std::function<GroundBox(EntityID thing)>;
		void setThingGround(ThingGround newThingGround) { thingGround = std::move(newThingGround); }
		/// Where a crate set down at a point lands.
		void setPackagedSetDown(SetDownSpotCallback callback) { packagedSetDown = std::move(callback); }

		/// Round a pass over every region. What a cancelled site changes during one has the set-down spots found again at
		/// the next, since others were judged before it.
		void beginPass(World& world);
		void endPass();

		/// Look over the ground of `owner`, a building site (its blueprint's), a part of a floor, or the rectangle a crate is to
		/// be installed on.
		///
		/// On a site stands every harvestable on it (FootprintBounds::overlappedBy), placed flora and spawned harvestables
		/// alike, those outside the ring with a body over it included. Loose is a crate, or a pile or a placed thing that can
		/// be carried, that the blueprint asks for no more of. On a part of a floor only piles and crates are looked for.
		/// A placement is held by every other crate, pile, and placed thing that can be carried whose ground is on the rectangle.
		Left follow(World& world, EntityID owner, const FootprintBounds& outline, MarkedFor purpose);

		/// Before a round over the fields: note where the piles and crates lie.
		void beginFieldRound(World& world);
		/// Look over the next tile of the field `owner` stands for, and match its marks there; whether that was the last one.
		/// With another outline than last time it lets the marks go and begins again. It goes by where a thing stands, so a
		/// trunk leaning in from outside is left. Goods that storage they can be brought to takes, and that the
		/// player lets somebody stock, are left to ordinary hauling, and gear laid by to sleep to the sleeper.
		bool followField(World& world, EntityID owner, const world::PointRing& outline, uint64_t rootGoalId);
		/// What was found the last time that field was looked over whole.
		[[nodiscard]] FieldLeft leftOn(EntityID owner) const;
		/// Whether nothing was left to clear on that field then, which all work on its ground waits for. False before its first
		/// round is over. What leans in from outside isn't the field's to clear and holds nothing up.
		[[nodiscard]] bool isClear(EntityID owner) const;
		/// The ground taken on that field, by tile; none before its first round.
		[[nodiscard]] std::span<const TileGround> groundTaken(EntityID owner) const;
		/// What is in the way now on the box round `about`, by the rule the tiles go by, whose round may be seconds old; none
		/// before the field's first round.
		[[nodiscard]] std::vector<GroundTaken> takenNow(World& world, EntityID owner, const world::PointRing& about);
		/// Take away what grows in the box round `about`, and where `isWorked` holds, of the groundcover.
		void turnUnder(const world::PointRing& about, const std::function<bool(const world::WorldPoint&)>& isWorked);
		/// What a field of `outline` would have to clear now. Nothing is kept or marked.
		[[nodiscard]] FieldLeft wouldClear(World& world, const world::PointRing& outline);

		/// Match the marks of `owner` to what the last look found, each a child of `rootGoalId`: its umbrella, its
		/// Deconstruct goal; a doorway has none. Where a loose thing goes is found as it is marked, and again
		/// when the structures or the fields' outlines change or while nowhere was. Nothing with no mark system.
		void mark(World& world, EntityID owner, std::optional<uint64_t> rootGoalId);

		/// Let go every mark `owner` holds, and forget its ground.
		void drop(World& world, EntityID owner);
		[[nodiscard]] bool isFollowed(EntityID owner) const { return regions.contains(owner); }

		/// Have what lies in a built door's doorway carried off, as from a site (doors.md).
		void clearDoorways(World& world);

		/// Times ground was looked for to set a loose thing down on, since construction.
		[[nodiscard]] std::uint64_t setDownSearches() const { return setDownSearchCount; }
		/// Times what is placed on a tile of a field was read, since construction.
		[[nodiscard]] std::uint64_t placedReads() const { return placedReadCount; }

	  private:
		struct OnRegion {
			uint32_t		  defNameId = 0;
			world::WorldPoint position;
			EntityID		  crate = kInvalidEntity; // the crate it is, if one
		};
		/// Part of a region's box, in its outline's millimetres: from `low` up to `end` and not on it, so nothing is on two.
		struct Tile {
			geometry::Vec2i64 low;
			geometry::Vec2i64 end;
		};
		struct Region {
			EntityID			  owner = kInvalidEntity;
			FootprintBounds		  outline;
			MarkedFor			  purpose = MarkedFor::BuildSite;
			std::optional<Tile>	  tile = std::nullopt; // the part looked at; all of it with none
			std::vector<OnRegion> standing;
			std::vector<OnRegion> loose;
			std::vector<OnRegion> fixed = {};	 // on a field, what blocks it and nobody can clear: no mark is made of it
			uint32_t			  leftLying = 0; // loose things on a field that somebody else sees to
			bool				  isPlaced = false; // every chunk under it
			std::vector<GroundTaken> taken;			 // on a field's tile alone, by loose goods and plants that are entities

			std::optional<GroundBox> spot = std::nullopt; // a placement's rectangle, in the outline's frame

			/// Whether `point` is on the part looked at.
			[[nodiscard]] bool holds(const world::WorldPoint& point) const;
			/// Whether something lying at `point` and covering `covered` is on a placement's rectangle.
			[[nodiscard]] bool isCoveredBy(const world::WorldPoint& point, const GroundBox& covered) const;
		};
		/// What the set-down spots depend on. The nav mesh's epoch counts for a thing with no spot alone.
		struct SpotTriggers {
			std::uint64_t structures = 0;
			std::uint64_t fields = 0;
			std::uint64_t closedDoors = 0;
			std::uint64_t placements = 0;
			std::uint64_t meshEpoch = 0;

			/// Whether the ground to set a thing down on is what it was at `other`, but for the mesh.
			[[nodiscard]] bool isSameGround(const SpotTriggers& other) const {
				return structures == other.structures && fields == other.fields && closedDoors == other.closedDoors &&
					   placements == other.placements;
			}
		};

		struct Lying {
			EntityID				  thing = kInvalidEntity;
			world::WorldPoint		  point;
			geometry::globe::SpaceBox box; // round the point
		};

		struct LooseThings {
			std::vector<Lying> piles; // each in its view's order
			std::vector<Lying> crates;
		};

		/// What the placement index holds on a region, and on a field's tile what is installed there.
		struct Placed {
			std::vector<OnRegion>	 standing;	// to harvest
			std::vector<OnRegion>	 carryable; // small stones; who sees to them is asked at every look
			std::vector<OnRegion>	 fixed;		// Region::fixed
			std::vector<GroundTaken> taken;		// of a field's tile alone
			bool					 isPlaced = true; // every chunk under it
			bool					 isTakenKnown = true;
		};

		/// All that `Placed` of a field's tile is read from, compared whole: while it is the same, what was found stays. What
		/// findPlaced comes to read besides must have its version in here, or be read at every look as findUnkept does, or a
		/// tile goes on showing what is gone. noteInstalled also asks who has a ResourceStack: an entity is made with its own and
		/// keeps it, so that needs no version.
		struct ReadFrom {
			struct Chunk {
				world::ChunkCoordinate coord;
				bool				   isPlaced = false;
				/// SpatialIndex::membershipVersion, which no two indices share; 0 unless placed, or a chunk only the camera
				/// holds would have a tile read, and a read decides how far a round gets in an update.
				std::uint64_t index = 0;

				bool operator==(const Chunk&) const = default;
			};
			std::vector<Chunk> chunks; // all that something could stand on and reach the tile
			std::uint64_t	   definitions = 0;
			std::uint64_t	   installed = 0;
			std::uint64_t	   installedParts = 0;

			bool operator==(const ReadFrom&) const = default;
		};

		/// What the marks on a tile were last matched to, and all else that matching it again would go by: while none of it
		/// differs, the marks are as they would be made.
		struct Matched {
			std::vector<RegionThing> things;
			uint64_t				 rootGoalId = 0;
			std::uint64_t			 marks = 0;		 // MarkRegistry::version
			std::uint64_t			 otherTiles = 0; // FollowedField::changes: tiles share the mark of a place on their line

			bool operator==(const Matched&) const = default;
		};

		struct KeptTile {
			std::optional<ReadFrom>	 from; // none before the first read
			geometry::globe::SpaceBox reached{}; // the tile, and all that something could stand on and reach it, as of that read
			Placed					 placed;
			std::vector<GroundTaken> takenBesides; // Region::taken of its last look
			SpotTriggers			 spotsFoundAt; // its own, since tiles are matched at different updates
			std::optional<Matched>	 matched;
		};

		struct FollowedField {
			Region					region; // what its last tile held
			std::size_t				nextTile = 0;
			FieldLeft				leftSoFar; // on the tiles this round has read
			FieldLeft				left;	   // on all of them, the last round
			std::vector<TileGround> tiles;
			std::vector<KeptTile>	kept; // for each of them
			std::uint64_t			changes = 0; // times a tile was matched to other things than before
		};

		struct ClearedDoorway {
			EntityID		 door = kInvalidEntity;
			world::PointRing corners;
		};

		static void addLeft(FieldLeft& left, const Region& region);

		/// Felling and clearing go on all the time, and a chunk has one version for its 512 m: each removal since the last
		/// call that no tile but those it stood near could have read moves the version they were read from on past it.
		void passOverRemovals();

		/// The doorway `thing`, a pile or a crate, is to be carried out of; none where it reaches into none, or the door is
		/// ordered down.
		[[nodiscard]] std::optional<ClearedDoorway> doorwayClearedOf(const World& world, EntityID thing) const;

		/// Find all there is on `region` anew.
		void read(World& world, Region& region, const LooseThings& looseThings);
		/// Find what no version tells of, anew at every look: loose goods, and plants that are entities. One of `looseThings`
		/// that no longer lies where it did is passed over.
		void findUnkept(World& world, Region& region, const LooseThings& looseThings);
		/// Every pile and crate there is; walked once in a pass, and anew for each look outside one.
		const LooseThings& lookAtLoose(World& world);
		/// Those that are to be carried off, each into the region `regionOf` gives for it; null where there is none.
		template <typename RegionOf>
		void findLoose(World& world, const LooseThings& looseThings, const RegionOf& regionOf);
		void findPile(World& world, Region& region, const Lying& pile);
		/// Whether ordinary hauling takes `stack`, lying on a field, to storage, or a sleeper takes it up again.
		bool isSeenToByOthers(const World& world, const ResourceStack& stack, uint32_t defNameId, const world::WorldPoint& at);
		/// Whether ordinary hauling takes shared goods of `defNameId` lying at `at` to storage, a pile's or a placed thing:
		/// some container in hauling's reach takes them, the nav mesh joins it to them, and somebody may stock them.
		bool isTakenToStorage(const World& world, uint32_t defNameId, const world::WorldPoint& at, bool isAwaited);
		/// Any but one to be installed there or where it lies; on a placement, any but its own. One in somebody's arms is
		/// still where he lifted it, until he sets it down or carries it to its placement: work begun before then would have
		/// him set it down off that ground, metres away.
		void findCrate(World& world, Region& region, const Lying& crate) const;
		/// Whether `crate`, carried to `at`, would land on the spot another is to be installed at.
		[[nodiscard]] bool landsOnAPlacement(EntityID crate, const world::WorldPoint& at) const;
		[[nodiscard]] GroundBox groundOf(EntityID thing) const { return thingGround ? thingGround(thing) : GroundBox{}; }
		/// The plants that are entities on a building site or a field, whose box is `around`.
		void findSpawned(World& world, Region& region, const geometry::globe::SpaceBox& around);
		/// What the placement index holds on a building site or a field. On a field's tile it goes by what readFrom gives and
		/// nothing else.
		[[nodiscard]] Placed   findPlaced(World& world, const Region& region) const;
		[[nodiscard]] ReadFrom readFrom(const World& world, const Region& region, const std::optional<ReadFrom>& last) const;
		/// Count `placed` in with what `region` holds.
		void addPlaced(World& world, Region& region, const Placed& placed);

		/// Note in `taken` what `placed`, standing at `at`, takes of a field's tile.
		static void
		noteTaken(const Region& region, const world::WorldPoint& at, const assets::PlacedEntity& placed, std::vector<GroundTaken>& taken);
		/// What stands on a field's tile, or leans over it, that is an entity and can't be harvested.
		static void noteInstalled(World& world, const Region& region, std::vector<GroundTaken>& taken);

		[[nodiscard]] SpotTriggers triggersNow(World& world) const;
		/// The mark system; null with none, which is warned of once.
		MarkSystem* marksOf(World& world);
		/// What was found on `region`, as its marks are to be matched to it. Its spots were last found at `foundAt`, and any
		/// looked for now go by `offSites`, made when the first one is.
		[[nodiscard]] std::vector<RegionThing> thingsToMark(
			World& world, MarkSystem& marks, const Region& region, const SpotTriggers& foundAt, std::optional<GroundOffSites>& offSites
		);

		const construction::ConstructionWorld* constructionWorld = nullptr;
		const fields::FieldStore*			   fieldStore = nullptr;
		assets::PlacementExecutor*			   placementExecutor = nullptr;
		const world::globe::GroundKeeper*	   ground = nullptr;
		/// What passOverRemovals has read. Held only while a field is followed, since the executor keeps what is unread.
		assets::RemovalCursor				   removals;

		ThingGround							   thingGround;
		SetDownSpotCallback					   packagedSetDown;

		std::map<EntityID, Region>		  regions; // all but the fields
		std::uint64_t					  placementsVersion = 0; // moves as a placement is followed, moved, or let go
		LooseThings						  passLoose;
		std::map<EntityID, FollowedField> followedFields;
		/// The round's own: wouldClear walks `passLoose` anew as the player draws, which must decide no mark.
		LooseThings					  roundLoose;
		std::optional<GroundOffSites> offFields; // kept from tile to tile while the ground stays as at offFieldsAt
		SpotTriggers				  offFieldsAt;
		/// Where the storage stands that takes each kind of goods asked about since the last read began; none for a kind nobody
		/// may stock.
		std::map<uint32_t, std::vector<StorageTaking>> storageByKind;
		bool					   isPassing = false;
		bool					   hasLooked = false; // in this pass
		SpawnedHarvestables		   spawnedHarvestables;
		SpotTriggers			   spotsFoundAt;
		SpotTriggers			   passBeganAt;
		std::uint64_t			   setDownSearchCount = 0;
		std::uint64_t			   placedReadCount = 0;
		bool					   warnedNoMarks = false;
	};

} // namespace ecs
