#pragma once

// The frame a drawing tool works in (docs/technical/world-coordinates.md sections 4 and 13, step 10): a world::Frame
// anchored at the pointer, where every float and double a tool or the snap engine computes with is measured. Until
// construction holds world points (step 12) its stored geometry is play-frame millimetres, so this also carries the
// exact shift between those and the frame's own millimetres: the play frame is anchored at the landing-laid sheet's
// zero, a chunk corner, so the two differ by whole chunks.

#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <cedar/math/Types.h>
#include <core/Vec2d.h>
#include <core/Vec2i64.h>
#include <polygon/Polygon.h>

#include <vector>

namespace construction {

	class ToolFrame {
	  public:
		explicit ToolFrame(world::Frame frame);
		static ToolFrame at(world::WorldPoint subject);

		[[nodiscard]] const world::Frame& frame() const { return frame_; }
		[[nodiscard]] bool operator==(const ToolFrame& other) const { return anchorStored_ == other.anchorStored_; }

		// Stored play-frame millimetres and frame millimetres, exactly.
		[[nodiscard]] geometry::Vec2i64 local(const geometry::Vec2i64& stored) const { return stored - anchorStored_; }
		[[nodiscard]] geometry::Vec2i64 stored(const geometry::Vec2i64& frameMillimeters) const { return frameMillimeters + anchorStored_; }

		// Stored millimetres as frame metres.
		[[nodiscard]] geometry::Vec2d meters(const geometry::Vec2i64& stored) const;
		[[nodiscard]] ::cedar::Vec2	  metersFloat(const geometry::Vec2i64& stored) const;
		[[nodiscard]] std::vector<::cedar::Vec2> metersFloat(const geometry::Ring& stored) const;

		// Frame metres as stored millimetres: the nearest frame millimetre, shifted. Rounding a frame coordinate is
		// right for a point the pointer put there; a point built from stored vertices rounds its difference from one
		// of them instead (rounded()).
		[[nodiscard]] geometry::Vec2i64 stored(::cedar::Vec2 frameMeters) const;
		[[nodiscard]] geometry::Vec2i64 stored(geometry::Vec2d frameMeters) const;
		[[nodiscard]] geometry::Ring	stored(const std::vector<::cedar::Vec2>& frameMeters) const;
		// Frame metres as stored millimetres, unrounded.
		[[nodiscard]] geometry::Vec2d storedMillimeters(::cedar::Vec2 frameMeters) const;

		// The world point at frame metres, and back.
		[[nodiscard]] world::WorldPoint point(::cedar::Vec2 frameMeters) const { return frame_.point(glm::vec2{frameMeters.x, frameMeters.y}); }
		[[nodiscard]] ::cedar::Vec2		meters(world::WorldPoint point) const;

	  private:
		world::Frame	  frame_;
		geometry::Vec2i64 anchorStored_;
	};

	// A point built from the stored vertex `vertex` (section 4, "Rounding is the same in every frame"): the vertex plus
	// `offsetMillimeters` rounded to the nearest millimetre, ties up. Built from differences of stored vertices, the
	// offset is the same in every frame, and so is the point.
	[[nodiscard]] geometry::Vec2i64 rounded(const geometry::Vec2i64& vertex, geometry::Vec2d offsetMillimeters);

	// Of a stored vertex pair, the second less the first, as double millimetres: exact.
	[[nodiscard]] geometry::Vec2d differenceMillimeters(const geometry::Vec2i64& from, const geometry::Vec2i64& to);

} // namespace construction
