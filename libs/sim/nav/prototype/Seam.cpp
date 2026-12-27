#include "Seam.h"

#include "Room.h"

#include <globe/Spots.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace prototype {

	using geometry::globe::KindMesh;
	using geometry::globe::Place;
	using geometry::globe::PlainVector3;
	using geometry::globe::Segment;
	using geometry::globe::SpaceBox;
	using geometry::globe::SpotLine;
	using geometry::globe::standingTriangle;
	using geometry::nav::BeliefFilter;

	namespace {

		constexpr double	  kGateSpacingMillimeters = 4'000.0;
		constexpr double	  kLeastEdgeMillimeters = 300.0;
		constexpr double	  kInMillimeters = 50.0; // a gate from the edge, so that rounding leaves it on the ground
		constexpr std::size_t kMostChanges = 4'096;	 // and then all of it is made anew
		// Where in its stretch of the edge a gate may be: the first that is clear.
		constexpr std::array kTries{0.5, 0.3, 0.7, 0.1, 0.9};

		constexpr double kTurnSlackMillimeters = 10.0; // so that rounding leaves a leg beside a solid clear of it
		constexpr double kLeastTurn = 0.01;
		constexpr double kMostTurn = std::numbers::pi / 2.0; // at one place

		// How far off a link of the edge, or a solid's box, something can be and still change its gates: what holds them clear,
		// and for a solid's also how far off they are themselves, 440 at the most, and that the edge is within a walker's width.
		constexpr std::int64_t kGateReachMillimeters = kMoverRadiusMillimeters + 160;
		constexpr std::int64_t kTurnReachMillimeters = 2 * kMoverRadiusMillimeters + 460;

		// In expansions of the path search, about 0.44 us each. Guesses, to be measured.
		constexpr std::int64_t kWorkForGate = 4;
		constexpr std::int64_t kWorkForChange = 4;
		constexpr std::int64_t kWorkForSolid = 4;
		constexpr std::int64_t kLinesForWork = 4;
		constexpr std::int64_t kLabelsForWork = 32;

	} // namespace

	Footing footingOf(const TwoMeshes& meshes, const Place& place, const BeliefFilter& belief) {
		Footing on{-1, standingTriangle(meshes.detailed.view(), place, belief)};
		if (on[kDetailed] < 0 && meshes.detailed.locate(place) >= 0) {
			return on;
		}
		if (!meshes.solids.holds(spotOf(meshes.sparse.globe(), place))) {
			on[kSparse] = standingTriangle(meshes.sparse.view(), place);
		}
		return on;
	}

	void Seam::note(const SpaceBox& changed) {
		if (isAllChanged) {
			return;
		}
		if (changes.size() == kMostChanges) {
			isAllChanged = true;
			changes.clear();
			return;
		}
		changes.push_back(changed);
	}

	// A gate or a place to turn at a spot, if a walker can stand there on sparse ground.
	std::optional<Gate> Seam::gateAt(const PlainVector3& middle, Making& making) const {
		const auto&		   planet = making.meshes.detailed.globe();
		const Place		   place = placeToward(planet, glm::dvec3(middle.x, middle.y, middle.z));
		const PlainVector3 spot = spotOf(planet, place);
		const auto		   radius = static_cast<double>(radiusMillimeters);
		std::int64_t	   looked = 0;
		// Water and where active chunks end are the sparse mesh's to know.
		const bool isClear =
			making.meshes.solids.isClear(std::array{spot}, radius, looked) && isClearOf(making.meshes.sparse, spot, radius, looked);
		making.work += kWorkForGate + looked / kLinesForWork;
		if (!isClear) {
			return std::nullopt;
		}
		const Footing on = footingOf(making.meshes, place, making.belief);
		return on[kSparse] >= 0 ? std::optional(Gate{place, spot, on}) : std::nullopt;
	}

	std::vector<Gate> Seam::gatesOf(const Ends& ends, Making& making) const {
		std::vector<Gate>  found;
		const auto&		   planet = making.meshes.detailed.globe();
		const PlainVector3 from = spotOf(planet, ends.first);
		const PlainVector3 way = spotOf(planet, ends.second) - from;
		const double	   length = lengthOf(way);
		if (length < kLeastEdgeMillimeters) {
			return found;
		}
		// Ground is on the left.
		const PlainVector3 left = cross(from, way);
		const PlainVector3 inward = left * (kInMillimeters / lengthOf(left));
		const double	   count = std::ceil(length / kGateSpacingMillimeters);
		for (double stretch = 0.0; stretch < count; ++stretch) {
			for (const double share : kTries) {
				const std::optional<Gate> gate = gateAt(from + way * ((stretch + share) / count) + inward, making);
				if (gate && gate->on[kDetailed] >= 0) {
					found.push_back(*gate);
					break;
				}
			}
		}
		return found;
	}

	// The corners of an outline that a taut way could turn at, held off so that a way from one to the next stays the radius from
	// the edge between them.
	std::vector<PlainVector3> Seam::cornersOff(const std::vector<PlainVector3>& corners) const {
		std::vector<PlainVector3> ring;
		for (const PlainVector3& corner : corners) {
			if (ring.empty() || lengthOf(corner - ring.back()) > 1.0) {
				ring.push_back(corner);
			}
		}
		while (ring.size() > 1 && lengthOf(ring.front() - ring.back()) <= 1.0) {
			ring.pop_back();
		}
		std::vector<PlainVector3> off;
		if (ring.size() < 3) {
			return off;
		}
		const PlainVector3 up = ring.front() * (1.0 / lengthOf(ring.front()));
		double			   area = 0.0;
		for (std::size_t at = 2; at < ring.size(); ++at) {
			area += dot(cross(ring[at - 1] - ring.front(), ring[at] - ring.front()), up);
		}
		if (area < 0.0) {
			std::ranges::reverse(ring); // counter-clockwise from above
		}
		const auto wayTo = [&](std::size_t at) {
			const PlainVector3 way = ring[at % ring.size()] - ring[(at + ring.size() - 1) % ring.size()];
			return way * (1.0 / lengthOf(way));
		};
		const double held = static_cast<double>(radiusMillimeters) + kTurnSlackMillimeters;
		for (std::size_t at = 0; at < ring.size(); ++at) {
			const PlainVector3 before = wayTo(at);
			const PlainVector3 after = wayTo(at + 1);
			const double	   turn = std::atan2(dot(cross(before, after), up), dot(before, after));
			if (turn < kLeastTurn) {
				continue; // hollow, or straight on
			}
			const PlainVector3 outward = cross(before, up);
			const int		   count = turn > kMostTurn ? 2 : 1;
			for (int each = 0; each < count; ++each) {
				const double angle = turn * (2.0 * each + 1.0) / (2.0 * count);
				off.push_back(ring[at] + (outward * std::cos(angle) + before * std::sin(angle)) * (held / std::cos(turn / (2.0 * count))));
			}
		}
		return off;
	}

	std::vector<Gate> Seam::turnsRound(const std::vector<PlainVector3>& corners, const SpaceBox& box, Making& making) const {
		const KindMesh&		  detailed = making.meshes.detailed;
		std::vector<SpotLine> rim;
		for (const Segment& link : detailed.meshEdgesNear(box.grown(kTurnReachMillimeters))) {
			rim.push_back({spotOf(detailed.globe(), link.start), spotOf(detailed.globe(), link.end)});
		}
		making.work += kWorkForSolid + static_cast<std::int64_t>(rim.size()) / kLinesForWork;
		const auto isOnDetailed = [&](const PlainVector3& spot) {
			return detailed.locate(placeToward(detailed.globe(), glm::dvec3(spot.x, spot.y, spot.z))) >= 0;
		};
		std::vector<Gate> found;
		if (rim.empty() && isOnDetailed(corners.front())) {
			return found; // all of it, and all round it
		}
		const double width = 2.0 * static_cast<double>(radiusMillimeters);
		for (const PlainVector3& spot : cornersOff(corners)) {
			const bool isByRim = std::ranges::any_of(rim, [&](const SpotLine& link) { return link.distanceTo(spot) <= width; });
			making.work += kWorkForGate;
			if (!isByRim && isOnDetailed(spot)) {
				continue; // legs over detailed ground go round it there
			}
			if (const std::optional<Gate> gate = gateAt(spot, making)) {
				found.push_back(*gate);
			}
		}
		return found;
	}

	void Seam::drop(std::int32_t slot) {
		Group& group = groups[static_cast<std::size_t>(slot)];
		gates -= group.gates.size();
		slotOf.erase(*group.origin);
		grid.erase(slot);
		group = {};
		freeSlots.push_back(slot);
	}

	void Seam::put(const Origin& origin, const SpaceBox& box, std::vector<Gate> made) {
		if (const auto found = slotOf.find(origin); found != slotOf.end()) {
			drop(found->second);
		}
		if (made.empty()) {
			return;
		}
		std::int32_t slot = static_cast<std::int32_t>(groups.size());
		if (freeSlots.empty()) {
			groups.emplace_back();
		} else {
			slot = freeSlots.back();
			freeSlots.pop_back();
		}
		gates += made.size();
		groups[static_cast<std::size_t>(slot)] = {.origin = origin, .gates = std::move(made)};
		grid.insert(slot, box);
		slotOf.emplace(origin, slot);
	}

	std::int64_t Seam::refresh(const TwoMeshes& meshes, const BeliefFilter& belief) {
		Making making{.meshes = meshes, .belief = belief};
		if (isAllChanged || !changes.empty()) {
			// Those that were there, and those that are: an edge in both may have lost its ground's triangle or got a tree beside it.
			std::set<std::int32_t> before;
			std::set<Ends>		   edges;
			struct Round {
				const std::vector<PlainVector3>* corners;
				SpaceBox						 box;
			};
			std::map<OutlineId, Round> solids;
			const auto				   take = [&](const SpaceBox& changed) {
				for (const Segment& link : meshes.detailed.meshEdgesNear(changed.grown(kGateReachMillimeters + 1))) {
					edges.emplace(link.start, link.end);
				}
				meshes.solids.eachNear(
					changed.grown(kTurnReachMillimeters + 1),
					[&](OutlineId id, const std::vector<PlainVector3>& corners, const SpaceBox& box) {
						solids.emplace(id, Round{&corners, box});
					}
				);
				making.work += kWorkForChange;
			};
			if (isAllChanged) {
				const glm::i64vec3 beyond(2 * meshes.detailed.globe().radiusMillimeters());
				take({-beyond, beyond});
				for (const auto& [origin, slot] : slotOf) {
					before.insert(slot);
				}
			} else {
				for (const SpaceBox& changed : changes) {
					for (const std::int32_t slot : grid.idsIn(changed)) {
						before.insert(slot);
					}
					take(changed);
				}
			}
			std::ranges::for_each(before, [this](std::int32_t slot) { drop(slot); });
			for (const Ends& ends : edges) {
				++making.work;
				put(ends,
					boxRound(meshes.detailed.globe(), std::array{ends.first, ends.second}).grown(kGateReachMillimeters),
					gatesOf(ends, making));
			}
			for (const auto& [id, solid] : solids) {
				put(id, solid.box.grown(kTurnReachMillimeters), turnsRound(*solid.corners, solid.box, making));
			}
			isAllChanged = false;
			changes.clear();
			labelEpochs = {};
		}
		if (const std::array epochs{meshes.sparse.epoch(), meshes.detailed.epoch()}; epochs != labelEpochs) {
			joinLabels(meshes);
			labelEpochs = epochs;
			making.work += static_cast<std::int64_t>(gates) / kLabelsForWork;
		}
		return making.work;
	}

	std::size_t Seam::rootOf(std::size_t label) const {
		while (joined[label] != label) {
			label = joined[label];
		}
		return label;
	}

	void Seam::joinLabels(const TwoMeshes& meshes) {
		const auto labelOf = [&](Layer layer, const Gate& gate) {
			return static_cast<std::size_t>(meshes.on(layer).components().label(gate.on[layer]));
		};
		std::array<std::size_t, 2> most{};
		each([&](const Gate& gate) {
			for (const Layer layer : kLayers) {
				if (gate.on[layer] >= 0) {
					most[layer] = std::max(most[layer], labelOf(layer, gate) + 1);
				}
			}
		});
		sparseLabels = most[kSparse];
		joined.resize(most[kSparse] + most[kDetailed]);
		for (std::size_t label = 0; label < joined.size(); ++label) {
			joined[label] = label;
		}
		each([&](const Gate& gate) {
			if (gate.on[kDetailed] < 0) {
				return;
			}
			const std::size_t one = rootOf(labelOf(kSparse, gate));
			const std::size_t other = rootOf(sparseLabels + labelOf(kDetailed, gate));
			joined[std::max(one, other)] = std::min(one, other);
		});
	}

	bool Seam::mayReach(const TwoMeshes& meshes, const Footing& from, const Footing& to) const {
		for (const Layer layer : kLayers) {
			if (from[layer] >= 0 && to[layer] >= 0 && meshes.on(layer).components().sameComponent(from[layer], to[layer])) {
				return true;
			}
		}
		// A label no gate has is joined to nothing.
		const auto rootsOf = [&](const Footing& on) {
			std::vector<std::size_t> roots;
			for (const Layer layer : kLayers) {
				if (on[layer] < 0) {
					continue;
				}
				const auto		  label = static_cast<std::size_t>(meshes.on(layer).components().label(on[layer]));
				const std::size_t count = layer == kSparse ? sparseLabels : joined.size() - sparseLabels;
				if (label < count) {
					roots.push_back(rootOf(layer == kSparse ? label : sparseLabels + label));
				}
			}
			return roots;
		};
		const std::vector<std::size_t> reached = rootsOf(from);
		return std::ranges::any_of(rootsOf(to), [&](std::size_t root) { return std::ranges::find(reached, root) != reached.end(); });
	}

} // namespace prototype
