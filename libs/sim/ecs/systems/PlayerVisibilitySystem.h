#pragma once

// Player visibility (player-visibility.md 3.3, sight-softening.md 6): feeds the seen record from every
// player colonist's sight each update and answers what the player may see. A colonist is an entity
// with the Colonist tag and Memory; his sight is what VisionSystem used on its last pass. Off the
// polygon path he holds a leg, the hull of the forest shapes he walked with, pending until it ends.
// On the polygon path each new shape goes into the record cut to its rim, swept back along his walk
// to the one before where it opens ground near the rim and an opaque wall was in reach; nothing else
// of his is pending.

#include "../EntityID.h"
#include "../ISystem.h"
#include "LastSeenDoors.h"
#include "VisionSystem.h"

#include <construction/ConstructionWorld.h>
#include <vision/globe/SeenArea.h>
#include <vision/globe/SightFeed.h>

#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <core/Vec2i64.h>
#include <globe/Place.h>
#include <globe/SpaceGrid.h>
#include <polygon/Polygon.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ecs {

	class DoorSystem;
	class World;

	class PlayerVisibilitySystem : public ISystem {
	  public:
		PlayerVisibilitySystem();

		void update(float deltaTime) override;

		// After VisionSystem, whose sight shapes it reads, and before anything that asks it.
		[[nodiscard]] int		  priority() const override { return 46; }
		[[nodiscard]] const char* name() const override { return "PlayerVisibility"; }

		// The landing area, seen before the crew exists: the sight polygon of `radiusMeters` round
		// `drop`, inscribed in the circle nav's landing limit circumscribes, committed now.
		void revealLanding(world::WorldPoint drop, float radiusMeters);

		// In the seen record or a pending shape.
		[[nodiscard]] bool isSeen(world::WorldPoint point) const;
		// In a player colonist's sight now, by vision's own test (VisionSystem::SightShape::holds):
		// within his sight radius of where he stands, in his polygon on the polygon path, and in the
		// forest shape of his sight placed where he stands (sight-softening.md 5.2).
		[[nodiscard]] bool isVisible(world::WorldPoint point) const;
		// The ground drawn bright for one colonist, in millimetres of a frame, and which of its sides are rim: side k runs from
		// outline[k] to the next vertex. A rim side draws the feather; a shadow side or a body face, on
		// the polygon path, draws none (sight-softening.md 7.2).
		struct DrawnShape {
			world::Frame	  frame;
			geometry::Ring	  outline;
			std::vector<bool> rim;
			// The opaque placed bodies he sees that stand whole inside his rim, each a ring of its own, grown to hold what
			// is drawn past the collider. His sight ends at their near sides, so the outline never holds them.
			std::vector<geometry::Ring> bodies;
			// The walls he sees some of, or of a door or window in them, which his sight ends at too, ascending: the cover sets
			// how dark what is drawn of them is. `wallsRevision` moves when they do.
			std::vector<construction::SegmentId> walls;
			std::uint64_t						 wallsRevision = 0;
		};
		// The ground drawn bright for `colonist` this frame (player-visibility.md 3.4, sight-softening.md
		// 6.3) with him drawn at `standing`, which may be a little behind where he is: off the polygon path the
		// eased forest shape round zero in the frame at `standing`, whose side offsets ease over rimEaseMm of
		// his walk from those drawn when his newest build arrived to that build's at
		// vision::drawnVisibleRadiusMm less rimEaseMm, every side rim; on the polygon path vision's polygon, in
		// the frame at its eye, cut to the sight polygon of vision::drawnVisibleRadiusMm round `standing` and
		// then to that eased shape, a side rim where it lies along either. Off the polygon path it lies in his
		// leg's ring; on it, it can reach up to `lead` past seen ground ahead of him, where the cover's unseen
		// fill hides it. The polygon is seen from where he truly is and is only ever cut, so drawn behind he is
		// lit nothing he hasn't seen. None when his sight is too small to hold a leg, or on the polygon path when
		// the shape round `standing` doesn't hold the polygon's eye, or a jump dropped the polygon (until vision
		// builds the next).
		// The shape is kept until his build, `standing`, his eased rim, or the tunables it reads change, and
		// the pointer is good until the next call for him or the next update.
		[[nodiscard]] const DrawnShape* drawnVisible(EntityID colonist, world::WorldPoint standing) const;
		// What DrawnShape::walls are walls of; null with no structures.
		[[nodiscard]] const construction::ConstructionWorld* construction() const { return constructionWorld; }
		// Whether the player sees `door` as open (rule 13, 3.6): as the last look of a player colonist that saw it did.
		// False for one never seen or gone.
		[[nodiscard]] bool isDoorSeenOpen(construction::OpeningId door) const { return doorsSeen.isOpen(door); }
		// Moves when an answer of isDoorSeenOpen changes, and only then.
		[[nodiscard]] std::uint64_t doorsSeenRevision() const { return doorsSeen.revision(); }
		// The whole outline is seen.
		[[nodiscard]] bool covers(const std::vector<world::WorldPoint>& outline) const;
		// The seen point on the segment from `from` to `to` nearest `to`; `to` when it is seen. None
		// when nothing on the segment is.
		[[nodiscard]] std::optional<world::WorldPoint> lastSeenToward(world::WorldPoint from, world::WorldPoint to) const;
		// Moves when the committed record does.
		[[nodiscard]] std::uint64_t epoch() const { return seen.epoch(); }

		// Boxes that together hold every place in `box` the cover leaves showing (player-visibility.md 3.4):
		// SeenArea::appendSeenBoxes, the record's and the pending shapes'. The unseen fill leaves only those showing, so a
		// colonist's bright shape needs no box of its own: any part of it past them is under the fill. Drawing and the
		// camera's chunk loads are bounded by them.
		void appendSeenBoxes(const geometry::globe::SpaceBox& box, std::vector<geometry::globe::SpaceBox>& out) const {
			seen.appendSeenBoxes(box, out);
		}
		// Where the committed record ends within `reachMeters` east, west, north, and south of a frame's origin, and a little
		// past, in its millimetres, seen ground on the left of each edge: the seen edge a use area's standing region is cut at.
		void
		appendSeenEdges(const world::Frame& around, double reachMeters, std::vector<std::pair<geometry::Vec2i64, geometry::Vec2i64>>& out) const;

		[[nodiscard]] const vision::globe::SeenArea& seenArea() const { return seen; }
		// The boxes where the committed record's edge changed since the last call (SeenArea::takeChangedBoxes),
		// for the cover, its one reader.
		void takeChangedBoxes(std::vector<geometry::globe::SpaceBox>& out) { seen.takeChangedBoxes(out); }

		// The dev toggle that turns player visibility off (player-visibility.md rule 18): with it on
		// the cover is not drawn. The record keeps growing either way.
		void			   setRevealed(bool on) { revealedFlag = on; }
		[[nodiscard]] bool revealed() const { return revealedFlag; }

		// The system when the player's input and sight rules apply: null when none is registered or reveal
		// is on, so a caller gates exactly when it is handed one.
		[[nodiscard]] static const PlayerVisibilitySystem* gate(World& world);
		// Whether to show `door` open: isDoorSeenOpen where gate() hands one, else its true state, or shut with no DoorSystem.
		[[nodiscard]] static bool showsDoorOpen(World& world, construction::OpeningId door);
		// Every door showsDoorOpen is true of.
		[[nodiscard]] static std::unordered_set<construction::OpeningId> doorsShownOpen(World& world);

		// The walls and openings whose footprints join the record once a colonist has seen them
		// (player-visibility.md 3.3, rule 22). Null: no structures. Does not take ownership.
		void setConstructionWorld(const construction::ConstructionWorld* world) { constructionWorld = world; }

		// Wall and opening footprints queued so far, each once.
		[[nodiscard]] std::size_t footprintsEntered() const { return enteredFootprints.size(); }
		// Test-only: how many eased forest shapes drawnVisible has built, one a colonist a frame of an ease.
		[[nodiscard]] std::uint64_t drawnForestBuildCount() const { return drawnForestBuilds; }
		// Test-only: the feed of a colonist the system follows, his legs and eased rim.
		[[nodiscard]] const vision::globe::SightFeed* feedOf(EntityID colonist) const;

	  private:
		struct Observer {
			vision::globe::SightFeed feed;
			bool					 present = false;
			// The build of his sight whose doors were last read.
			std::optional<std::uint64_t> doorsBuild;
		};

		void seeDoors(const VisionSystem::SightShape& shape, bool isNewLook, const DoorSystem& doors);
		// Queues the footprint of every structure the polygon of `shape` touched that has not gone in.
		void enterStructures(const VisionSystem::SightShape& shape);
		using Footprint = std::vector<geometry::globe::Place>; // closed
		void enterFootprint(const Footprint& ring);
		// The walls the polygon of `shape` touched, and those of the openings it did, ascending.
		[[nodiscard]] std::vector<construction::SegmentId> wallsSeen(const VisionSystem::SightShape& shape) const;
		// Rebuilds the footprints by structure when the construction world has changed.
		void refreshFootprints();

		// One colonist's drawn forest shape round zero for the side offsets it was built from, so a frame whose
		// offsets are those of the last builds nothing: every frame once the ease has ended.
		struct DrawnForest {
			vision::SideOffsets offsets{};
			geometry::Ring		forest;
		};
		const geometry::Ring& drawnForestFor(EntityID colonist, const vision::SideOffsets& offsets) const;

		// What drawnVisible last gave a colonist, and from what.
		struct DrawnKey {
			std::uint64_t		buildRevision	= 0;
			std::uint64_t		polygonRevision = 0;
			bool				holdsPolygon	= false;
			world::WorldPoint	standing;
			vision::SideOffsets offsets{};
			bool				hasOffsets = false;
			std::int64_t		sightMm	   = 0;
			std::int64_t		rimEaseMm  = 0;
			bool				operator==(const DrawnKey&) const = default;
		};
		struct DrawnCache {
			bool	   valid = false;
			bool	   drawn = false;
			DrawnKey   key;
			DrawnShape shape;
			// The polygon the shape's walls were taken from.
			std::optional<std::uint64_t> wallsPolygon;
		};

		vision::globe::SeenArea		 seen;
		mutable std::map<EntityID, DrawnCache> drawnCaches;
		mutable std::map<EntityID, DrawnForest> drawnForests;
		mutable std::uint64_t					drawnForestBuilds = 0;
		const VisionSystem*			 sweepVision = nullptr; // the vision the record's sweeps build their polygons with
		std::map<EntityID, Observer> observers;
		bool						 revealedFlag = false;
		LastSeenDoors				 doorsSeen;
		std::optional<std::uint64_t> doorsVersion; // DoorSystem::stateVersion as last read

		const construction::ConstructionWorld*								 constructionWorld = nullptr;
		std::uint64_t														 footprintVersion  = ~std::uint64_t{0};
		std::vector<Footprint>												 footprints; // nav's wall and opening rings, as built
		std::unordered_map<construction::SegmentId, std::vector<std::size_t>> footprintsBySegment;
		std::unordered_map<construction::OpeningId, std::vector<std::size_t>> footprintsByOpening;
		std::set<Footprint>													 enteredFootprints;
	};

} // namespace ecs
