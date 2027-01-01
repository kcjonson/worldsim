#include "scenes/game/dev/TillCommand.h"

#include <fields/FieldStore.h>
#include <fields/StripCutter.h>
#include <fields/WorkedGround.h>
#include <polygon/Region.h>

#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace world_sim {

	namespace {

		double areaOf(const std::vector<geometry::RegionPolygon>& ground) {
			double area = 0.0;
			for (const geometry::RegionPolygon& piece : ground) {
				area += geometry::regionAreaSquareMeters(piece);
			}
			return area;
		}

		// The area done.
		double work(const fields::Field& field, fields::WorkedGround& worked, const fields::StripSize& strips, double squareMeters) {
			const fields::StripCutter cutter(field, worked, strips);
			const fields::IndexRange  bands = cutter.bands();
			double					  done = 0.0;
			for (std::int32_t band = bands.first; band < bands.end; ++band) {
				const fields::IndexRange segments = cutter.segments(band);
				for (std::int32_t segment = segments.first; segment < segments.end; ++segment) {
					const fields::StripKey key{.field = field.entity, .rowMillidegrees = field.rowMillidegrees, .band = band, .segment = segment};
					for (const geometry::RegionPolygon& piece : cutter.open(key)) {
						const double area = areaOf({piece});
						const double left = squareMeters - done;
						if (area > left) {
							const geometry::TreeBox				 box = fields::boxOf(piece.outer);
							const std::int64_t					 from = std::llround(box.lowX);
							std::int64_t						 stop = from;
							std::int64_t						 beyond = std::llround(box.highX);
							std::vector<geometry::RegionPolygon> nearest;
							double								 nearestArea = 0.0;
							if (area - left < left) {
								nearest = {piece};
								nearestArea = area;
							}
							// The area can go down as the stop moves on, for what is left past it may be too small at one stop and
							// not at the next. So this can end at a jump over the amount, and the nearest stop tried is the one.
							while (beyond - stop > 1) {
								const std::int64_t middle = (stop + beyond) / 2;
								auto			   part = cutter.openBetween(key, piece, from, middle);
								const double	   partArea = areaOf(part);
								(partArea <= left ? stop : beyond) = middle;
								if (std::abs(partArea - left) < std::abs(nearestArea - left)) {
									nearest = std::move(part);
									nearestArea = partArea;
								}
							}
							worked.join(fields::axesOf(field), nearest);
							return done + nearestArea;
						}
						worked.join(fields::axesOf(field), {piece});
						done += area;
					}
				}
			}
			return done;
		}

	} // namespace

	Tilled till(const fields::Field& field, fields::WorkedGround& worked, const fields::StripSize& strips, double squareMeters) {
		const fields::RowAxes rows = fields::axesOf(field);
		Tilled				  tilled{.squareMeters = work(field, worked, strips, squareMeters)};
		for (const fields::GroundPatch& patch : worked.patches()) {
			if (patch.rows == rows && patch.use.state == fields::GroundState::Tilled) {
				for (const geometry::RegionPolygon& polygon : patch.ground) {
					for (const geometry::Ring& ring : geometry::RegionRings(polygon)) {
						tilled.corners += ring.size();
					}
				}
			}
		}
		return tilled;
	}

} // namespace world_sim
