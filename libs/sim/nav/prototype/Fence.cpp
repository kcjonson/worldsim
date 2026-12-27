#include "Fence.h"

#include <globe/Frame.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>

namespace prototype {

	using geometry::globe::Frame;
	using geometry::globe::NavOutline;
	using geometry::globe::PatchEdits;
	using geometry::globe::Place;
	using geometry::globe::Segment;
	using geometry::globe::SpaceBox;
	using geometry::nav::RingId;

	namespace {
		constexpr double kLeastEdgeMeters = 0.05; // nobody fits through a gap this wide

		SpaceBox boxOf(const geometry::globe::Planet& planet, const Segment& edge) {
			const std::array<Place, 2> ends{edge.start, edge.end};
			return boxRound(planet, ends);
		}
	} // namespace

	Fence::Fence(const geometry::globe::Planet& planet, bool isRaised)
		: planet(planet),
		  isRaised(isRaised),
		  ground(planet) {}

	void Fence::addGround(const std::vector<NavOutline>& discs) {
		if (discs.empty()) {
			return;
		}
		PatchEdits edits;
		edits.adds = discs;
		ground.applyPatch(edits);
		for (const NavOutline& disc : discs) {
			changed.push_back(boxRound(planet, disc.ring));
		}
	}

	void Fence::addChunk(std::int32_t chunk, const std::vector<Place>& border) {
		changed.push_back(active.insert_or_assign(chunk, boxRound(planet, border)).first->second);
	}

	void Fence::dropChunk(std::int32_t chunk) {
		const auto found = active.find(chunk);
		changed.push_back(found->second);
		active.erase(found);
	}

	bool Fence::isWanted(const SpaceBox& box) const {
		return std::ranges::any_of(active, [&box](const auto& chunk) { return chunk.second.meets(box); });
	}

	// A strip beside the edge, on its right seen from above, as the ground is on its left. At each end it stops at the line
	// that halves the angle to the next edge round, so it never lies on ground.
	std::optional<NavOutline> Fence::outlineAt(const Segment& edge) const {
		const Frame		 frame(planet, edge.start);
		const glm::dvec2 a = frame.toMeters(edge.start);
		const glm::dvec2 b = frame.toMeters(edge.end);
		const double	 length = glm::length(b - a);
		if (length < kLeastEdgeMeters) {
			return std::nullopt;
		}
		const glm::dvec2 along = (b - a) / length;
		const glm::dvec2 outward(-along.y, along.x); // right seen from above, as y runs south

		// `other` gives the far end of an edge that shares the corner on the right side, or nothing.
		const auto cornerAt = [&](const Place& corner, const glm::dvec2& at, const glm::dvec2& inward, const auto& other) {
			const std::array<Place, 1> spot{corner};
			double					   least = 2.0 * std::numbers::pi;
			for (const Segment& each : ground.meshEdgesNear(boxRound(planet, spot))) {
				if (const std::optional<Place> far = other(each)) {
					const glm::dvec2 way = frame.toMeters(*far) - at;
					double			 angle = std::atan2(glm::dot(way, outward), glm::dot(way, inward));
					angle += angle <= 0.0 ? 2.0 * std::numbers::pi : 0.0;
					least = std::min(least, angle);
				}
			}
			const double	 half = least / 2.0;
			const glm::dvec2 bisector = inward * std::cos(half) + outward * std::sin(half);
			double			 reach = std::min(kFenceMeters / std::max(std::sin(half), 1.0e-6), 2.0 * kFenceMeters);
			if (std::cos(half) > 0.0) {
				reach = std::min(reach, 0.45 * length / std::cos(half));
			}
			return at + bisector * reach;
		};
		const glm::dvec2 outerA = cornerAt(edge.start, a, along, [&](const Segment& each) {
			return each.end == edge.start ? std::optional(each.start) : std::nullopt;
		});
		const glm::dvec2 outerB = cornerAt(edge.end, b, -along, [&](const Segment& each) {
			return each.start == edge.end ? std::optional(each.end) : std::nullopt;
		});
		return NavOutline{
			.ring = {edge.start, frame.toPlace(outerA), frame.toPlace(outerB), edge.end}, .blocked = true, .provenanceId = kFenceBlocker
		};
	}

	void Fence::gather(PatchEdits& edits) {
		if (!isRaised) {
			changed.clear();
			return;
		}
		std::map<Ends, Segment> edges; // to look at, whether they are still there or not
		std::set<Ends>			there;
		for (const SpaceBox& box : changed) {
			for (const std::int32_t id : postGrid.idsIn(box)) {
				const Ends& ends = posts.at(id).ends;
				edges.emplace(ends, Segment{ends.first, ends.second});
			}
			for (const Segment& edge : ground.meshEdgesNear(box)) {
				edges.insert_or_assign({edge.start, edge.end}, edge);
				there.insert({edge.start, edge.end});
			}
		}
		// One whose post lies near a box may itself end just outside it.
		for (const auto& [ends, edge] : edges) {
			if (!there.contains(ends)) {
				for (const Segment& each : ground.meshEdgesNear(boxOf(planet, edge))) {
					if (each.start == ends.first && each.end == ends.second) {
						there.insert(ends);
					}
				}
			}
		}
		changed.clear();
		for (const auto& [ends, edge] : edges) {
			const std::optional<NavOutline> wanted =
				there.contains(ends) && isWanted(boxOf(planet, edge)) ? outlineAt(edge) : std::nullopt;
			const auto found = postAt.find(ends);
			if (found != postAt.end()) {
				const std::int32_t id = found->second;
				const Post&		   post = posts.at(id);
				if (wanted && post.outline.ring == wanted->ring) {
					continue;
				}
				edits.removes.push_back(post.ring);
				postGrid.erase(id);
				posts.erase(id);
				freeIds.push_back(id);
				postAt.erase(found);
			}
			if (wanted) {
				std::int32_t id = nextId;
				if (freeIds.empty()) {
					++nextId;
				} else {
					id = freeIds.back();
					freeIds.pop_back();
				}
				edits.adds.push_back(*wanted);
				postGrid.insert(id, boxRound(planet, wanted->ring));
				posts.insert_or_assign(id, Post{.ends = ends, .outline = *wanted});
				postAt.emplace(ends, id);
				coming.push_back(id);
			}
		}
	}

	void Fence::landed(std::span<const RingId> added) {
		for (std::size_t at = 0; at < coming.size(); ++at) {
			posts.at(coming[at]).ring = added[at];
		}
		coming.clear();
	}

	std::vector<NavOutline> Fence::outlines() const {
		std::vector<NavOutline> all;
		for (const auto& [ends, id] : postAt) {
			all.push_back(posts.at(id).outline);
		}
		return all;
	}

} // namespace prototype
