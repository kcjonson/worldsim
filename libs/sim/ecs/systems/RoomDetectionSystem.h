#pragma once

// RoomDetectionSystem - derives room entities from the built-wall graph and keeps
// their identity stable across edits (building-construction D6).
//
// Each tick it cheaply polls ConstructionWorld::version(); when topology changed
// it re-runs detectRooms() and reconciles the result against its persistent room
// records: matching new faces to existing rooms by an unchanged outer ring, then
// by representative-point containment (so names survive edits), spawning entities for genuinely new
// rooms, updating moved ones, and destroying records whose face is gone. A newly
// formed room fires the room-formed callback (the toast seam; the engine layer
// never touches UI directly).
//
// All decisions are exact-integer and operate over vectors in stable order, so
// roomId/name assignment is deterministic across platforms (multiplayer).
//
// Priority 59: ConstructionWorld's Built flip happens via the app's completion
// callback (outside any system's update), so this only needs to observe the
// version bump on a later frame; running just after ConstructionSystem (58) keeps
// it grouped with the other construction work without depending on intra-frame
// ordering.

#include "../EntityID.h"
#include "../ISystem.h"

#include <construction/RoomDetection.h>

#include <core/Vec2i64.h>
#include <polygon/Polygon.h>
#include <world/coordinates/Frame.h>

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace construction {
	class ConstructionWorld;
}

namespace ecs {

	class RoomDetectionSystem : public ISystem {
	  public:
		RoomDetectionSystem() = default;

		void update(float deltaTime) override;

		[[nodiscard]] int		  priority() const override { return 59; }
		[[nodiscard]] const char* name() const override { return "RoomDetection"; }

		/// Inject the app-owned topology store. Called once from GameScene, the same
		/// place ConstructionSystem is wired. (Param is not named `world` to avoid
		/// confusion with ISystem's ECS `world` pointer.)
		void setConstructionWorld(construction::ConstructionWorld* newWorld) { constructionWorld = newWorld; }

		/// Fired once when a room is newly formed, with its ECS entity. GameScene
		/// wires this to a "Room formed" toast (the cross-layer seam; the sim lib
		/// must not include UI).
		using RoomFormedCallback = std::function<void(EntityID room)>;
		void setRoomFormedCallback(RoomFormedCallback callback) { onRoomFormed = std::move(callback); }

		/// A persistent room: its identity (id/name) and the geometry that lets the
		/// next reconcile recognize it. `entity` is the ECS mirror. The room is `ring`
		/// (CCW) minus `holes` (each CW), in `frame`, its structure's when it was detected; test points read in
		/// it with construction::pointInRoom.
		struct RoomRecord {
			uint64_t					roomId = 0;
			std::string					name;
			world::Frame				frame;
			geometry::Ring				ring;
			std::vector<geometry::Ring> holes;
			world::WorldPoint			rep;
			float						area = 0.0f; // display only
			geometry::Int128			areaDoubled; // exact 2x area net of holes; deterministic merge tiebreak key
			EntityID					entity = kInvalidEntity;
		};

		/// Current room records, in stable order. The supported read accessor for the
		/// room overlay/selection: the Room ECS component carries no polygon, so the
		/// fill ring and label anchor come from here. Live view; ids are monotonic.
		[[nodiscard]] const std::vector<RoomRecord>& rooms() const { return roomRecords; }

		/// The ConstructionWorld::version() the records are of.
		[[nodiscard]] std::uint64_t detectedVersion() const { return lastVersion; }

	  private:
		// Re-detect rooms and reconcile against roomRecords: match, update, spawn, retire.
		void reconcile();

		construction::ConstructionWorld*		 constructionWorld = nullptr;
		RoomFormedCallback						 onRoomFormed = nullptr;

		std::vector<RoomRecord> roomRecords;

		uint64_t nextRoomId = 1;	  // monotonic; reused ids would alias old entities
		uint64_t nameCounter = 0;	  // monotonic; "Room N" names never repeat
		uint64_t lastVersion = 0;	  // last ConstructionWorld version reconciled
		bool	 seenVersion = false; // false until the first reconcile runs
	};

} // namespace ecs
