#pragma once

// StripSystem - the strips of each field a colonist could work now (docs/technical/ground-state-and-strips.md, Keeping
// them). It hears what lies on a field from RegionClearing's tiles and what has been worked from WorkedGround, and cuts
// again only the strips under what changed, a fixed number an update. While a field has one open or claimed it has a Till
// goal, under its Field goal, so whoever takes the last one keeps their goal to the end of it.
//
// Priority 59: after ConstructionSystem (58), which reads the tiles, and before the decision (60). RoomDetectionSystem has
// 59 too, and systems of one priority run in no set order; neither reads anything of the other's.

#include "RegionClearing.h"

#include "../EntityID.h"
#include "../ISystem.h"
#include "../OpenStrip.h"

#include <core/BoxTree.h>
#include <fields/RowAxes.h>
#include <fields/StripCutter.h>
#include <fields/StripKey.h>
#include <world/coordinates/WorldPoint.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace fields {
	struct Field;
	class FieldStore;
	class WorkedGround;
} // namespace fields

namespace ecs {

	class StripSystem : public ISystem {
	  public:
		using GroundTakenOn = std::function<std::span<const TileGround>(EntityID field)>;

		void update(float deltaTime) override;

		[[nodiscard]] int		  priority() const override { return 59; }
		[[nodiscard]] const char* name() const override { return "Strip"; }

		void setFields(const fields::FieldStore* newFields, fields::WorkedGround* newWorked) {
			fieldStore = newFields;
			worked = newWorked;
		}
		/// Where the ground taken on a field is told, by tile (RegionClearing::groundTaken).
		void setGroundTaken(GroundTakenOn newGroundTaken) { groundTaken = std::move(newGroundTaken); }

		/// In key order. Good until the next update.
		[[nodiscard]] std::span<const OpenStrip> openStrips(EntityID field) const;
		[[nodiscard]] const OpenStrip*			 find(const fields::StripKey& key) const;
		/// Moves whenever anything openStrips(field) answers does.
		[[nodiscard]] std::uint64_t openVersion(EntityID field) const;
		/// Of a strip with all its ground open.
		[[nodiscard]] float wholeStripSquareMeters() const;

		/// A count and never a timer, so every machine cuts the same strips at the same update.
		void					  setStripsCutPerUpdate(std::size_t count) { stripsCutPerUpdate = count; }
		[[nodiscard]] std::size_t stripsCut() const { return stripsCutCount; } // since it was made

	  private:
		struct Tile {
			geometry::TreeBox				 box; // round it, in the field's rows
			std::uint32_t					 revision = 0;
			bool							 isKnown = false;
			std::vector<fields::ClosedStrip> closed; // in key order, each strip once
		};
		struct FieldStrips {
			fields::RowAxes							  rows;
			std::vector<Tile>						  tiles;
			std::map<fields::StripKey, std::uint64_t> closed; // the half metres closed, of each strip whose tiles are all known
			std::vector<OpenStrip>					  open;	  // in key order
			std::uint64_t							  openVersion = 0;
			std::optional<fields::StripCutter>		  cutter; // kept while there are strips to cut and nothing is joined
			std::uint64_t							  goalId = 0;
			std::uint64_t							  storageVersion = 0; // of the storage its open strips were measured to
		};

		void dropLostFields();
		void cutAgainUnderJoined();
		void readTiles(const fields::Field& field, FieldStrips& strips, std::size_t& tilesLeft);
		void readTile(const fields::Field& field, FieldStrips& strips, std::size_t index, const TileGround& ground);
		void cutNext();
		void lookAtStorage();
		void keepGoal(EntityID field, FieldStrips& strips);
		static void endGoal(FieldStrips& strips);
		/// Whether anybody has a claim on a strip of that field, as its rows lie now.
		[[nodiscard]] bool isAnyClaimed(EntityID field, std::int32_t rowMillidegrees) const;

		const fields::StripCutter&				 cutterOf(const fields::Field& field, FieldStrips& strips);
		[[nodiscard]] const fields::Field*		 fieldOf(EntityID entity) const;
		[[nodiscard]] float						 storageMetersFrom(const OpenStrip& strip) const;
		void									 forgetQueued(EntityID field);

		const fields::FieldStore*		fieldStore = nullptr;
		fields::WorkedGround*			worked = nullptr; // written only by taking what it joined
		GroundTakenOn					groundTaken;
		std::map<EntityID, FieldStrips> stripsOf;
		std::set<fields::StripKey>		queue; // to be cut, each in its field's `closed`
		std::vector<world::WorldPoint>	storage; // every shared container's place, in their order
		std::uint64_t					storageVersion = 0;
		std::size_t						stripsCutPerUpdate = 4;
		std::size_t						stripsCutCount = 0;
	};

} // namespace ecs
