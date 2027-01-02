#pragma once

// StripSystem - the strips of each field a colonist could work now (docs/technical/ground-state-and-strips.md, Keeping
// them): those to till, those of Tilled ground to sow, and those to reap, of what stands ripe there. It hears what lies on a
// field from RegionClearing's tiles and what has been worked from WorkedGround, and cuts again only the strips under what
// changed, a fixed number an update, the fields taking turns. While a field has one that may be begun or one claimed it has
// a Till, a Sow, or a Reap goal, under its Field goal, so whoever takes the last one keeps their goal to the end of it. A strip may be begun while
// the field is clear of all that its clearing counts: to till while the field's share of the seed in storage covers more
// than is tilled of it and unsown, and to sow while the day is warm enough and there is seed for it. Strips to sow are
// seldom as wide as those to till, so one is on offer only when nothing beside its Tilled ground is about to be tilled too.
// Nothing that lies on a field holds up reaping, and no strip of it to till is begun while any is left to reap. Those to
// reap lie in the rows their plants were sown in, whichever field had them then, each of one patch of ground and so of one
// planting; what one gives is set down where its work ends. It also begins the stretches colonists work, ends each once its
// worker no longer claims the strip, and joins one of the ended an update, in which nothing but that strip is cut; it looks
// at the ground for them as they come to it, and keeps what they find in their way closed until it is gone; it keeps the
// part of a unit of seed each field is owed; and it shares out how much of the ground at strips' ends is asked about in an
// update.
//
// Priority 59: after ConstructionSystem (58), which reads the tiles, and before the decision (60). RoomDetectionSystem has
// 59 too, and systems of one priority run in no set order; neither reads anything of the other's.

#include "RegionClearing.h"

#include "../DropResourceCallback.h"
#include "../EntityID.h"
#include "../FieldSeed.h"
#include "../GoalTaskRegistry.h"
#include "../ISystem.h"
#include "../OpenStrips.h"

#include <core/BoxTree.h>
#include <fields/FieldConfig.h>
#include <fields/RowAxes.h>
#include <fields/StripCutter.h>
#include <fields/StripKey.h>
#include <polygon/Region.h>
#include <world/coordinates/WorldPoint.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace fields {
	struct Field;
	struct Stretch;
	class FieldStore;
	class WorkedGround;
} // namespace fields

namespace ecs {

	struct Task;

	/// What the strips of a goal of that type are worked for; nullopt for one without strips.
	[[nodiscard]] std::optional<fields::StripWork> stripWorkOf(GoalType type);

	class StripSystem : public ISystem {
	  public:
		using GroundTakenOn = std::function<std::span<const TileGround>(EntityID field)>;
		using IsClear = std::function<bool(EntityID field)>;
		using TakenNow = std::function<std::vector<GroundTaken>(EntityID field, const world::PointRing& about)>;
		using TurnUnder = std::function<void(const world::PointRing& about, const std::function<bool(const world::WorldPoint&)>& isWorked)>;

		static constexpr std::size_t kStripsCutPerUpdate = 4;

		void update(float deltaTime) override;

		[[nodiscard]] int		  priority() const override { return 59; }
		[[nodiscard]] const char* name() const override { return "Strip"; }

		void setFields(const fields::FieldStore* newFields, fields::WorkedGround* newWorked) {
			fieldStore = newFields;
			worked = newWorked;
		}
		/// Where the ground taken on a field is told, by tile (RegionClearing::groundTaken).
		void setGroundTaken(GroundTakenOn newGroundTaken) { groundTaken = std::move(newGroundTaken); }
		/// How it is asked whether nothing is left to clear on a field (RegionClearing::isClear); without it every field is clear.
		void setIsClear(IsClear newIsClear) { isClear = std::move(newIsClear); }
		/// How what lies on a small part of a field now is asked (RegionClearing::takenNow); without it nothing does.
		void setTakenNow(TakenNow newTakenNow) { takenNow = std::move(newTakenNow); }
		/// How the grass on ground about to be worked goes (RegionClearing::turnUnder); without it there is none.
		void setTurnUnder(TurnUnder newTurnUnder) { turnUnder = std::move(newTurnUnder); }
		/// How what is reaped is set down, a stretch's at a time; without it that is lost.
		void setDropResourceCallback(DropResourceCallback callback) { onDropResource = std::move(callback); }

		/// In key order. Good until the next update. Of those to sow, the ones on offer.
		[[nodiscard]] std::span<const OpenStrip>
		openStrips(EntityID field, fields::StripWork work = fields::StripWork::Till) const;
		/// Those, for a query to choose among; null for no field. Good until the next update.
		[[nodiscard]] OpenStrips* stripsToChoose(EntityID field, fields::StripWork work = fields::StripWork::Till);
		/// What is left of the ground that may be asked about until the next update.
		[[nodiscard]] GroundAsks& groundAsks() { return asks; }
		[[nodiscard]] const OpenStrip*			 find(const fields::StripKey& key) const;
		/// Begins the work of `worker`, who claims that strip, at the end of its open ground nearest `from`, and up
		/// to the far end of that length. `from` is the end he was offered and not where he stands, which may be nearer another.
		/// The strip is cut first, so it may end elsewhere than when he chose it. True as well when he is at work on it already,
		/// and then he goes on from Stretch::reached(). False when nothing is open there, somebody else is at work on it, ground
		/// worked there is still to be joined, or the field isn't clear, which reaping doesn't ask. A sower has brought `seedUnits`,
		/// and takes of the field's credit what the ground needs beyond them.
		bool beginStretch(EntityID worker, const fields::StripKey& key, const world::WorldPoint& from, std::uint32_t seedUnits = 0);
		/// The work of `worker` on that strip; null for none, or once it has ended. Good until the next is begun or joined.
		[[nodiscard]] const fields::Stretch* stretchOf(EntityID worker, const fields::StripKey& key) const;
		/// Where that work has come to, in the middle of his ground there; nullopt for none.
		[[nodiscard]] std::optional<world::WorldPoint> placeReached(EntityID worker, const fields::StripKey& key) const;
		/// WorkedGround::moveOn.
		[[nodiscard]] bool moveOn(EntityID worker, const fields::StripKey& key, double millimeters);
		/// WorkedGround::spendSeed.
		void spendSeed(const fields::StripKey& key);
		/// That half metre of the strip of `stretch`, counted from the strip's start, in the rows' millimetres.
		[[nodiscard]] static geometry::TreeBox halfMetreBox(const fields::Stretch& stretch, std::int32_t halfMetre);
		/// Whoever works `stretch` comes to that half metre of its strip. What grows on his ground there is turned under.
		/// False when something is in the way: it stays closed then, and is looked at again until that is gone.
		bool enterHalfMetre(const fields::Stretch& stretch, std::int32_t halfMetre);
		/// The half metres found closed so, the next to be looked at again first.
		struct FoundClosed {
			fields::StripKey strip;
			std::int32_t	 halfMetre = 0;
		};
		[[nodiscard]] const std::deque<FoundClosed>& foundClosed() const { return foundInTheWay; }
		/// How much of a field is Tilled or Sown, in whole percents rounded down, what somebody is at work on counted as far as they
		/// have come. Ground something lies on is still to work, so a field with a rock on it stays short of 100. Nullopt until all of
		/// it has been cut once as its rows lie now.
		[[nodiscard]] std::optional<int> percentWorked(EntityID field) const;
		/// Whether anybody who holds no strip of that field may take one. To reap, whenever there are strips to. Else it is clear and
		/// has a crop. To till, it has all been cut once, its share of the seed on hand covers more than is tilled of it and unsown,
		/// and nothing is left to reap but strips found to have both ends off the mesh. To sow, it has all been cut once too, the day's
		/// mean is warm enough, and storage has some of its seed or its credit covers a unit's ground, or all there is to sow if that is
		/// less. As of the last update.
		[[nodiscard]] bool mayBeginStrip(EntityID field, fields::StripWork work = fields::StripWork::Till) const;
		/// Whether `worker`, who holds that strip, may keep it: he is at work on it, its field is clear, or it is to be reaped.
		[[nodiscard]] bool mayKeepStrip(EntityID worker, const fields::StripKey& key) const;
		struct SeedShare {
			std::uint32_t onHand = 0;		  // units, for all the fields that take it
			double		  squareMeters = 0.0; // of this field, that its share covers
		};
		/// What mayBeginStrip goes by, of the seed as it was last counted (SeedCount); a seed no field took then is counted now, as
		/// for a crop picked in a pause. Nullopt with no crop.
		[[nodiscard]] std::optional<SeedShare> seedShareOf(const fields::Field& field) const;
		/// The seed that field's strips for sowing are sown with; 0 while it has none.
		[[nodiscard]] std::uint32_t seedItemOf(EntityID field) const;
		/// What that field wants of `item`: the seed of its crop for all of its ground that isn't Sown, and nothing of anything else.
		/// What stands in ground that is still to be cut, as in a new field drawn over a removed one's, isn't known of yet.
		[[nodiscard]] std::uint32_t seedWanted(EntityID field, std::uint32_t item) const;
		/// The seed a field has had spent on it beyond the ground sown. Below 0 by a hair when a stretch's end took in a little more.
		struct SeedCredit {
			std::uint32_t crop = 0;
			double		  units = 0.0;
		};
		/// By field, those that have had any sown, for a checksum too.
		[[nodiscard]] const std::map<EntityID, SeedCredit>& seedCredits() const { return credits; }
		/// The units `worker` is to bring to sow a strip from that end of it: as many as its ground there takes, less the
		/// credit that is free for him. None when there is no seed on hand and that credit begins the strip, if not all of it.
		[[nodiscard]] std::uint32_t seedToBring(EntityID worker, const OpenStrip& strip, const world::WorldPoint& end) const;
		/// Whether `worker` may sow that strip from that end with no seed on them: the credit that is free for them covers a unit's
		/// ground, or all there is if that is less.
		[[nodiscard]] bool mayBeginOnCredit(EntityID worker, const OpenStrip& strip, const world::WorldPoint& end) const;
		/// The seed on hand of each crop grown. Counted again when a field or a shared container has come, gone, or changed, and
		/// every kUpdatesBetweenCounts updates, as nothing tells of what is put into a container.
		struct SeedCount {
			static constexpr int				   kUpdatesBetweenCounts = 10;
			std::map<std::uint32_t, std::uint32_t> onHand;
			std::map<std::uint32_t, std::uint32_t> wanted; // of the same seeds, by all the fields that take them together
			int									   updatesLeft = 0;
		};
		[[nodiscard]] const SeedCount& seedCount() const { return seeds; }
		/// Whether storage holds less of `item` than the fields want of it as seed, by the last count, and false before the first.
		/// For hauling, which may bring what something waits for from farther off than ordinary stock.
		[[nodiscard]] bool isSeedAwaited(std::uint32_t item) const;
		/// Of a strip with all its ground open.
		[[nodiscard]] float wholeStripSquareMeters() const;

		/// A count and never a timer, so every machine cuts the same strips at the same update.
		void					  setStripsCutPerUpdate(std::size_t count) { stripsCutPerUpdate = count; }
		[[nodiscard]] std::size_t stripsCut() const { return stripsCutCount; } // since it was made

		/// How far the looks at the ground at strips' ends have come, for a checksum of the simulation: `add` is called with each
		/// field and its strips of each work, by entity.
		template <typename Add>
		void visitFields(const Add& add) const {
			for (const auto& [field, strips] : stripsOf) {
				add(field, strips.till.open);
				add(field, strips.sow.open);
				add(field, strips.reap.open);
			}
		}
		[[nodiscard]] std::int32_t groundAsksLeft() const { return asks.left; }
		[[nodiscard]] EntityID	   nextFieldToCut() const { return nextCut; }
		[[nodiscard]] EntityID	   nextFieldToLookAt() const { return nextLookedAt; }
		[[nodiscard]] bool		   isFieldLookedAtInPart() const { return isTurnBegun; }

	  private:
		struct Tile {
			geometry::TreeBox				 box; // round it, in the field's rows
			std::uint32_t					 revision = 0;
			bool							 isKnown = false;
			bool							 isKnownForSowing = false; // `closed` has its strips for sowing too
			std::vector<fields::ClosedStrip> closed;				   // in key order, each strip once

			[[nodiscard]] bool isKnownFor(fields::StripWork work) const {
				return isKnown && (work == fields::StripWork::Till || isKnownForSowing);
			}
		};
		struct StripAreas {
			std::map<fields::StripKey, std::int64_t> squareMillimeters; // of each strip with any
			std::int64_t							 inAll = 0;

			void				 set(const fields::StripKey& key, double squareMeters);
			[[nodiscard]] double squareMeters() const;
		};
		struct WorkStrips {
			OpenStrips open; // on offer
			/// To sow alone: cut, and not on offer while ground in them is still to be tilled.
			std::map<fields::StripKey, OpenStrip> waiting;
			/// A bit for each of a strip's half metres: to till, those with open ground, and to sow, those and all up to the nearest
			/// closed one on either side.
			std::map<fields::StripKey, std::uint64_t> halfMetres;
			std::uint64_t							  goalId = 0;
			bool									  mayBegin = false; // mayBeginStrip

			void withdraw(const fields::StripKey& key) {
				open.erase(key);
				waiting.erase(key);
			}
			void erase(const fields::StripKey& key) {
				withdraw(key);
				halfMetres.erase(key);
			}
			void clear() {
				open.clear();
				waiting.clear();
				halfMetres.clear();
			}
		};
		/// Ground with a planting to reap, by its place in WorkedGround::patches().
		struct RipePatch {
			fields::StripSize				   size;
			bool							   isInReach = false; // it may lie on the field: if not, it has no strips there
			bool							   isOpened = false;  // its strips have been queued to be cut
			bool							   isPastRipe = false;
			std::uint64_t					   revision = 0; // of the patch, when its strips were last queued to be cut
			std::optional<fields::StripCutter> cutter;		 // kept as the field's own is
		};
		struct FieldStrips {
			fields::RowAxes							  rows;
			geometry::TreeBox						  box;		// round the field, in its rows
			std::uint32_t							  crop = 0; // what it is sown with: no strips for sowing without
			fields::StripSizes						  sizes{fields::StripSize{}};
			std::vector<Tile>						  tiles;
			std::map<fields::StripKey, std::uint64_t> closed; // the half metres closed, of each strip whose tiles are all known
			WorkStrips								  till;
			WorkStrips								  sow;
			WorkStrips								  reap;
			std::map<std::uint32_t, RipePatch>		  ripe;
			StripAreas								  unworked; // neither Tilled nor Sown, closed or open
			StripAreas								  sown;
			std::int64_t							  warmthDay = std::numeric_limits<std::int64_t>::min(); // that isWarm is of
			bool									  isWarm = false;
			bool									  isCutOnce = false;
			std::set<fields::StripKey>				  toSort; // those to sow that may have to wait now, or no longer
			fields::StripKey						  lastAskedOfWaiting;
			bool									  isTillingDue = false;	 // the field and its seed allow it, and nothing is left to reap
			bool									  isTillingHeld = false; // until those to sow are sorted for it
			std::optional<fields::StripCutter>		  cutter; // kept until nothing is left to cut, or ground is joined
			std::uint64_t							  storageVersion = 0; // of the storage its open strips were measured to

			[[nodiscard]] WorkStrips& of(fields::StripWork work) {
				return work == fields::StripWork::Till ? till : work == fields::StripWork::Sow ? sow : reap;
			}
			[[nodiscard]] const WorkStrips& of(fields::StripWork work) const {
				return work == fields::StripWork::Till ? till : work == fields::StripWork::Sow ? sow : reap;
			}
			[[nodiscard]] const fields::StripSize& sizeOf(const fields::StripKey& key) const {
				return key.work == fields::StripWork::Reap ? ripe.at(key.patch).size : sizes.of(key.work);
			}
			/// Whether that strip can be cut: every tile under it has been read, or its planting is to be reaped.
			[[nodiscard]] bool isKnown(const fields::StripKey& key) const {
				return key.work == fields::StripWork::Reap ? ripe.contains(key.patch) : closed.contains(key);
			}
		};

		void endStretches();
		/// Whether that work is still to be done, whoever does it.
		[[nodiscard]] bool isStillWanted(const fields::Stretch& stretch) const;
		void dropLostFields();
		/// Ground sown with another crop has other strips, for other seed.
		void followCrops();
		/// The strips of plantings that are gone go, and those of one that has begun to lose its yield say so.
		void followPlantings();
		/// Finds what has ripened on each field. In every update, as tilling waits for it from then on.
		void findRipe();
		[[nodiscard]] RipePatch ripePatchOn(const fields::Field& field, const FieldStrips& strips, std::uint32_t index) const;
		/// Queues the strips of it: of one patch an update.
		void openNextPatch();
		/// What a stretch that ended did is cut, and what that gives is set down where he came to.
		void reapGround(const fields::Stretch& stretch, const std::vector<geometry::RegionPolygon>& ground);
		/// Ground tilled beside what still stands would leave slivers, as strips to reap are seldom as wide as those to till.
		[[nodiscard]] bool isLeftToReap(EntityID field, const FieldStrips& strips) const;
		/// What a stretch that ended did is sown, and the seed left of it goes to the field's credit.
		void sowGround(const fields::Stretch& stretch, const std::vector<geometry::RegionPolygon>& ground);
		/// Whether the ground has changed in this update, by a stretch joined now or by what others have done since the last. Each is
		/// a whole update's work, so a stretch waits while they do: CropSystem ends its plantings one an update.
		bool joinGround();
		/// Whether there was any.
		bool cutAgainUnderJoined();
		void readTiles();
		void readTilesOf(const fields::Field& field, FieldStrips& strips, std::size_t& tilesLeft);
		void readTile(const fields::Field& field, FieldStrips& strips, std::size_t index, const TileGround& ground);
		/// What is closed of the strips for `work` that `tile` lies over, by it and the tiles about it.
		void closeUnderTile(const fields::Field& field, FieldStrips& strips, const Tile& tile, fields::StripWork work);
		/// One of those found closed, so that however many there are an update takes no longer.
		void lookAgain();
		[[nodiscard]] bool
		isTakenNow(const fields::RowAxes& rows, const fields::StripKey& key, const fields::StripSize& size, std::int32_t halfMetre) const;
		/// But for one with a stretch, which is cut when that is joined: till then its ends stay as they are. And for one to sow with
		/// no Tilled ground near it, as all of a new field's are.
		void queueCut(FieldStrips& strips, const fields::StripKey& key);
		/// Fields take turns, an update each, so a small one needn't wait for a large one. Not a strip each: a cutter is made anew
		/// for every field cut after ground was worked, and one update would make several.
		void cutNext();
		/// Its open ground, which `strips` has from then on.
		std::vector<geometry::RegionPolygon> cut(FieldStrips& strips, const fields::StripKey& key);
		[[nodiscard]] bool					 isAnyQueued(EntityID field) const;
		/// Or of a later field, where it has none.
		[[nodiscard]] std::set<fields::StripKey>::const_iterator firstQueued(EntityID field) const;
		void lookAtStorage();
		void lookAtGround();
		void lookAtSeed();
		void								 countSeed();
		/// Puts on offer the strips to sow that nothing is about to be tilled in, and takes back the others, but for those
		/// somebody holds: what was tilled later in one sown early would be a sliver left for another trip. They wait only while
		/// the field may be tilled, or somebody has the strip beside them, so what seed or ground stops short of is sown as it is.
		/// A fixed number an update. Tilling that opens waits until that is done, so none that is still on offer is beside it.
		void keepSowingBehindTilling();
		/// That strip has been cut, or is held or let go: those to sow that this may concern are to be sorted again.
		static void		   sortAgain(FieldStrips& strips, const fields::StripKey& changed);
		/// Whether it was put on offer or taken back.
		bool			   sortToSow(FieldStrips& strips, const fields::StripKey& key) const;
		[[nodiscard]] bool isBesideTilling(const FieldStrips& strips, const fields::StripKey& key) const;
		struct SharedSeed {
			const fields::Field* field = nullptr;
			double				 unitsPerSquareMeter = 0.0;
			double				 unsown = 0.0; // square metres
			double				 tilled = 0.0; // of `unsown`; none until the field has been cut once
			double				 covered = 0.0;
			double				 fromStorage = 0.0; // of `covered`, by seed on hand or carried and not by what is paid for
		};
		/// How `units` of the seed `item` are shared among the fields that take it: what is tilled of each comes first, in the order
		/// they were drawn, and then the rest of each, in that order. What `carried` has for a field is that field's already.
		[[nodiscard]] std::vector<SharedSeed>
		shareSeed(std::uint32_t item, std::uint32_t units, const std::map<EntityID, std::uint32_t>& carried) const;
		/// By field, the seed its sowers have on them for it.
		[[nodiscard]] std::map<EntityID, std::uint32_t> seedInSowersHands() const;
		/// The units of that field's credit that nobody else on the way to sow there counts on: each of them on what his strip takes
		/// beyond the seed he brings.
		[[nodiscard]] double creditFor(EntityID worker, EntityID field) const;
		/// Whether credit alone is worth setting out on: it covers a unit's ground, or all of `squareMeters` if that is less.
		[[nodiscard]] static bool isEnoughToBegin(double credit, double squareMeters, const CropSeed& seed);
		[[nodiscard]] bool isAnyOnHand(const CropSeed& seed) const;
		[[nodiscard]] bool mayBeginSowing(EntityID field, FieldStrips& strips);
		/// Whether the mean of this day where the field is lets its crop be sown. Worked out once a day.
		[[nodiscard]] bool isWarmEnough(const fields::Field& field, FieldStrips& strips) const;
		[[nodiscard]] std::uint32_t unitsWanted(const fields::Field& field, const CropSeed& seed) const;
		/// The square metres of `field` that seed spent on it already covers: its credit, and what those sowing it have spent.
		[[nodiscard]] double squareMetersPaidFor(const fields::Field& field, const CropSeed& seed) const;
		void keepGoal(EntityID field, FieldStrips& strips, fields::StripWork work);
		static void endGoal(WorkStrips& strips);
		/// By field, how far those tilling it have come.
		[[nodiscard]] std::map<EntityID, double> squareMetersUnderWay() const;
		/// What there is to sow, tilled or not. All of a field until its strips are cut.
		[[nodiscard]] double squareMetersUnsown(const fields::Field& field) const;
		/// Tilled or Sown of a field that has been cut once, what is under way counted.
		[[nodiscard]] static double
		squareMetersWorked(const fields::Field& field, const FieldStrips& strips, const std::map<EntityID, double>& underWay);
		[[nodiscard]] bool					 isFieldClear(EntityID field) const { return !isClear || isClear(field); }
		[[nodiscard]] bool					 claims(EntityID worker, const fields::StripKey& key) const;
		/// Whether anybody has a claim on a strip of that field for `work`, as its rows lie now, or a stretch on one is still to be
		/// joined.
		[[nodiscard]] bool isAnyHeld(EntityID field, std::int32_t rowMillidegrees, fields::StripWork work) const;
		/// Calls `visit` with each strip somebody claims, who, and the task that claims it, until it answers false.
		void visitClaims(const std::function<bool(EntityID worker, const fields::StripKey& strip, const Task& task)>& visit) const;
		/// Whether a stretch of the same work that is ended and not yet joined, in whatever rows, lies over that strip.
		[[nodiscard]] bool isUnderEnded(const FieldStrips& strips, const fields::StripKey& key) const;

		/// For tilling and sowing.
		const fields::StripCutter&				 cutterOf(const fields::Field& field, FieldStrips& strips);
		const fields::StripCutter&				 cutterFor(FieldStrips& strips, const fields::StripKey& key);
		[[nodiscard]] const fields::RowAxes&	 rowsOf(const FieldStrips& strips, const fields::StripKey& key) const;
		[[nodiscard]] const fields::Field*		 fieldOf(EntityID entity) const;
		[[nodiscard]] float						 storageMetersFrom(const OpenStrip& strip) const;
		void									 forgetQueued(EntityID field); // and what was found closed

		const fields::FieldStore*		fieldStore = nullptr;
		fields::WorkedGround*			worked = nullptr;
		GroundTakenOn					groundTaken;
		IsClear							isClear;
		TakenNow						takenNow;
		TurnUnder						turnUnder;
		DropResourceCallback			  onDropResource;
		std::map<EntityID, FieldStrips> stripsOf;
		std::map<EntityID, SeedCredit>	credits;
		std::set<fields::StripKey>		queue;	 // to be cut, each in its field's `closed` and none with a stretch
		std::deque<FoundClosed>			foundInTheWay;
		std::vector<fields::StripKey>	heldStrips; // claimed, or with a stretch, as of the last update; in order
		std::vector<world::WorldPoint>	storage; // every shared container's place, in their order
		std::uint64_t					storageVersion = 0;
		SeedCount						seeds;
		std::uint64_t					fieldsCounted = 0; // FieldStore::version and storageVersion when the seed was counted
		std::uint64_t					storageCounted = 0;
		std::map<EntityID, std::uint32_t> seedCarried; // seedInSowersHands then
		std::size_t						stripsCutPerUpdate = kStripsCutPerUpdate;
		std::size_t						stripsCutCount = 0;
		EntityID						nextCut = kInvalidEntity; // the field whose turn to be cut it is, or the next after it
		GroundAsks						asks;
		EntityID	  nextLookedAt = kInvalidEntity; // the field whose turn to be looked at comes first, or the next after it
		bool		  isTurnBegun = false;			 // it has been looked at in part
		std::uint64_t turnEpoch = 0;				 // NavigationSystem::labelsEpoch the last look was in
	};

} // namespace ecs
