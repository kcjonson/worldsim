#pragma once

// The handle that turns a placed field's rows (docs/technical/fields-architecture.md, Row direction): a line from the
// field's middle along its rows to a grip, put on by the field's panel and gone once another thing is selected. The grip
// is dragged round the middle by the steps Q and E take, and the rows are set where it is let go.

#include "FieldGeometryCache.h"

#include <fields/FieldStore.h>
#include <world/camera/WorldCamera.h>
#include <world/coordinates/WorldPoint.h>

#include <cedar/math/Types.h>

#include <cstdint>
#include <optional>

namespace world_sim {

	class FieldRowHandle {
	  public:
		/// Where it is drawn and dragged; positions are in the window's logical pixels.
		struct View {
			const world::WorldCamera& camera;
			int						  viewportWidth = 0;
			int						  viewportHeight = 0;
			float					  pixelsPerMeter = 0.0F;
		};

		explicit FieldRowHandle(const fields::FieldStore& fields);

		/// Puts it on `field`, or takes it off if it is there.
		void toggle(fields::FieldId field);
		/// Takes it off unless its field is the one selected.
		void keepOn(fields::FieldId selected);

		/// True when the press is on the grip, which it then holds until release() or letGo().
		[[nodiscard]] bool press(const View& view, cedar::Vec2 pointer);
		void			   drag(const View& view, cedar::Vec2 pointer, bool freeform);
		/// The rows to set; none after a press that never moved, or a dropped drag.
		[[nodiscard]] std::optional<FieldRowTurn> release();
		/// Drops the drag, and the grip stays held so that its release does nothing.
		void drop();
		/// The button came up where no release reached the world.
		void letGo();
		[[nodiscard]] bool isHeld() const { return pressedAt.has_value(); }

		/// The rows the drag has them at.
		[[nodiscard]] const std::optional<FieldRowTurn>& turning() const { return turn; }

		void render(const View& view);

	  private:
		struct Shown {
			cedar::Vec2 middle;
			cedar::Vec2 grip;
		};
		[[nodiscard]] const fields::Field* onField() const;
		[[nodiscard]] world::WorldPoint	   middleOf(const fields::Field& field);
		[[nodiscard]] Shown				   shown(const fields::Field& field, const View& view);

		const fields::FieldStore& store;
		fields::FieldId			  on = fields::kInvalidField;
		/// Rows have no front end, so the grip is at either end of them: the one it was last dragged to.
		bool						otherEnd = false;
		std::optional<cedar::Vec2>	pressedAt;
		bool						moved = false;
		bool						dropped = false;
		std::optional<FieldRowTurn> turn;
		/// The field's middle, worked out again when the store has changed.
		std::optional<world::WorldPoint> middle;
		std::uint64_t					 middleVersion = 0;
	};

} // namespace world_sim
