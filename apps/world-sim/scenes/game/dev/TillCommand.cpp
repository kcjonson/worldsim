#include "scenes/game/dev/TillCommand.h"

#include <boolean/RingBoolean.h>
#include <ecs/systems/CropSystem.h>
#include <fields/FieldStore.h>
#include <fields/StripCutter.h>
#include <fields/WorkedGround.h>
#include <polygon/Region.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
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

		using Ground = std::vector<geometry::RegionPolygon>;

		// Goes over the strips until so much is done, and gives the area done. `groundOf(key)` is what there is to do of a strip,
		// `partOf(key, piece, from, stop)` the part of one of its pieces between two places along the row, and `take(ground)` does it.
		template <typename GroundOf, typename PartOf, typename Take>
		double work(
			const fields::StripCutter& cutter,
			const fields::Field&	   field,
			double					   squareMeters,
			const GroundOf&			   groundOf,
			const PartOf&			   partOf,
			const Take&				   take
		) {
			const fields::IndexRange bands = cutter.bands();
			double					 done = 0.0;
			for (std::int32_t band = bands.first; band < bands.end; ++band) {
				const fields::IndexRange segments = cutter.segments(band);
				for (std::int32_t segment = segments.first; segment < segments.end; ++segment) {
					const fields::StripKey key{
						.field = field.entity,
						.rowMillidegrees = field.rowMillidegrees,
						.band = band,
						.segment = fields::segmentNumber(segment)
					};
					for (const geometry::RegionPolygon& piece : groundOf(key)) {
						const double area = areaOf({piece});
						const double left = squareMeters - done;
						if (area > left) {
							const geometry::TreeBox				 box = fields::boxOf(piece.outer);
							const std::int64_t					 from = std::llround(box.lowX);
							std::int64_t						 stop = from;
							std::int64_t						 beyond = std::llround(box.highX);
							Ground								 nearest;
							double								 nearestArea = 0.0;
							if (area - left < left) {
								nearest = {piece};
								nearestArea = area;
							}
							// The area can go down as the stop moves on, for what is left past it may be too small at one stop and
							// not at the next. So this can end at a jump over the amount, and the nearest stop tried is the one.
							while (beyond - stop > 1) {
								const std::int64_t middle = (stop + beyond) / 2;
								Ground			   part = partOf(key, piece, from, middle);
								const double	   partArea = areaOf(part);
								(partArea <= left ? stop : beyond) = middle;
								if (std::abs(partArea - left) < std::abs(nearestArea - left)) {
									nearest = std::move(part);
									nearestArea = partArea;
								}
							}
							take(nearest);
							return done + nearestArea;
						}
						take(Ground{piece});
						done += area;
					}
				}
			}
			return done;
		}

	} // namespace

	Tilled till(const fields::Field& field, fields::WorkedGround& worked, const fields::StripSize& strips, double squareMeters) {
		const fields::RowAxes	  rows = fields::axesOf(field);
		const fields::StripCutter cutter(field, worked, strips);
		const auto				  groundOf = [&cutter](const fields::StripKey& key) { return cutter.open(key); };
		const auto partOf = [&cutter](const fields::StripKey& key, const geometry::RegionPolygon& piece, std::int64_t from, std::int64_t stop) {
			return cutter.openBetween(key, piece, from, stop);
		};
		const auto take = [&worked, &rows](const Ground& ground) { worked.join(rows, ground); };
		Tilled	   tilled{.squareMeters = work(cutter, field, squareMeters, groundOf, partOf, take)};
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

	Sown sow(
		const fields::Field&		field,
		const fields::WorkedGround& worked,
		ecs::CropSystem&			crops,
		const fields::StripSize&	strips,
		double						squareMeters
	) {
		const fields::StripCutter cutter(field, worked, strips);
		const auto				  groundOf = [&cutter](const fields::StripKey& key) {
			   return cutter.groundOf(key, fields::GroundState::Tilled);
		};
		const auto partOf = [](const fields::StripKey&, const geometry::RegionPolygon& piece, std::int64_t from, std::int64_t stop) {
			const geometry::TreeBox			 box = fields::boxOf(piece.outer);
			const std::int64_t				 lowest = std::llround(box.lowY);
			const std::int64_t				 highest = std::llround(box.highY);
			const geometry::Ring			 between{{from, lowest}, {stop, lowest}, {stop, highest}, {from, highest}};
			const geometry::RegionRings		 rings(piece);
			const std::vector<geometry::Ring> pieceRings(rings.begin(), rings.end());
			return geometry::regionOfFills(
				geometry::snapRounded({pieceRings, std::vector<geometry::Ring>{between}}),
				{},
				geometry::FillRule::NonZero,
				geometry::OutlineDetail::Exact
			);
		};
		Ground	   sown;
		const auto take = [&sown](const Ground& ground) { std::ranges::copy(ground, std::back_inserter(sown)); };
		const double area = work(cutter, field, squareMeters, groundOf, partOf, take);
		return {.squareMeters = area, .planting = sown.empty() ? fields::kInvalidPlanting : crops.sow(field, sown)};
	}

} // namespace world_sim
