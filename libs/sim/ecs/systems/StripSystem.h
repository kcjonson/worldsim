#pragma once

// StripSystem - the strips of each field a colonist could work now (docs/technical/ground-state-and-strips.md, Keeping
// them). It hears what lies on a field from RegionClearing's tiles and what has been worked from WorkedGround, and cuts
// again only the strips under what changed, a fixed number an update. While a field has one that may be begun or one claimed
// it has a Till goal, under its Field goal, so whoever takes the last one keeps their goal to the end of it. A strip may be
// begun while the field is clear of all that its clearing counts, and its share of the seed in storage covers more than is
// tilled of it and unsown. It also begins the stretches
// colonists work, ends each once its worker no longer claims the strip, and joins one of the ended an update, in which
// nothing but that strip is cut; it looks at the ground for them as they come to it, and keeps what they find in their way
// closed until it is gone; and it shares out how much of the ground at strips' ends is asked about in an update.
//
// Priority 59: after ConstructionSystem (58), which reads the tiles, and before the decision (60). RoomDetectionSystem has
// 59 too, and systems of one priority run in no set order; neither reads anything of the other's.

#include "RegionClearing.h"

#include "../EntityID.h"
#include "../FieldSeed.h"
#include "../ISystem.h"
#include "../OpenStrips.h"

#include <core/BoxTree.h>
#include <fields/RowAxes.h>
#include <fields/StripCutter.h>
#include <fields/StripKey.h>
#include <polygon/Region.h>
#include <world/coordinates/WorldPoint.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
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

		/// In key order. Good until the next update.
		[[nodiscard]] std::span<const OpenStrip> openStrips(EntityID field) const;
		/// Those, for a query to choose among; null for no field. Good until the next update.
		[[nodiscard]] OpenStrips* stripsToChoose(EntityID field);
		/// What is left of the ground that may be asked about until the next update.
		[[nodiscard]] GroundAsks& groundAsks() { return asks; }
		[[nodiscard]] const OpenStrip*			 find(const fields::StripKey& key) const;
		/// Begins the work of `worker`, who claims that strip, at the end of its open ground nearest `from`, and up
		/// to the far end of that length. `from` is the end he was offered and not where he stands, which may be nearer another.
		/// The strip is cut first, so it may end elsewhere than when he chose it. True as well when he is at work on it already,
		/// and then he goes on from Stretch::reached(). False when nothing is open there, somebody else is at work on it, ground
		/// worked there is still to be joined, or the field isn't clear.
		bool beginStretch(EntityID worker, const fields::StripKey& key, const world::WorldPoint& from);
		/// The work of `worker` on that strip; null for none, or once it has ended. Good until the next is begun or joined.
		[[nodiscard]] const fields::Stretch* stretchOf(EntityID worker, const fields::StripKey& key) const;
		/// Where that work has come to, in the middle of his ground there; nullopt for none.
		[[nodiscard]] std::optional<world::WorldPoint> placeReached(EntityID worker, const fields::StripKey& key) const;
		/// WorkedGround::moveOn.
		[[nodiscard]] bool moveOn(EntityID worker, const fields::StripKey& key, double millimeters);
		/// That half metre of a strip, counted from the strip's start, in the rows' millimetres.
		[[nodiscard]] geometry::TreeBox halfMetreBox(const fields::StripKey& key, std::int32_t halfMetre) const;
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
		/// Whether anybody who holds no strip of that field may take one: it is clear, has a crop, has all been cut once, and its share
		/// of the seed on hand covers more than is tilled of it and unsown. As of the last update.
		[[nodiscard]] bool mayBeginStrip(EntityID field) const;
		/// Whether `worker`, who holds that strip, may keep it: he is at work on it, or its field is clear.
		[[nodiscard]] bool mayKeepStrip(EntityID worker, const fields::StripKey& key) const;
		struct SeedShare {
			std::uint32_t onHand = 0;		  // units, for all the fields that take it
			double		  squareMeters = 0.0; // of this field, that its share covers
		};
		/// What mayBeginStrip goes by, of the seed as it was last counted (SeedCount); a seed no field took then is counted now, as
		/// for a crop picked in a pause. Nullopt with no crop.
		[[nodiscard]] std::optional<SeedShare> seedShareOf(const fields::Field& field) const;
		/// What that field wants of `item`: the seed of its crop for all of its ground that isn't Sown, and nothing of anything else.
		/// What stands in ground that is still to be cut, as in a new field drawn over a removed one's, isn't known of yet.
		[[nodiscard]] std::uint32_t seedWanted(EntityID field, std::uint32_t item) const;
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
		/// field and its strips, by entity.
		template <typename Add>
		void visitFields(const Add& add) const {
			for (const auto& [field, strips] : stripsOf) {
				add(field, strips.open);
			}
		}
		[[nodiscard]] std::int32_t groundAsksLeft() const { return asks.left; }
		[[nodiscard]] EntityID	   nextFieldToLookAt() const { return nextLookedAt; }
		[[nodiscard]] bool		   isFieldLookedAtInPart() const { return isTurnBegun; }

	  private:
		struct Tile {
			geometry::TreeBox				 box; // round it, in the field's rows
			std::uint32_t					 revision = 0;
			bool							 isKnown = false;
			std::vector<fields::ClosedStrip> closed; // in key order, each strip once
		};
		struct StripAreas {
			std::map<fields::StripKey, std::int64_t> squareMillimeters; // of each strip with any
			std::int64_t							 inAll = 0;

			void				 set(const fields::StripKey& key, double squareMeters);
			[[nodiscard]] double squareMeters() const;
		};
		struct FieldStrips {
			fields::RowAxes							  rows;
			std::vector<Tile>						  tiles;
			std::map<fields::StripKey, std::uint64_t> closed; // the half metres closed, of each strip whose tiles are all known
			OpenStrips								  open;
			StripAreas								  unworked; // neither Tilled nor Sown, closed or open
			StripAreas								  sown;
			bool									  mayBegin = false; // mayBeginStrip
			bool									  isCutOnce = false;
			std::optional<fields::StripCutter>		  cutter; // kept until nothing is left to cut, or ground is joined
			std::uint64_t							  goalId = 0;
			std::uint64_t							  storageVersion = 0; // of the storage its open strips were measured to
		};

		void endStretches();
		void dropLostFields();
		/// Whether the ground has changed in this update, by a stretch joined now or by what others have done since the last. Each is
		/// a whole update's work, so a stretch waits while they do: CropSystem ends its plantings one an update.
		bool joinGround();
		/// Whether there was any.
		bool cutAgainUnderJoined();
		void readTiles();
		void readTilesOf(const fields::Field& field, FieldStrips& strips, std::size_t& tilesLeft);
		void readTile(const fields::Field& field, FieldStrips& strips, std::size_t index, const TileGround& ground);
		/// One of those found closed, so that however many there are an update takes no longer.
		void lookAgain();
		[[nodiscard]] bool isTakenNow(const fields::RowAxes& rows, const fields::StripKey& key, std::int32_t halfMetre) const;
		/// But for one with a stretch, which is cut when that is joined: till then its ends stay as they are.
		void queueCut(const fields::StripKey& key);
		void cutNext();
		/// Its open ground, which `strips.open` has from then on.
		std::vector<geometry::RegionPolygon> cut(FieldStrips& strips, const fields::StripKey& key);
		[[nodiscard]] bool					 isAnyQueued(EntityID field) const;
		void lookAtStorage();
		void lookAtGround();
		void lookAtSeed();
		void								 countSeed();
		struct SharedSeed {
			const fields::Field* field = nullptr;
			double				 unitsPerSquareMeter = 0.0;
			double				 tilled = 0.0; // square metres, and unsown; none until the field has been cut once
			double				 covered = 0.0;
		};
		/// How `units` of the seed `item` are shared among the fields that take it: what is tilled of each comes first, in the order
		/// they were drawn, and then the rest of each, in that order.
		[[nodiscard]] std::vector<SharedSeed> shareSeed(std::uint32_t item, std::uint32_t units) const;
		void keepGoal(EntityID field, FieldStrips& strips);
		static void endGoal(FieldStrips& strips);
		/// By field, how far those at work on its strips have come.
		[[nodiscard]] std::map<EntityID, double> squareMetersUnderWay() const;
		/// What there is to sow, tilled or not. All of a field until its strips are cut.
		[[nodiscard]] double squareMetersUnsown(const fields::Field& field) const;
		/// Tilled or Sown of a field that has been cut once, what is under way counted.
		[[nodiscard]] static double
		squareMetersWorked(const fields::Field& field, const FieldStrips& strips, const std::map<EntityID, double>& underWay);
		[[nodiscard]] bool					 isFieldClear(EntityID field) const { return !isClear || isClear(field); }
		[[nodiscard]] bool					 claims(EntityID worker, const fields::StripKey& key) const;
		/// Whether anybody has a claim on a strip of that field, as its rows lie now, or a stretch on one is still to be joined.
		[[nodiscard]] bool isAnyHeld(EntityID field, std::int32_t rowMillidegrees) const;
		/// Whether a stretch that is ended and not yet joined, in whatever rows, lies over that strip.
		[[nodiscard]] bool isUnderEnded(const FieldStrips& strips, const fields::StripKey& key) const;

		const fields::StripCutter&				 cutterOf(const fields::Field& field, FieldStrips& strips);
		[[nodiscard]] const fields::Field*		 fieldOf(EntityID entity) const;
		[[nodiscard]] float						 storageMetersFrom(const OpenStrip& strip) const;
		void									 forgetQueued(EntityID field); // and what was found closed

		const fields::FieldStore*		fieldStore = nullptr;
		fields::WorkedGround*			worked = nullptr;
		GroundTakenOn					groundTaken;
		IsClear							isClear;
		TakenNow						takenNow;
		TurnUnder						turnUnder;
		std::map<EntityID, FieldStrips> stripsOf;
		std::set<fields::StripKey>		queue;	 // to be cut, each in its field's `closed` and none with a stretch
		std::deque<FoundClosed>			foundInTheWay;
		std::vector<world::WorldPoint>	storage; // every shared container's place, in their order
		std::uint64_t					storageVersion = 0;
		SeedCount						seeds;
		std::uint64_t					fieldsCounted = 0; // FieldStore::version and storageVersion when the seed was counted
		std::uint64_t					storageCounted = 0;
		std::size_t						stripsCutPerUpdate = kStripsCutPerUpdate;
		std::size_t						stripsCutCount = 0;
		GroundAsks						asks;
		EntityID	  nextLookedAt = kInvalidEntity; // the field whose turn to be looked at comes first, or the next after it
		bool		  isTurnBegun = false;			 // it has been looked at in part
		std::uint64_t turnEpoch = 0;				 // NavigationSystem::labelsEpoch the last look was in
	};

} // namespace ecs
