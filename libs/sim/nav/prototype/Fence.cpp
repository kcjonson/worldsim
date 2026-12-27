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

	// The side that the two strips at a corner share, on the line that halves the angle outside the ground. Reckoned from the
	// corner, for both strips to have the same places to the millimetre.
	Fence::Side Fence::sideAt(const Place& corner, const Place& before, const Place& after) const {
		const Frame		 frame(planet, corner);
		const glm::dvec2 back = frame.toMeters(before);
		const glm::dvec2 on = frame.toMeters(after);
		const glm::dvec2 along = glm::normalize(on);
		const glm::dvec2 outward(-along.y, along.x); // right seen from above, as y runs south
		double			 half = std::atan2(glm::dot(back, outward), glm::dot(back, along));
		half = (half <= 0.0 ? half + 2.0 * std::numbers::pi : half) / 2.0;
		double reach = std::min(kFenceMeters / std::max(std::sin(half), 1.0e-6), 2.0 * kFenceMeters);
		if (std::cos(half) > 0.0) {
			reach = std::min(reach, 0.45 * std::min(glm::length(back), glm::length(on)) / std::cos(half));
		}
		const glm::dvec2 bisector = along * std::cos(half) + outward * std::sin(half);
		const double	 over = std::min(kFenceOverlapMeters / std::max(std::sin(half), 1.0e-6), 2.0 * kFenceOverlapMeters);
		return {.inner = frame.toPlace(-bisector * over), .outer = frame.toPlace(bisector * reach)};
	}

	// A strip beside the edge, on its right seen from above, as the ground is on its left.
	std::optional<NavOutline> Fence::outlineAt(const Segment& edge) const {
		if (glm::length(Frame(planet, edge.start).toMeters(edge.end)) < kLeastEdgeMeters) {
			return std::nullopt;
		}
		// The next edge round at a corner, going outside the ground from the edge itself.
		const auto next = [this](const Place& corner, const Place& from, double side, const auto& farEnd) {
			const Frame				   frame(planet, corner);
			const glm::dvec2		   along = frame.toMeters(from);
			const glm::dvec2		   outward = glm::dvec2(-along.y, along.x) * side;
			const std::array<Place, 1> spot{corner};
			double					   least = 3.0 * std::numbers::pi;
			Place					   nearest = from;
			for (const Segment& each : ground.meshEdgesNear(boxRound(planet, spot))) {
				if (const std::optional<Place> far = farEnd(each)) {
					const glm::dvec2 way = frame.toMeters(*far);
					double			 angle = std::atan2(glm::dot(way, outward), glm::dot(way, along));
					angle += angle <= 0.0 ? 2.0 * std::numbers::pi : 0.0;
					if (angle < least) {
						least = angle;
						nearest = *far;
					}
				}
			}
			return nearest;
		};
		const Place before = next(edge.start, edge.end, 1.0, [&](const Segment& each) {
			return each.end == edge.start ? std::optional(each.start) : std::nullopt;
		});
		const Place after = next(edge.end, edge.start, -1.0, [&](const Segment& each) {
			return each.start == edge.end ? std::optional(each.end) : std::nullopt;
		});
		const Side first = sideAt(edge.start, before, edge.end);
		const Side last = sideAt(edge.end, edge.start, after);
		return NavOutline{
			.ring = {first.inner, first.outer, last.outer, last.inner},
			.blocked = true,
			.provenanceId = kFenceBlocker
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
		// A strip's corners go by the edges next to it too, which may reach far outside the box they changed in.
		std::set<Place> corners;
		for (const auto& [ends, edge] : edges) {
			corners.insert(ends.first);
			corners.insert(ends.second);
		}
		for (const Place& corner : corners) {
			const std::array<Place, 1> spot{corner};
			for (const Segment& edge : ground.meshEdgesNear(boxRound(planet, spot))) {
				if (edge.start == corner || edge.end == corner) {
					edges.insert_or_assign({edge.start, edge.end}, edge);
					there.insert({edge.start, edge.end});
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
