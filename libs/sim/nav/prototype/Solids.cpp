#include "Solids.h"

#include <nav/NavInputBuilder.h>

#include <algorithm>
#include <cmath>

namespace prototype {

	using geometry::globe::NavOutline;
	using geometry::globe::PlainVector2;
	using geometry::globe::PlainVector3;
	using geometry::globe::SpaceBox;
	using geometry::globe::SpotLine;

	namespace {

		// Places are rounded to about one.
		constexpr double kRoundingMillimeters = 1.0;

	} // namespace

	double distanceBetween(const SpotLine& one, const SpotLine& other) {
		if (!one.hasBeside(other, 0.0) && !other.hasBeside(one, 0.0)) {
			return 0.0;
		}
		return std::min({one.distanceTo(other.from), one.distanceTo(other.to), other.distanceTo(one.from), other.distanceTo(one.to)});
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

	bool Solids::isClear(std::span<const PlainVector3> way, double radiusMillimeters, std::int64_t& looked) const {
		const auto isAnyTooNear = [&](const SpotLine& line, const auto& isTooNear) {
			bool found = false;
			forEachBoxAlong(line, radiusMillimeters, [&](const SpaceBox& box) {
				++looked;
				found = found || grid.any(box, [&](std::int32_t slot) {
					const std::vector<PlainVector3>& corners = solids[static_cast<std::size_t>(slot)].corners;
					looked += static_cast<std::int64_t>(corners.size());
					for (std::size_t at = 0; at < corners.size(); ++at) {
						if (isTooNear(SpotLine{corners[at], corners[(at + 1) % corners.size()]})) {
							return true;
						}
					}
					return false;
				});
			});
			return found;
		};
		if (way.size() == 1) {
			const PlainVector3& spot = way.front();
			return !isAnyTooNear({spot, spot}, [&](const SpotLine& edge) { return edge.distanceTo(spot) < radiusMillimeters; }) &&
				   !holds(spot);
		}
		for (std::size_t at = 1; at < way.size(); ++at) {
			const SpotLine line{way[at - 1], way[at]};
			const bool	   isBlocked = isAnyTooNear(line, [&](const SpotLine& edge) {
				const double distance = distanceBetween(line, edge);
				return distance < radiusMillimeters - kRoundingMillimeters &&
					   distance < std::min(edge.distanceTo(way.front()), edge.distanceTo(way.back())) - kRoundingMillimeters;
			});
			if (isBlocked) {
				return false;
			}
		}
		return true;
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

	std::vector<const NavOutline*> Solids::allNear(const SpaceBox& box) const {
		std::vector<const NavOutline*> found;
		for (const Solid& solid : solids) {
			if (solid.outline != nullptr && boxRound(planet, solid.outline->ring).meets(box)) {
				found.push_back(solid.outline);
			}
		}
		return found;
	}

} // namespace prototype
