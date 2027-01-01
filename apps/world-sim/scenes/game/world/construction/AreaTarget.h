#pragma once

// What a drawn area becomes. DrawingSystem has the gestures (the points, the rectangle's two corners, Modify's chain,
// the snaps, Esc and Backspace) and hands the finished shape to one of these, which says what the shape may be and puts
// it on the ground (docs/technical/fields-architecture.md, One area tool, two uses).
//
// Points and rings are whole millimetres of the drawing's frame. A refusal is the words the player reads, empty when
// there is none.

#include <construction/ConstructionValidator.h>
#include <construction/RectangleSnap.h>
#include <construction/SnapShapes.h>

#include <core/Vec2d.h>
#include <core/Vec2i64.h>
#include <polygon/ChainSplice.h>
#include <polygon/Region.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace assets {
	struct SnappingConfig;
}

namespace world_sim {

	struct DrawingStatus;

	/// What a drawn area is for. Each use keeps its own drawing mode in the Drawing Settings.
	enum class AreaUse { Foundation, Field };

	/// What the player is told: a toast's title and its message.
	struct AreaNotice {
		std::string title;
		std::string message;
	};

	struct AreaCommit {
		bool	   ok = false;
		AreaNotice notice;
	};

	struct ModifyCommit {
		bool	   ok = false;
		AreaNotice notice;
		bool	   endsTool = false;	   // the area takes no other change for now
		bool	   leavesNewPiece = false; // the change stands beside the area, which holds off the next one until it is done
	};

	/// Changing an area that is on the ground already. A chain runs from the area's outline back to it, outside it (an
	/// addition) or inside it (a cut). `target` is the area's id among its use's.
	class AreaModify {
	  public:
		virtual ~AreaModify() = default;

		[[nodiscard]] virtual bool holds(std::uint64_t target) const = 0;
		/// The target's rings in `frame`; nothing when it is gone or out of the frame's reach.
		[[nodiscard]] virtual std::optional<geometry::RegionPolygon> outline(std::uint64_t target, const world::Frame& frame) const = 0;

		/// Whether the target takes an addition (or with `subtract`, a cut) at all.
		[[nodiscard]] virtual construction::ValidationResult judgeChange(std::uint64_t target, bool subtract) const = 0;
		/// The next point after `chain`.
		[[nodiscard]] virtual construction::ValidationResult judgeChainPoint(
			std::uint64_t		  target,
			const world::Frame&	  frame,
			const geometry::Ring& chain,
			geometry::Vec2i64	  candidate
		) const = 0;
		/// The finished chain, both its ends on the outline, and what it would leave.
		[[nodiscard]] virtual construction::FoundationModifyResult
		judgeChain(std::uint64_t target, const world::Frame& frame, const geometry::Ring& chain, bool subtract) const = 0;

		/// Why committing `result` (judgeChain's, in `frame`) would be refused, the ground it takes included.
		[[nodiscard]] virtual std::string
		changeRefusal(const construction::FoundationModifyResult& result, const world::Frame& frame) const = 0;
		/// The title over any refusal of a change.
		[[nodiscard]] virtual std::string changeRefusedTitle() const = 0;

		/// Make the change of a chain of `chainPoints` points, `result` judgeChain's in `frame`.
		virtual ModifyCommit commitChange(
			std::uint64_t								target,
			const world::Frame&							frame,
			std::size_t									chainPoints,
			const construction::FoundationModifyResult& result
		) = 0;

		/// The strip's readouts of the target, and of the change `trial` would make when there is one.
		virtual void
		describeChange(std::uint64_t target, const construction::FoundationModifyResult* trial, DrawingStatus& status) const = 0;
	};

	/// The rows of a use that has them: which way they run over the shape being drawn. A direction is RowDirection.h's.
	class AreaRows {
	  public:
		virtual ~AreaRows() = default;

		/// What the player turned them to, or while they haven't, along the length of `ring`.
		[[nodiscard]] virtual std::int32_t directionOver(const geometry::Ring& ring) const = 0;
		/// Q (`direction` -1) or E (+1) over `ring`.
		virtual void turn(const geometry::Ring& ring, int direction, bool freeform) = 0;
		/// The shape is placed or dropped, and the next one starts along its own length.
		virtual void					   forgetTurn() = 0;
		[[nodiscard]] virtual std::int64_t stripWidthMm() const = 0;
	};

	/// The shape drawn so far, for the strip.
	struct DrawnShape {
		geometry::Ring		ring;		  // empty until there is a closed one
		std::optional<bool> refused;	  // unset while no click would place it, so nothing has judged it
		bool				held = false; // being painted: another comes with every move
	};

	class AreaTarget {
	  public:
		virtual ~AreaTarget() = default;

		[[nodiscard]] virtual AreaUse use() const = 0;

		// --- What is on the ground already ---

		/// The frame an area begun at `first` is drawn in.
		[[nodiscard]] virtual world::Frame			   frameAt(const world::WorldPoint& first) const = 0;
		/// Those that may come within `reachMeters` of the frame's origin, or with infinity, all it reaches; more do no harm.
		[[nodiscard]] virtual construction::SnapShapes snapShapes(const world::Frame& frame, double reachMeters) const = 0;
		/// Moves with every change to what snapShapes, the fits, judgePoint, and shapeRefusal read.
		[[nodiscard]] virtual std::uint64_t version() const = 0;

		// --- What a shape must be ---

		/// A closed ring, and a drawn rectangle, put beside its neighbours. A rectangle stays one, and turns whole to face
		/// as they do when `turns`.
		[[nodiscard]] virtual geometry::Ring fitted(const world::Frame& frame, geometry::Ring ring) const = 0;
		[[nodiscard]] virtual construction::RectangleShape
		fittedRectangle(const world::Frame& frame, const construction::RectangleShape& drawn, bool turns) const = 0;

		/// The least distance between two points of an outline.
		[[nodiscard]] virtual std::int64_t leastPointDistanceMm() const = 0;
		/// The least distance between two sides that aren't neighbours; 0 for none.
		[[nodiscard]] virtual float sideClearanceMeters() const = 0;
		/// The most points a painted outline may have; none for a use that is never painted.
		[[nodiscard]] virtual std::optional<std::size_t> paintPointLimit() const { return std::nullopt; }

		/// The next point after `placed`.
		[[nodiscard]] virtual construction::ValidationResult
		judgePoint(const world::Frame& frame, const geometry::Ring& placed, geometry::Vec2i64 candidate) const = 0;

		// A finished shape is refused by the first of these that has a reason, in this order. DrawingSystem keeps the
		// shape's answer until version() or the points change and asks the other two on every move.

		/// For what the strip has chosen, whatever the shape.
		[[nodiscard]] virtual std::string choiceRefusal() const = 0;
		/// For what is asked only of points placed by hand, so not of a painted ring.
		[[nodiscard]] virtual std::string handPlacedRefusal(const geometry::Ring& /*ring*/) const { return {}; }
		[[nodiscard]] virtual std::string shapeRefusal(const world::Frame& frame, const geometry::Ring& ring) const = 0;
		/// For what is asked only of a painted ring, once shapeRefusal has nothing against it.
		[[nodiscard]] virtual std::string paintedRefusal(const world::Frame& /*frame*/, const geometry::Ring& /*ring*/) const { return {}; }
		/// For the ground under the whole outline: what has been seen of it, and what it is.
		[[nodiscard]] virtual std::string groundRefusal(const world::PointRing& outline) const = 0;
		/// How a choice or a piece of ground refused for `reason` reads.
		[[nodiscard]] virtual AreaNotice refusedNotice(const std::string& reason) const = 0;

		// --- What a click does ---

		virtual AreaCommit commit(const world::Frame& frame, const geometry::Ring& ring) = 0;

		/// Null for a use that has no Modify.
		[[nodiscard]] virtual AreaModify* modify() = 0;
		/// Null for a use that has no rows.
		[[nodiscard]] virtual AreaRows* rows() = 0;

		/// The strip's readouts that are this use's own.
		virtual void describe(const world::Frame& frame, const DrawnShape& shape, DrawingStatus& status) const = 0;

		/// Where `pointMillimeters` lands on `outline`, and on which ring (geometry::attachPoint): within the edge catch
		/// of it, on the corner nearest it within the vertex catch or the least point distance, whichever is larger, else on
		/// the edge. Nothing when it is off the outline.
		[[nodiscard]] std::optional<geometry::RegionAttach>
		landOn(const geometry::RegionRings& outline, geometry::Vec2d pointMillimeters, const assets::SnappingConfig& snapping) const;
	};

} // namespace world_sim
