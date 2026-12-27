#include "Seam.h"

#include <globe/Spots.h>

#include <algorithm>
#include <cmath>
#include <set>

namespace prototype {

	using geometry::globe::KindMesh;
	using geometry::globe::Place;
	using geometry::globe::PlainVector3;
	using geometry::globe::Segment;
	using geometry::globe::SpaceBox;
	using geometry::globe::standingTriangle;
	using geometry::nav::BeliefFilter;

	namespace {

		constexpr double	   kGateSpacingMillimeters = 4'000.0;
		constexpr double	   kLeastEdgeMillimeters = 300.0;
		constexpr double	   kInMillimeters = 50.0; // a gate from the edge, so that rounding leaves it on the ground
		constexpr std::int64_t kBesideMillimeters = 60;
		constexpr std::size_t  kMostChanges = 4'096; // and then all of it is made anew

		// In expansions of the path search, about 0.44 us each. Guesses, to be measured.
		constexpr std::int64_t kWorkForGate = 4;
		constexpr std::int64_t kSolidsForWork = 4;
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

	void Seam::makeGates(Edge& edge, const TwoMeshes& meshes, const BeliefFilter& belief, std::int64_t& work) const {
		edge.gates.clear();
		const auto&		   planet = meshes.detailed.globe();
		const PlainVector3 from = spotOf(planet, edge.ends->first);
		const PlainVector3 to = spotOf(planet, edge.ends->second);
		const PlainVector3 way = to - from;
		const double	   length = lengthOf(way);
		if (length < kLeastEdgeMillimeters) {
			return;
		}
		// Ground is on the left.
		const PlainVector3 left = cross(from, way);
		const PlainVector3 inward = left * (kInMillimeters / lengthOf(left));
		const double	   count = std::ceil(length / kGateSpacingMillimeters);
		for (double at = 0.5; at < count; ++at) {
			const PlainVector3 middle = from + way * (at / count) + inward;
			const Place		   place = placeToward(planet, glm::dvec3(middle.x, middle.y, middle.z));
			const PlainVector3 spot = spotOf(planet, place);
			std::int64_t	   looked = 0;
			const bool		   isClear = meshes.solids.isClear(std::array{spot}, static_cast<double>(radiusMillimeters), looked);
			work += kWorkForGate + looked / kSolidsForWork;
			if (!isClear) {
				continue;
			}
			const Footing on = footingOf(meshes, place, belief);
			if (on[kSparse] >= 0 && on[kDetailed] >= 0) {
				edge.gates.push_back({place, spot, on});
			}
		}
	}

	std::int64_t Seam::refresh(const TwoMeshes& meshes, const BeliefFilter& belief) {
		std::int64_t work = 0;
		if (isAllChanged || !changes.empty()) {
			// Those that were there, and those that are: an edge in both may have lost its ground's triangle or got a tree beside it.
			std::set<std::int32_t> before;
			std::set<Ends>		   now;
			const auto			   take = [&](const SpaceBox& box) {
				for (const Segment& link : meshes.detailed.meshEdgesNear(box)) {
					now.emplace(link.start, link.end);
				}
			};
			if (isAllChanged) {
				const glm::i64vec3 beyond(2 * meshes.detailed.globe().radiusMillimeters());
				take({-beyond, beyond});
				for (const auto& [ends, slot] : edgeAt) {
					before.insert(slot);
				}
			} else {
				for (const SpaceBox& changed : changes) {
					for (const std::int32_t slot : grid.idsIn(changed)) {
						before.insert(slot);
					}
					// So wide that it finds every one of those that is still there.
					take(changed.grown(kBesideMillimeters + 1));
				}
			}
			for (const std::int32_t slot : before) {
				Edge& edge = edges[static_cast<std::size_t>(slot)];
				if (!now.contains(*edge.ends)) {
					gates -= edge.gates.size();
					edgeAt.erase(*edge.ends);
					grid.erase(slot);
					edge = {};
					freeEdges.push_back(slot);
				}
			}
			for (const Ends& ends : now) {
				auto found = edgeAt.find(ends);
				if (found == edgeAt.end()) {
					std::int32_t slot = static_cast<std::int32_t>(edges.size());
					if (freeEdges.empty()) {
						edges.emplace_back();
					} else {
						slot = freeEdges.back();
						freeEdges.pop_back();
					}
					edges[static_cast<std::size_t>(slot)].ends = ends;
					grid.insert(slot, boxRound(meshes.detailed.globe(), std::array{ends.first, ends.second}).grown(kBesideMillimeters));
					found = edgeAt.emplace(ends, slot).first;
				}
				Edge& edge = edges[static_cast<std::size_t>(found->second)];
				gates -= edge.gates.size();
				makeGates(edge, meshes, belief, work);
				gates += edge.gates.size();
				++work;
			}
			isAllChanged = false;
			changes.clear();
			labelEpochs = {};
		}
		if (const std::array epochs{meshes.sparse.epoch(), meshes.detailed.epoch()}; epochs != labelEpochs) {
			joinLabels(meshes);
			labelEpochs = epochs;
			work += static_cast<std::int64_t>(gates) / kLabelsForWork;
		}
		return work;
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
				most[layer] = std::max(most[layer], labelOf(layer, gate) + 1);
			}
		});
		sparseLabels = most[kSparse];
		joined.resize(most[kSparse] + most[kDetailed]);
		for (std::size_t label = 0; label < joined.size(); ++label) {
			joined[label] = label;
		}
		each([&](const Gate& gate) {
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
