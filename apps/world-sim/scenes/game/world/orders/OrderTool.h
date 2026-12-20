#pragma once

// The order tools (colony-orders.md, Bulk order: the order tools): Chop, Harvest, Mine, and the rest of marks.xml's
// kinds, and Cancel, picked from the Orders menu. A tool takes the Rectangle gesture with no snapping: a drag marks
// every thing whose anchor is in the rectangle and which its kind takes, a click marks the thing under the pointer or
// takes the player's mark off it, and Ctrl unmarks. Cancel takes the player's marks of any kind off. No tool touches a
// region's mark. The tool stays on after a release, until Esc or a right-click leaves it.

#include "scenes/game/world/RectangleGesture.h"

#include <assets/AssetDefinition.h>
#include <assets/Entries.h>
#include <ecs/MarkRegistry.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace assets {
	class PlacementExecutor;
	struct PlacedEntity;
} // namespace assets

namespace world_sim {

	/// A thing an order tool may touch: the thing of `defNameId` at `point`, which a mark of `kind` takes, counted as
	/// `noun`, and the mark on it now (null when unmarked).
	struct OrderThing {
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

	/// Makes the plan's change through the mark registry, the way the selection panel's button does (MarkOrder.h).
	void applyOrder(ecs::MarkRegistry& marks, const OrderPlan& plan, double now);

	/// The label beside the pointer while dragging: the change and the count of each noun, the most first ("Chop 5
	/// trees", "Unmark 1 tree", "Cancel 3 trees, 2 rocks"); empty when the plan changes nothing.
	[[nodiscard]] std::string orderCountLabel(OrderToolPick tool, const OrderPlan& plan, const assets::EntryLibrary& entries);

	/// The thing `placed` is to the order tools, from its definition: none when no mark kind takes it.
	[[nodiscard]] std::optional<OrderThing>
	orderThing(const assets::PlacedEntity& placed, const assets::EntryLibrary& entries, const ecs::MarkRegistry& marks);

	/// Every placed thing a mark kind takes whose anchor lies in the box from `low`, `size` metres east and north, edges
	/// included, and which `seen` accepts (every one when it is empty).
	[[nodiscard]] std::vector<OrderThing> orderThingsInBox(
		const assets::PlacementExecutor&						 placement,
		const assets::EntryLibrary&								 entries,
		const ecs::MarkRegistry&								 marks,
		world::WorldPoint										 low,
		glm::dvec2												 size,
		const std::function<bool(world::WorldPoint point)>& seen = {}
	);

	/// The tool on, and its gesture.
	class OrderTool {
	  public:
		/// Turns `tool` on; a press under way is dropped.
		void pick(OrderToolPick tool);
		/// Turns the tool off (Esc, a right-click, another tool taking world input).
		void leave();

		[[nodiscard]] bool						   active() const { return picked.has_value(); }
		[[nodiscard]] std::optional<OrderToolPick> current() const { return picked; }

		void			   press(glm::vec2 at) { gesture.press(at); }
		void			   cancelPress() { gesture.cancel(); }
		[[nodiscard]] bool pressPending() const { return gesture.pending(); }

		/// The rectangle a drag under way spans, press to `pointer`, once the pointer is past the click distance.
		[[nodiscard]] std::optional<std::pair<glm::vec2, glm::vec2>> dragRectangle(glm::vec2 pointer, float clickDistancePx) const;

		/// The press's release at `at`; none when no press waits.
		[[nodiscard]] std::optional<GestureRelease> release(glm::vec2 at, float clickDistancePx) { return gesture.release(at, clickDistancePx); }

	  private:
		std::optional<OrderToolPick> picked;
		RectangleGesture			 gesture;
	};

} // namespace world_sim
