#include "Solids.h"

#include <nav/NavInputBuilder.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace prototype {

	using geometry::globe::NavOutline;
	using geometry::globe::PlainVector2;
	using geometry::globe::PlainVector3;
	using geometry::globe::SpaceBox;
	using geometry::globe::SpotLine;

	namespace {

		// Places are rounded to about one.
		constexpr double kRoundingMillimeters = 1.0;

		// By the whole of a solid: a way to a spot close by one of its edges would be turned away by the edge round the corner.
		template <typename Distance>
		double leastTo(const std::vector<PlainVector3>& corners, const Distance& distance) {
			double least = std::numeric_limits<double>::infinity();
			for (std::size_t at = 0; at < corners.size(); ++at) {
				least = std::min(least, distance(SpotLine{corners[at], corners[(at + 1) % corners.size()]}));
			}
			return least;
		}

		// A piece of a line, and how near it may come to a solid by the ends of the way it is within a walker's width of.
		struct Piece {
			SpotLine			line;
			std::array<bool, 2> isBy{};
		};
		std::vector<Piece> piecesOf(const SpotLine& line, const std::array<PlainVector3, 2>& ends, double width) {
			std::vector<double> marks{0.0, 1.0};
			const PlainVector3	way = line.to - line.from;
			const double		squared = dot(way, way);
			for (const PlainVector3& end : ends) {
				const PlainVector3 gap = line.from - end;
				const double	   half = dot(gap, way);
				const double	   under = half * half - squared * (dot(gap, gap) - width * width);
				if (squared == 0.0 || under <= 0.0) {
					continue;
				}
				for (const double root : {-std::sqrt(under), std::sqrt(under)}) {
					const double share = (root - half) / squared;
					if (share > 0.0 && share < 1.0) {
						marks.push_back(share);
					}
				}
			}
			std::ranges::sort(marks);
			std::vector<Piece> pieces;
			for (std::size_t mark = 1; mark < marks.size(); ++mark) {
				const PlainVector3 middle = line.from + way * ((marks[mark - 1] + marks[mark]) / 2.0);
				pieces.push_back(
					{.line = {line.from + way * marks[mark - 1], line.from + way * marks[mark]},
					 .isBy = {lengthOf(middle - ends[0]) < width, lengthOf(middle - ends[1]) < width}}
				);
			}
			return pieces;
		}

	} // namespace

	double distanceBetween(const SpotLine& one, const SpotLine& other) {
		if (!one.hasBeside(other, 0.0) && !other.hasBeside(one, 0.0)) {
			return 0.0;
		}
		return std::min({one.distanceTo(other.from), one.distanceTo(other.to), other.distanceTo(one.from), other.distanceTo(one.to)});
	}

	PlainVector3 nearestOn(const SpotLine& line, const PlainVector3& spot) {
		const PlainVector3 way = line.to - line.from;
		const double	   squared = dot(way, way);
		return squared > 0.0 ? line.from + way * std::clamp(dot(spot - line.from, way) / squared, 0.0, 1.0) : line.from;
	}

	bool Solids::isSolid(const NavOutline& outline) {
		return outline.blocked && !outline.coverOnly && outline.provenanceId != nav::kProvenanceWater;
	}

	void Solids::apply(const Batch& batch, std::vector<SpaceBox>& changed) {
		for (const OutlineId id : batch.removes) {
			const auto found = slotOf.find(id);
			if (found == slotOf.end()) {
				continue; // water, or ground
			}
			const std::int32_t slot = found->second;
			changed.push_back(grid.boxOf(slot));
			grid.erase(slot);
			solids[static_cast<std::size_t>(slot)] = {};
			freeSlots.push_back(slot);
			slotOf.erase(found);
		}
		for (const Batch::Add& add : batch.adds) {
			if (!isSolid(*add.outline)) {
				continue;
			}
			std::int32_t slot = static_cast<std::int32_t>(solids.size());
			if (freeSlots.empty()) {
				solids.emplace_back();
			} else {
				slot = freeSlots.back();
				freeSlots.pop_back();
			}
			Solid& solid = solids[static_cast<std::size_t>(slot)];
			solid.id = add.id;
			solid.outline = add.outline;
			for (const geometry::globe::Place& corner : add.outline->ring) {
				solid.corners.push_back(spotOf(planet, corner));
			}
			grid.insert(slot, boxRound(planet, add.outline->ring));
			changed.push_back(grid.boxOf(slot));
			slotOf.emplace(add.id, slot);
		}
	}

	template <typename IsTooNear>
	bool Solids::isAnyNear(const SpotLine& line, double reach, std::int64_t& looked, const IsTooNear& isTooNear) const {
		bool found = false;
		forEachBoxAlong(line, reach, [&](const SpaceBox& box) {
			++looked;
			found = found || grid.any(box, [&](std::int32_t slot) {
				const std::vector<PlainVector3>& corners = solids[static_cast<std::size_t>(slot)].corners;
				looked += static_cast<std::int64_t>(corners.size());
				return isTooNear(corners);
			});
		});
		return found;
	}

	bool Solids::isClearAt(const PlainVector3& spot, double radiusMillimeters, std::int64_t& looked) const {
		return !isAnyNear({spot, spot}, radiusMillimeters, looked, [&](const std::vector<PlainVector3>& corners) {
			return leastTo(corners, [&](const SpotLine& edge) { return edge.distanceTo(spot); }) < radiusMillimeters;
		}) && !holds(spot);
	}

	bool Solids::isClear(
		std::span<const PlainVector3> way, const std::array<PlainVector3, 2>& ends, double radiusMillimeters, std::int64_t& looked
	) const {
		for (std::size_t at = 1; at < way.size(); ++at) {
			const SpotLine line{way[at - 1], way[at]};
			const bool	   isBlocked = isAnyNear(line, radiusMillimeters, looked, [&](const std::vector<PlainVector3>& corners) {
				const auto nearestTo = [&](const SpotLine& piece) {
					return leastTo(corners, [&](const SpotLine& edge) { return distanceBetween(piece, edge); });
				};
				if (nearestTo(line) >= radiusMillimeters - kRoundingMillimeters) {
					return false;
				}
				const auto fromEnds = [&](const SpotLine& edge) {
					return std::min(edge.distanceTo(ends[0]), edge.distanceTo(ends[1]));
				};
				// Where an end touches a solid that nearness allows anything, so an edge no end is on may not be crossed.
				const bool isCrossed = leastTo(corners, [&](const SpotLine& edge) {
										   return fromEnds(edge) > kRoundingMillimeters ? distanceBetween(line, edge) : radiusMillimeters;
									   }) == 0.0;
				if (isCrossed) {
					return true;
				}
				const std::array byEnd{
					leastTo(corners, [&](const SpotLine& edge) { return edge.distanceTo(ends[0]); }),
					leastTo(corners, [&](const SpotLine& edge) { return edge.distanceTo(ends[1]); })
				};
				return std::ranges::any_of(piecesOf(line, ends, 2.0 * radiusMillimeters), [&](const Piece& piece) {
					const double allowed = std::min(
						{radiusMillimeters, piece.isBy[0] ? byEnd[0] : radiusMillimeters, piece.isBy[1] ? byEnd[1] : radiusMillimeters}
					);
					return nearestTo(piece.line) < allowed - kRoundingMillimeters;
				});
			});
			if (isBlocked) {
				return false;
			}
		}
		return true;
	}

	std::optional<PlainVector3> Solids::nearestWithin(const PlainVector3& spot, double reach, std::int64_t& looked) const {
		std::optional<PlainVector3> nearest;
		double						least = reach;
		forEachBoxAlong(SpotLine{spot, spot}, reach, [&](const SpaceBox& box) {
			++looked;
			for (const std::int32_t slot : grid.idsIn(box)) {
				const std::vector<PlainVector3>& corners = solids[static_cast<std::size_t>(slot)].corners;
				looked += static_cast<std::int64_t>(corners.size());
				for (std::size_t at = 0; at < corners.size(); ++at) {
					const PlainVector3 on = nearestOn({corners[at], corners[(at + 1) % corners.size()]}, spot);
					if (lengthOf(on - spot) < least) {
						least = lengthOf(on - spot);
						nearest = on;
					}
				}
			}
		});
		return nearest;
	}

	std::optional<Solids::Kept> Solids::find(OutlineId id) const {
		const auto found = slotOf.find(id);
		if (found == slotOf.end()) {
			return std::nullopt;
		}
		return Kept{.corners = &solids[static_cast<std::size_t>(found->second)].corners, .box = grid.boxOf(found->second)};
	}

	bool Solids::holds(const PlainVector3& spot) const {
		// Flat ground at the spot, by any two axes: solids are small.
		const PlainVector3 up = spot * (1.0 / lengthOf(spot));
		const PlainVector3 aside = std::abs(up.x) < 0.5 ? PlainVector3(1.0, 0.0, 0.0) : PlainVector3(0.0, 1.0, 0.0);
		const PlainVector3 first = cross(up, aside) * (1.0 / lengthOf(cross(up, aside)));
		const PlainVector3 second = cross(up, first);
		const auto		   flat = [&](const PlainVector3& corner) {
			return PlainVector2(dot(corner - spot, first), dot(corner - spot, second));
		};
		const PlainVector3 low = spot - 1.0;
		const PlainVector3 high = spot + 1.0;
		return grid.any({wholeOf(low), wholeOf(high)}, [&](std::int32_t slot) {
			const std::vector<PlainVector3>& corners = solids[static_cast<std::size_t>(slot)].corners;
			bool							 isInside = false;
			for (std::size_t at = 0; at < corners.size(); ++at) {
				const PlainVector2 from = flat(corners[at]);
				const PlainVector2 to = flat(corners[(at + 1) % corners.size()]);
				if ((from.y > 0.0) != (to.y > 0.0) && from.x + (to.x - from.x) * (-from.y / (to.y - from.y)) > 0.0) {
					isInside = !isInside;
				}
			}
			return isInside;
		});
	}

	std::vector<const NavOutline*> Solids::all() const {
		std::vector<const NavOutline*> found;
		for (const Solid& solid : solids) {
			if (solid.outline != nullptr) {
				found.push_back(solid.outline);
			}
		}
		return found;
	}

} // namespace prototype
