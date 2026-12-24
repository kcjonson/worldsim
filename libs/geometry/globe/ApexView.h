#pragma once

#include "../nav/CorridorWidth.h"
#include "Frame.h"
#include "PatchableMesh.h"
#include "PlainVector.h"

#include <algorithm>
#include <array>
#include <concepts>
#include <cstdint>
#include <limits>
#include <utility>

// What nav/CorridorWidth.h measures through on the round planet. Internal to geometry.

namespace geometry::globe {

	// nav/CorridorWidth.h's measures in a frame's millimetres. Near the frame's origin, where a width is, they
	// are good to a millionth of one however long the edges are.
	inline std::int64_t floorLength(const PlainVector2& offset) {
		return static_cast<std::int64_t>(lengthOf(offset));
	}

	inline bool lengthBelow(const PlainVector2& offset, std::int64_t bound) {
		return dot(offset, offset) < static_cast<double>(bound) * static_cast<double>(bound);
	}

	inline bool lineDistanceBelow(const PlainVector2& point, const PlainVector2& from, const PlainVector2& to, std::int64_t bound) {
		const PlainVector2 edge = to - from;
		const double	   area = cross(edge, point - from);
		return area * area < static_cast<double>(bound) * static_cast<double>(bound) * dot(edge, edge);
	}

	inline bool segmentDistanceBelow(const PlainVector2& point, const PlainVector2& from, const PlainVector2& to, std::int64_t bound) {
		if (dot(point - from, to - from) <= 0.0) {
			return lengthBelow(point - from, bound);
		}
		if (dot(point - to, from - to) <= 0.0) {
			return lengthBelow(point - to, bound);
		}
		return lineDistanceBelow(point, from, to, bound);
	}

	inline PlainVector2 unitOf(const PlainVector2& a) {
		return a * (1.0 / lengthOf(a));
	}

	// Vertices in millimetres, with their parts, flat round the corner a width is at. A width is a few metres at most, and
	// flat and round differ by less than a millionth of a millimetre there.
	class ApexView {
	  public:
		ApexView(const NavView& mesh, std::uint32_t apex)
			: mesh(mesh),
			  frame(mesh.mesh->globe(), mesh.vertex(apex)) {}

		const nav::NavTriangle& triangle(std::int32_t id) const { return mesh.triangle(id); }

		PlainVector2 vertex(std::uint32_t id) const {
			Known& known = met[id % met.size()];
			if (known.id != id) {
				known = {id, PlainVector2(frame.toMeters(mesh.vertex(id))) * static_cast<double>(kMillimetersPerMeter)};
			}
			return known.at;
		}

	  private:
		struct Known {
			std::uint32_t id = std::numeric_limits<std::uint32_t>::max();
			PlainVector2  at{};
		};

		const NavView&				  mesh;
		Frame						  frame;
		mutable std::array<Known, 32> met; // a search asks for the same few corners again and again
	};

	// An ApexView that is already there, for measuring every width at one corner in the same frame.
	struct AtApex {
		const ApexView& apex;

		const nav::NavTriangle& triangle(std::int32_t id) const { return apex.triangle(id); }
		PlainVector2			vertex(std::uint32_t id) const { return apex.vertex(id); }
	};

	struct NearestOnLine {
		double distance = std::numeric_limits<double>::infinity();
		int	   end = -1; // 0 or 1 when the nearest spot is that end of the line
	};

	// How near the apex, which is the frame's middle, the part of a line between two sides comes; infinitely far for a line
	// that isn't between them. `right` and `left` are unit vectors, and a line on a side counts as between.
	inline NearestOnLine
	nearestBetweenSides(const PlainVector2& right, const PlainVector2& left, const PlainVector2& from, const PlainVector2& to) {
		constexpr double   kOnSideMillimeters = 1e-6;
		const PlainVector2 way = to - from;
		double			   first = 0.0;
		double			   last = 1.0;
		const auto		   clip = [&](double start, double slope) {
			start += kOnSideMillimeters;
			if (start < 0.0 && start + slope < 0.0) {
				last = -1.0;
			} else if (start < 0.0) {
				first = std::max(first, -start / slope);
			} else if (start + slope < 0.0) {
				last = std::min(last, -start / slope);
			}
		};
		// A frame's y runs south, so left of a line on the ground is where this is negative.
		clip(-cross(right, from), -cross(right, way));
		clip(cross(left, from), cross(left, way));
		if (first > last) {
			return {};
		}
		const double part = std::clamp(-dot(from, way) / dot(way, way), first, last);
		if (part == 0.0) {
			return {lengthOf(from), 0};
		}
		if (part == 1.0) {
			return {lengthOf(to), 1};
		}
		return {lengthOf(from + way * part), -1};
	}

	// The rest of corridor::widthAt here: the nearest obstacle between the triangle's two sides at the apex, by going on
	// through every edge that comes nearer between them than what is found so far. Nothing further off than the width may
	// change it, its obstacle's name included, or refreshWidths would leave it stale.
	template <typename View, typename Blocked, typename FirstVisit>
		requires(std::same_as<View, ApexView> || std::same_as<View, AtApex>)
	nav::corridor::Width
	acrossBase(const View& view, Blocked& blocked, FirstVisit& firstVisit, std::int32_t triangle, int apex, nav::corridor::Width width) {
		const auto vertexOf = [&view](std::int32_t of, int at) {
			return view.triangle(of).v[static_cast<std::size_t>(at % 3)];
		};
		const std::uint32_t own = vertexOf(triangle, apex);
		const PlainVector2	right = unitOf(view.vertex(vertexOf(triangle, apex + 1)));
		const PlainVector2	left = unitOf(view.vertex(vertexOf(triangle, apex + 2)));
		auto				nearest = static_cast<double>(width.mm);

		// Obstacles that share a corner are equally near, and which is met first is chance: the one with the lowest blocker.
		const auto faceAtCorner = [&](std::int32_t from, std::uint32_t corner) {
			std::int32_t found = nav::corridor::kOutsideMesh;
			const auto	 name = [&view](std::int32_t face) {
				  return std::pair(view.triangle(face).faceBlocker, view.triangle(face).faceOpening);
			};
			nav::corridor::anyAroundVertex(view, from, corner, [&](std::int32_t face) {
				if (blocked(face) && (found < 0 || name(face) < name(found))) {
					found = face;
				}
				return false;
			});
			return found;
		};
		const auto enter = [&](const auto& self, std::int32_t from, int edge) -> void {
			const NearestOnLine at =
				nearestBetweenSides(right, left, view.vertex(vertexOf(from, edge)), view.vertex(vertexOf(from, edge + 1)));
			if (at.distance >= nearest) {
				return;
			}
			if (const std::int32_t face = nav::corridor::obstacleFaceOfEdge(view, blocked, from, edge); face != nav::corridor::kNoFace) {
				nearest = at.distance;
				width = {static_cast<std::int64_t>(nearest), at.end < 0 ? face : faceAtCorner(from, vertexOf(from, edge + at.end))};
				return;
			}
			const std::int32_t next = view.triangle(from).neighbor[static_cast<std::size_t>(edge)];
			if (next < 0 || !firstVisit(next)) {
				return;
			}
			for (int other = 0; other < 3; ++other) {
				// Round a corner of open ground the way leads back to the apex, whose own edges are no gap.
				const bool atApex = vertexOf(next, other) == own || vertexOf(next, other + 1) == own;
				if (!atApex && view.triangle(next).neighbor[static_cast<std::size_t>(other)] != from) {
					self(self, next, other);
				}
			}
		};
		firstVisit(triangle);
		enter(enter, triangle, (apex + 1) % 3);
		return width;
	}

	// corridor's searches find this by the type of their view.
	inline ApexView readFrom(const NavView& mesh, std::uint32_t apex) {
		return {mesh, apex};
	}
	inline AtApex readFrom(const AtApex& view, std::uint32_t /*apex*/) {
		return view;
	}

} // namespace geometry::globe

namespace geometry::nav::corridor {

	template <>
	inline constexpr bool kFindsNearest<globe::AtApex> = true;

} // namespace geometry::nav::corridor
