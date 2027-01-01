#pragma once

// Which way a field's rows run, and the lines that show it (docs/technical/fields-architecture.md, Row direction).
// A direction is whole millidegrees from the frame's east toward its south, 0 up to fields::kHalfTurnMillidegrees.

#include <assets/ConstructionRegistry.h>
#include <polygon/Polygon.h>

#include <cedar/math/Types.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace world_sim {

	/// Along the longest straight run of `ring`: neighbouring edges that go on in one line count as one, and of two as
	/// long the first round the ring wins. Where every run is short against the shape, as round a painted one, along the
	/// way the shape itself is longest. 0 for a round shape, and for a ring of fewer than two corners.
	[[nodiscard]] std::int32_t rowsAlongLength(const geometry::Ring& ring);

	/// The next stop from `rowMillidegrees`: a multiple of the angle step, or one degree on under `freeform`. `direction`
	/// is -1 for Q, counter-clockwise, and +1 for E.
	[[nodiscard]] std::int32_t
	steppedRows(std::int32_t rowMillidegrees, int direction, const assets::SnappingConfig& snapping, bool freeform);

	/// Rows running along `alongMeters`, a direction in the frame, at the nearest multiple of the angle step, or just as
	/// it points under `freeform`.
	[[nodiscard]] std::int32_t rowsAlong(cedar::Vec2 alongMeters, const assets::SnappingConfig& snapping, bool freeform);

	/// The rows' unit direction in the frame.
	[[nodiscard]] cedar::Vec2 rowVector(std::int32_t rowMillidegrees);

	/// For a player to read: 45 and a degree sign, to the whole degree.
	[[nodiscard]] std::string rowDirectionText(std::int32_t rowMillidegrees);

	using RowLine = std::array<cedar::Vec2, 2>;

	/// The lines between strips of `stripWidthMm`, counted from the ring's first corner as strips are (fields::axesOf), cut by
	/// `ring`, in frame metres. One along the ring's own side is left out.
	[[nodiscard]] std::vector<RowLine> rowLines(const geometry::Ring& ring, std::int32_t rowMillidegrees, std::int64_t stripWidthMm);

} // namespace world_sim
