#pragma once

// The placed item index (rotatable-placed-items.md 11.3): the installed parts items and the pending install targets,
// each with its collider, reserved region (collider unioned with clearance, section 4.2), and use areas in the world.
// Placement, the snap engine, the wall tool, the dev spawn, a crate's set-down, and whatever sends a colonist to use an
// item read it; nav, collision, and sight never do (installed items reach them as obstacles through
// ColliderEntityIndex), so a pending target is never an obstacle.
//
// Derived data, never saved: the installed items are the placed parts items ColliderEntityIndex's walk of the ECS reports
// (placedParts, flat items with no collider included), re-read when it moves, and the pending targets the crates the
// ECS holds with a target, diffed in place each refresh. An item the dev spawn has just put down, which the ECS reports
// only at the next tick, is held (hold) until the next refresh, which by then sees it. An item the player sets up is put
// in, one packed up taken out, and a crate's target put in or taken out as it happens (setInstalled, takeOut, setTarget),
// so the index is right between refreshes too.
// revision() moves on any change, so a reader settling on it (the still placement ghost) needs nothing else to notice an
// item installed, moved, turned, targeted, removed, blocked, or cleared.
//
// Each entry carries whether a colonist can use it (section 12): its standing region and its use state, which
// PlacedItemSystem works out and sets (setUse); a target just given is usable, or its spot would have been refused.

#include "EntityID.h"

#include <assets/PartsAsset.h>
#include <assets/UseAreaRoom.h>

#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace assets {
	class AssetRegistry;
	struct AssetDefinition;
}

namespace ecs {

	class ColliderEntityIndex;
	class World;

	/// An item's outlines: its collider rings and its reserved region's outer rings, each wound either way (a hole in the
	/// region is taken as filled, as a hole in the collider is), and each use area's polygons.
	struct ItemOutlines {
		std::vector<std::vector<glm::vec2>>		  collider;
		std::vector<std::vector<glm::vec2>>		  reserved;
		/// Each flat part's placed footprint (a mat, a crafting area's patch): no body, but ground the item covers.
		std::vector<std::vector<glm::vec2>>		  flat;
		std::vector<std::vector<assets::AreaPolygon>> useAreas;
		/// Each use area eroded on its own (assets::erodedArea), one a use area, put where the areas are.
		std::vector<assets::StandingRegion> erodedAreas;

		[[nodiscard]] bool empty() const { return collider.empty() && reserved.empty() && flat.empty() && useAreas.empty(); }
	};

	/// A parts def's outlines in the item's frame at turn 0; empty for any other def.
	[[nodiscard]] ItemOutlines itemOutlines(const assets::AssetDefinition& def);

	/// `local` put at `position` (metres in some frame) turned `turnRadians` (assets::placedRing), in that frame.
	[[nodiscard]] ItemOutlines placedOutlines(const ItemOutlines& local, glm::vec2 position, float turnRadians);

	/// Whether a colonist can use an item (section 12): some use area has room; none has and some use area ground is
	/// unexplored or not meshed; or none has (blocked).
	enum class UseState : std::uint8_t { Usable, Unexplored, Blocked };

	class PlacedItemIndex {
	  public:
		/// The outlines, boxes, and standing region of an entry are in metres in its frame, anchored at its position (its
		/// standing region's millimetres too).
		struct Entry {
			EntityID		  entity = kInvalidEntity; ///< kInvalidEntity for a held spawn
			std::string		  defName;
			world::WorldPoint position;
			world::Frame	  frame;
			float			  turnRadians = 0.0F;
			bool			  pending = false; ///< an install target, not yet installed
			ItemOutlines	  world;		   ///< in the frame
			glm::vec2	  lower{0.0F, 0.0F}; ///< the box of every outline and the position
			glm::vec2	  upper{0.0F, 0.0F};
			glm::vec2	  useLower{0.0F, 0.0F}; ///< the box of its use areas, or the position when it has none
			glm::vec2	  useUpper{0.0F, 0.0F};
			UseState	  use = UseState::Usable;
			bool		  judged = false; ///< its use has been worked out since it entered the index
			/// Some use area ground is unseen or not meshed, so seeing more may change its use.
			bool reachesUnexplored = false;
			/// Where a colonist may stand to use it, every use area's standing region together, as last worked out.
			assets::StandingRegion standing;
			std::uint64_t		   pass = 0; ///< the refresh that last saw it
		};

		/// Brings the index to the placed parts items `obstacles` reports and the crates with a target `world` holds,
		/// dropping the held spawns, and moves revision() when anything changed.
		void refresh(const ColliderEntityIndex& obstacles, World& world, const assets::AssetRegistry& registry);

		/// Holds an item given a spot before a refresh can see it (an item a dev spawn has just put down), as a pending
		/// entry, until the next refresh.
		void hold(const std::string& defName, world::WorldPoint position, float turnRadians, const assets::AssetRegistry& registry);

		/// Puts in `item`, just set up there. The next refresh finds it there itself.
		void setInstalled(EntityID item, const std::string& defName, world::WorldPoint position, float turnRadians, const assets::AssetRegistry& registry);
		/// Puts in the target `crate` has been given, in place of the one it had. The spot was judged to have room to use it
		/// as it was given, whatever the one before had. The next refresh keeps it while the ECS holds it.
		void setTarget(EntityID crate, const std::string& defName, world::WorldPoint position, float turnRadians, const assets::AssetRegistry& registry);
		/// Takes out `item`, installed or a crate's target, if it is in.
		void takeOut(EntityID item);

		/// The entries whose box (outlines and use areas) meets the box from `lower` to `upper` in `asked`, appended to `out`:
		/// installed and pending in entity order, then the held spawns.
		void query(const world::Frame& asked, glm::vec2 lower, glm::vec2 upper, std::vector<const Entry*>& out) const;

		/// `entity`'s entry, installed or pending.
		[[nodiscard]] const Entry* find(EntityID entity) const;
		/// The installed item standing exactly at `position`, the point a task aims at for it; null for none.
		[[nodiscard]] const Entry* installedAt(world::WorldPoint position) const;
		/// Every installed and pending entry, in entity order.
		template <typename Visit> void forEach(Visit&& visit) const {
			for (const auto& [key, entry] : entries) {
				visit(entry);
			}
		}

		[[nodiscard]] std::size_t	size() const { return entries.size() + heldSpawns.size(); }
		[[nodiscard]] std::uint64_t revision() const { return revisionCount; }

		/// The boxes of the entries added, moved, or removed by the last refresh and since the one before it: where an
		/// item's standing region may have changed because of them.
		[[nodiscard]] const std::vector<std::pair<world::WorldPoint, world::WorldPoint>>& changedBoxes() const { return changed; }

		/// Sets the use state and standing region of `entity`'s entry, installed or pending, moving revision() when its
		/// state changes. The state it had, or nothing on its first judgement (after a load, a reload, or a new item, when
		/// nothing was known before) or for an entity not held.
		std::optional<UseState>
		setUse(EntityID entity, bool pending, UseState use, assets::StandingRegion standing, bool reachesUnexplored);

		/// `defName`'s outlines at turn 0 (itemOutlines), kept until the registry reloads.
		[[nodiscard]] const ItemOutlines& outlinesOf(const std::string& defName, const assets::AssetRegistry& registry) const;

	  private:
		struct Key {
			EntityID entity = kInvalidEntity;
			bool	 pending = false;
			bool	 operator<(const Key& other) const;
		};
		using BucketKey = world::ChunkCoordinate;
		template <typename Visit> static void eachBucket(world::WorldPoint lower, world::WorldPoint upper, Visit&& visit);

		/// Puts `defName` at the spot under `key`, replacing an entry there that stands elsewhere; true when it changed.
		bool place(Key key, const std::string& defName, world::WorldPoint position, float turnRadians, const assets::AssetRegistry& registry);
		void unlist(const Key& key, const Entry& entry);

		std::map<Key, Entry>							   entries;
		/// Items a dev spawn has put down since the last refresh, before the ECS reports them.
		std::vector<Entry>								   heldSpawns;
		std::unordered_map<BucketKey, std::vector<Key>> buckets;
		std::vector<std::pair<world::WorldPoint, world::WorldPoint>> changed;
		std::size_t													 changedAtRefresh = 0; ///< the first of `changed`, up to the last refresh
		std::uint64_t									   revisionCount = 0;
		std::uint64_t									   pass = 0;
		std::uint64_t									   registrySeen = UINT64_MAX;
		std::uint64_t									   partsSeen = UINT64_MAX;

		mutable std::unordered_map<std::string, ItemOutlines> outlinesByDef;
		mutable std::uint64_t								  outlinesGeneration = UINT64_MAX;
	};

	/// How far `point` lies from `item`'s body, flat parts included, and its use areas; 0 on any of them.
	[[nodiscard]] float metersFromItem(const PlacedItemIndex::Entry& item, world::WorldPoint point);

} // namespace ecs
