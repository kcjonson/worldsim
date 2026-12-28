#pragma once

// The order tools (colony-orders.md, Bulk order: the order tools): Chop, Harvest, Mine, Hunt, and the rest of
// marks.xml's kinds, and Cancel, picked from the Orders menu. A tool takes the Rectangle gesture with no snapping: a
// drag marks every thing whose anchor is in the rectangle and which its kind takes (Hunt: every creature in sight
// standing in it), a click marks the thing or creature under the pointer or takes the player's mark off it, and Ctrl
// unmarks. Cancel takes the player's marks of any kind off. A hunted creature out of sight is found by its held badge
// (HuntSightings.h). No tool touches a region's mark. The tool stays on after a release; Esc drops a drag under way and
// then leaves the tool, and a right-click leaves it at once.

#include "scenes/game/world/PlayerSight.h"
#include "scenes/game/world/RectangleGesture.h"

#include <assets/AssetDefinition.h>
#include <assets/Entries.h>
#include <ecs/EntityID.h>
#include <ecs/MarkRegistry.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>
#include <world/rendering/DrawnMovers.h>

#include <glm/vec2.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace assets {
	class AssetRegistry;
	class PlacementExecutor;
	struct PlacedEntity;
} // namespace assets

namespace ecs {
	class SpawnedHarvestables;
	class World;
} // namespace ecs

namespace world_sim {

	/// A thing an order tool may touch: `target`, a placed thing or a creature, of `defNameId` standing at `point`, which
	/// a mark of `kind` takes, counted as `noun`, and the mark on it now (null when unmarked). A creature's `point` is
	/// where the player sees it (orderCreature), and no order is given to that spot.
	struct OrderThing {
		ecs::MarkTarget						   target;
		uint32_t							   defNameId = 0;
		world::WorldPoint					   point;
		assets::EntryHandle<assets::MarkEntry> kind;
		const assets::Noun*					   noun = nullptr;
		const ecs::Mark*					   mark = nullptr;
	};

	/// The tool picked from the Orders menu: a kind's, or Cancel's (no kind).
	struct OrderToolPick {
		assets::EntryHandle<assets::MarkEntry> kind;

		[[nodiscard]] bool cancels() const { return !kind.valid(); }
		friend bool		   operator==(OrderToolPick, OrderToolPick) = default;
	};

	enum class OrderChange : uint8_t {
		Mark,	// each thing gets its kind's mark
		Unmark, // each thing's player mark is taken off
	};

	/// What a release does: the things it changes, and how.
	struct OrderPlan {
		OrderChange				change = OrderChange::Mark;
		std::vector<OrderThing> things;
	};

	/// A drag over `inside` (the things whose anchors the rectangle holds): a kind's tool marks those its kind takes that
	/// carry no mark, and with `ctrl` takes the player's marks of its kind off them; Cancel takes every player mark off.
	[[nodiscard]] OrderPlan planDrag(OrderToolPick tool, bool ctrl, std::span<const OrderThing> inside);

	/// A click on `under` (the things under the pointer, frontmost first): a kind's tool changes the frontmost its kind
	/// takes, taking the player's mark off it when it carries one and marking it when it carries none and `ctrl` is up;
	/// Cancel takes the player's mark off the frontmost that carries one.
	[[nodiscard]] OrderPlan planClick(OrderToolPick tool, bool ctrl, std::span<const OrderThing> under);

	/// Makes the plan's change through the mark registry, the way the selection panel's button does (MarkOrder.h): how
	/// many things it changed. A creature's mark names it, and keeps where it stands in `world`, not where it was drawn as
	/// the player pointed at it.
	std::size_t applyOrder(const ecs::World& world, ecs::MarkRegistry& marks, const OrderPlan& plan, double now);

	/// The label beside the pointer while dragging: the change and the count of each noun, the most first and a tie in
	/// the order the nouns were met ("Chop 5 trees", "Unmark 1 tree", "Cancel 3 trees, 2 rocks"); empty when the plan
	/// changes nothing.
	[[nodiscard]] std::string orderCountLabel(OrderToolPick tool, const OrderPlan& plan, const assets::EntryLibrary& entries);

	class HuntSightings;
	struct ThingUnder;

	/// What the order tools find things in, and what of it the player may order.
	struct OrderWorld {
		const assets::PlacementExecutor& placement;
		const ecs::SpawnedHarvestables&	 spawned;
		/// Its wild animals, which a huntable kind takes. Not const: World::view, which looks through them, is not.
		ecs::World& world;
		/// Where its animals are drawn, which is where they are found.
		const worldview::DrawnMovers& movers;
		const assets::EntryLibrary&	  entries;
		const assets::AssetRegistry&  registry;
		const ecs::MarkRegistry&	  marks;
		/// A thing is found only where the player has seen, a creature only while it stands in sight.
		PlayerSight sight;
		/// Where the player last saw each hunted creature: one out of sight is found by its held badge. Null for the dev
		/// `mark` verb, whose sight sees everything, so no badge is ever held for it.
		const HuntSightings* sightings = nullptr;
	};

	/// A box on the world, level in `frame`, from `low` to `high` in its metres.
	struct OrderBox {
		world::Frame frame;
		glm::dvec2	 low{0.0};
		glm::dvec2	 high{0.0};

		/// The box level in `frame` with corners `corner` and `opposite`, whichever comes first. A drag's frame is the one
		/// in the middle of the view, which is level on the screen as the rectangle drawn is.
		[[nodiscard]] static OrderBox between(const world::Frame& frame, world::WorldPoint corner, world::WorldPoint opposite);
		/// The box reaching `meters` from `middle` every way.
		[[nodiscard]] static OrderBox round(world::WorldPoint middle, double meters);

		/// Edges included, to the millimetre a place is rounded to.
		[[nodiscard]] bool holds(world::WorldPoint point) const;
		[[nodiscard]] world::PointRing corners() const;
	};

	/// The thing `placed`, standing at `point`, is to the order tools, its kind by markKindOf (MarkOrder.h): none when no
	/// mark kind takes it.
	[[nodiscard]] std::optional<OrderThing> orderThing(const OrderWorld& from, world::WorldPoint point, const assets::PlacedEntity& placed);

	/// The wild animal `creature` is to the order tools, at its feet as drawn while it is in sight, and while it is out of sight and
	/// the player's mark is on it, at its held badge's top, made from its mark alone, since it may not be simulated. None
	/// while it is out of sight otherwise, or when no mark kind takes it.
	[[nodiscard]] std::optional<OrderThing> orderCreature(const OrderWorld& from, const ecs::AnimalKey& creature);

	/// Every placed thing a mark kind takes whose anchor lies in `box` where the player has seen: placed in the index, or
	/// one of the spawned harvestables.
	[[nodiscard]] std::vector<OrderThing> placedOrderThings(const OrderWorld& from, const OrderBox& box);

	/// Every wild animal a mark kind takes whose point (orderCreature's: its feet, or its held badge's top) is in `box`.
	[[nodiscard]] std::vector<OrderThing> creatureOrderThings(const OrderWorld& from, const OrderBox& box);

	/// What a drag over `box` finds: its placed things, then its creatures.
	[[nodiscard]] std::vector<OrderThing> orderThingsIn(const OrderWorld& from, const OrderBox& box);

	/// What a click finds, frontmost first: the hunted creatures whose held badge is under it (`heldBadges`,
	/// HuntSightings::heldBadgesUnder), drawn over everything, then the creatures in sight under it (`animals`, wild ones, as
	/// SelectionSystem::animalsUnder finds them), ahead of the placed things they stand among (`placed`,
	/// SelectionSystem::thingsUnder's). A plain click picks in the same order (GameScene).
	[[nodiscard]] std::vector<OrderThing> orderThingsUnder(
		const OrderWorld& from, std::span<const ecs::EntityID> animals, std::span<const ecs::AnimalKey> heldBadges,
		std::span<const ThingUnder> placed
	);

	/// A press's release: a click or the end of a drag, and where on the world the press was.
	struct OrderRelease {
		GestureEnd		  end = GestureEnd::Click;
		world::WorldPoint press;
	};

	/// What a drag's preview is worked out from. The same key makes the same plan, so the preview is only worked out
	/// again when the rectangle (its press and the pointer, on the world, so the camera too), Ctrl, the tool, the marks,
	/// or the placed things change.
	struct OrderPreviewKey {
		OrderToolPick	  tool;
		world::WorldPoint press;
		world::WorldPoint pointer;
		bool			  ctrl = false;
		uint64_t		  marksVersion = 0;
		uint64_t		  placementRevision = 0;
		/// The spawned harvestables (SpawnedHarvestables::version), so one spawned or removed mid-drag joins or leaves the plan.
		uint64_t spawnedVersion = 0;
		/// The player's seen record, so ground explored mid-drag joins the plan. Creatures move on their own, so they are
		/// looked for every frame instead (creatureOrderThings).
		uint64_t seenEpoch = 0;

		friend bool operator==(const OrderPreviewKey&, const OrderPreviewKey&) = default;
	};

	/// The tool on, and its gesture. The press is held on the world as well as on the screen: the click distance is
	/// measured on the screen, and what the drag takes from the world point, so panning or zooming mid-drag moves the
	/// rectangle with the ground under it.
	class OrderTool {
	  public:
		/// Turns `tool` on; a press under way is dropped.
		void pick(OrderToolPick tool);
		/// Turns the tool off (a right-click, a second Esc, another tool taking world input). A press held then is
		/// cancelled, so its release selects nothing.
		void leave();
		/// Esc: drops a drag under way and keeps the tool on, or with no press held leaves the tool.
		void escape();

		[[nodiscard]] bool						   active() const { return picked.has_value(); }
		[[nodiscard]] std::optional<OrderToolPick> current() const { return picked; }

		void press(glm::vec2 screen, world::WorldPoint world);
		/// The press's release will never reach the world (it landed on the interface, or the window lost the focus).
		void			   cancelPress();
		[[nodiscard]] bool pressPending() const { return gesture.pending(); }

		/// Where on the world a drag under way was pressed, once the pointer at `pointer` is past the click distance.
		[[nodiscard]] std::optional<world::WorldPoint> dragAnchor(glm::vec2 pointer, float clickDistancePx) const;

		/// The press's release at `at`; none when no press waits.
		[[nodiscard]] std::optional<OrderRelease> release(glm::vec2 at, float clickDistancePx);

		/// Whether this left release belongs to a press Esc or a right-click cancelled: true once, so it selects nothing.
		[[nodiscard]] bool takeReleaseOfCancelledPress() { return std::exchange(cancelledPress, false); }
		/// The left button is up this frame: a cancelled press's release that went elsewhere is forgotten.
		void leftButtonUp() { cancelledPress = false; }

	  private:
		void dropPress();

		std::optional<OrderToolPick>	 picked;
		RectangleGesture				 gesture;
		std::optional<world::WorldPoint> pressWorld;
		bool							 cancelledPress = false;
	};

} // namespace world_sim
