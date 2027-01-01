#pragma once

// What the player has set, as it stands between two updates. Only he changes it there, so what is unlike in two of these,
// one taken after an update and one before the next, is what he ordered between them.

#include "RecordedGame.h"

#include <assets/Entries.h>
#include <construction/ConstructionWorld.h>
#include <ecs/EntityID.h>
#include <ecs/MarkRegistry.h>
#include <ecs/components/Owner.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/WorkPriorities.h>
#include <ecs/systems/TimeSystem.h>
#include <fields/FieldStore.h>
#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ecs {
	class World;
}

namespace world_sim {

	struct PlayerState {
		struct PlayersMark {
			assets::EntryHandle<assets::MarkEntry> kind;
			std::string							   defName;
			world::WorldPoint					   position;
			std::optional<ecs::AnimalKey>		   creature;
			std::uint64_t						   goalId = 0;
		};
		struct Thing {
			std::string						 defName;
			world::WorldPoint				 position;
			float							 rotation = 0.0F;
			bool							 packaged = false;
			std::optional<world::WorldPoint> installAt;
			std::optional<float>			 installRotation;
			bool							 orderedApart = false;
		};
		struct Colonist {
			std::vector<ecs::WorkPriorities::SetRow> priorities;
			bool									 controlled = false;
			std::optional<world::WorldPoint>		 walksTo;
		};
		struct Floor {
			world::PointRing			  ring;
			geometry::Ring				  ringMillimeters; // in the frame at `origin`, its structure's
			world::WorldPoint			  origin;
			std::vector<world::PointRing> holes;
			std::string					  material;
			construction::FoundationId	  extensionOf = construction::kInvalidFoundation;
			bool						  orderedDown = false;
			bool						  removalPending = false;
		};
		struct Wall {
			world::WorldPoint		   from;
			world::WorldPoint		   to;
			geometry::Ring			   endsMillimeters; // in the frame at `origin`, its structure's
			world::WorldPoint		   origin;
			std::string				   material;
			std::string				   thickness;
			construction::FoundationId host = construction::kInvalidFoundation;
			bool					   orderedDown = false;
			// Pieces of one drawn wall share it, so a wall cut in two by another's end is no new one.
			std::pair<geometry::Vec2i64, geometry::Vec2i64> line;
		};
		struct Opening {
			construction::SegmentId	  wall = construction::kInvalidSegment;
			float					  along = 0.0F;
			std::string				  type;
			std::string				  thickness;
			bool					  orderedDown = false;
			construction::DoorSetting setting = construction::DoorSetting::Ordinary;
		};
		/// Of a station: what is left to make, in the order it is made in. A recipe limited to one material is a job of its
		/// own.
		struct Job {
			std::string	  recipe;
			std::uint32_t onlyMaterial = 0;
			std::uint32_t left = 0;
		};
		using Queue = std::vector<Job>;

		ecs::GameSpeed										   speed = ecs::GameSpeed::Normal;
		std::map<ecs::MarkTarget, PlayersMark>				   marks;
		std::map<ecs::EntityID, Queue>						   queues;
		std::map<ecs::EntityID, ecs::StorageConfiguration>	   storage;
		std::map<ecs::EntityID, ecs::Owner>					   owners;
		std::set<ecs::EntityID>								   communal;
		std::map<ecs::EntityID, Thing>						   things;
		std::map<ecs::EntityID, Colonist>					   colonists; // by id, which is the order they came in
		std::vector<ecs::WorkPriorities::SetRow>			   everyonesPriorities;
		std::map<construction::FoundationId, Floor>			   floors;
		std::map<construction::SegmentId, Wall>				   walls;
		std::map<construction::OpeningId, Opening>			   openings;
		std::map<fields::FieldId, fields::Field>			   drawnFields;
		std::uint64_t										   outfitsRevision = 0;
	};

	[[nodiscard]] PlayerState
	playerStateOf(const ecs::World& world, const construction::ConstructionWorld& construction, const fields::FieldStore& fields);

	/// The orders that make `after` out of `before`, in an order they can be given in.
	[[nodiscard]] std::vector<RecordedLine>
	ordersBetween(const PlayerState& before, const PlayerState& after, const assets::EntryLibrary& entries);

} // namespace world_sim
