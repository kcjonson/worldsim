#include "WallSides.h"

#include "OpeningGeometry.h"
#include "SnapGuidesDetail.h"
#include "StructureFrame.h"

#include <assets/ConstructionRegistry.h>
#include <predicates/Predicates.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <numeric>
#include <unordered_map>

namespace construction {

	namespace {

		constexpr float kMillimetersPerMeter = 1000.0F;
		// How far off a centreline a point is taken to read the region on that side: well inside the 0.8 m
		// clearance walls keep from one another, so no other wall lies between but one back to back across a
		// seam (regionProbe).
		constexpr double kSideProbeMillimeters = 50.0;

		float halfThicknessMeters(const WallSegment& segment) {
			const auto* preset = assets::ConstructionRegistry::Get().getThicknessPreset(segment.material, segment.thicknessPreset);
			return preset != nullptr ? static_cast<float>(preset->halfThicknessMm) / kMillimetersPerMeter : 0.0F;
		}

		VertexId vertexRoot(std::unordered_map<VertexId, VertexId>& parent, VertexId vertex) {
			auto entry = parent.try_emplace(vertex, vertex).first;
			while (entry->second != vertex) {
				vertex = entry->second;
				entry = parent.try_emplace(vertex, vertex).first;
			}
			return vertex;
		}

		// Whether completing the segment closes a loop: two of the places it touches the rest (its ends, and the walls
		// whose seam links land part way along it) are joined through built walls other than itself and seam links.
		bool closesALoop(
			const ConstructionWorld& world, const world::Frame& frame, const WallSegment& segment, const std::vector<SeamClosure>& closures
		) {
			std::unordered_map<VertexId, VertexId> parent;
			const auto							   join = [&parent](VertexId first, VertexId second) {
				parent[vertexRoot(parent, first)] = vertexRoot(parent, second);
			};
			for (const WallSegment& wall : world.segments()) {
				if (wall.id != segment.id && isBuilt(wall)) {
					join(wall.v0, wall.v1);
				}
			}
			// The vertex a link end stands on: the wall's own vertex there, or for a point part way along a wall
			// other than the segment, either of its ends, which that wall joins. None part way along the segment.
			const auto anchor = [&world, &frame, &segment](SegmentId wallId, const geometry::Vec2i64& point) -> std::optional<VertexId> {
				const WallSegment* wall = world.getSegment(wallId);
				if (wall == nullptr) {
					return std::nullopt;
				}
				for (const VertexId vertex : {wall->v0, wall->v1}) {
					if (vertexInFrame(frame, world, vertex) == point) {
						return vertex;
					}
				}
				return wall->id == segment.id ? std::nullopt : std::optional<VertexId>{wall->v0};
			};
			std::vector<VertexId> touches{segment.v0, segment.v1};
			for (const SeamClosure& closure : closures) {
				for (const SeamLink& link : closure.links) {
					const std::optional<VertexId> from = anchor(link.fromWall, link.from);
					const std::optional<VertexId> to = anchor(link.toWall, link.to);
					if (from && to) {
						join(*from, *to);
					} else if (from && link.toWall == segment.id) {
						touches.push_back(*from);
					} else if (to && link.fromWall == segment.id) {
						touches.push_back(*to);
					}
				}
			}
			std::vector<VertexId> roots;
			for (const VertexId touch : touches) {
				roots.push_back(vertexRoot(parent, touch));
			}
			std::ranges::sort(roots);
			return std::adjacent_find(roots.begin(), roots.end()) != roots.end();
		}

		// A point `distance` mm off the centreline from `from` to `to` at `fraction` of its length, to the left of
		// from-to (+90 degrees) or to the right.
		geometry::Vec2i64 sideProbe(const geometry::Vec2i64& from, const geometry::Vec2i64& to, double fraction, bool left, double distance) {
			const double alongX = static_cast<double>(to.x - from.x);
			const double alongY = static_cast<double>(to.y - from.y);
			const double scale = (left ? distance : -distance) / std::hypot(alongX, alongY);
			return world::rounded(from, {alongX * fraction - alongY * scale, alongY * fraction + alongX * scale});
		}

		// The point a region is read at beside the segment: kSideProbeMillimeters off its centreline, or where that
		// lands in the slot between it and a neighbour's wall back to back with it, just past that wall.
		geometry::Vec2i64 regionProbe(
			const ConstructionWorld&		world,
			std::span<const SeamClosure>	closures,
			const WallSegment&				segment,
			const geometry::Vec2i64&		from,
			const geometry::Vec2i64&		to,
			double							fraction,
			bool							left
		) {
			const geometry::Vec2i64 probe = sideProbe(from, to, fraction, left, kSideProbeMillimeters);
			for (const SeamClosure& closure : closures) {
				if (closure.shape != SeamClosureShape::BackToBack || (closure.wall != segment.id && closure.partner != segment.id) ||
					geometry::pointInPolygon(probe, closure.fill) != geometry::PointInPolygon::Inside) {
					continue;
				}
				const WallSegment* behind = world.getSegment(closure.wall == segment.id ? closure.partner : closure.wall);
				if (behind == nullptr) {
					continue;
				}
				const double past =
					static_cast<double>(halfThicknessMeters(segment) + 2.0F * halfThicknessMeters(*behind)) * kMillimetersPerMeter +
									static_cast<double>(2 * snap_guides::kFlushInsetSafetyMm) + kSideProbeMillimeters;
				return sideProbe(from, to, fraction, left, past);
			}
			return probe;
		}
		// The room `point` lies in, or rooms.size() for open ground.
		std::size_t regionAt(const std::vector<RoomFace>& rooms, const geometry::Vec2i64& point) {
			for (std::size_t room = 0; room < rooms.size(); ++room) {
				if (pointInRoom(point, rooms[room].ring, rooms[room].holes) == geometry::PointInPolygon::Inside) {
					return room;
				}
			}
			return rooms.size();
		}

		std::size_t rootOf(std::vector<std::size_t>& parent, std::size_t region) {
			while (parent[region] != region) {
				parent[region] = parent[parent[region]];
				region = parent[region];
			}
			return region;
		}

	} // namespace

	namespace {

		// The band of `segment`, its ends where `place` puts its vertices.
		template <typename Place>
		std::optional<WallBand> bandOf(const ConstructionWorld& world, const WallSegment& segment, Place&& place) {
			const Vertex* first = world.getVertex(segment.v0);
			const Vertex* second = world.getVertex(segment.v1);
			const float	  halfThickness = halfThicknessMeters(segment);
			if (first == nullptr || second == nullptr || halfThickness <= 0.0F) {
				return std::nullopt;
			}
			const auto freeAt = [&](const Vertex& vertex) {
				return std::none_of(vertex.segments.begin(), vertex.segments.end(), [&](SegmentId other) {
					const WallSegment* wall = world.getSegment(other);
					return other != segment.id && wall != nullptr && isBuilt(*wall);
				});
			};
			return WallBand{
				.start				 = place(*first),
				.end				 = place(*second),
				.halfThicknessMeters = halfThickness,
				.freeStart			 = freeAt(*first),
				.freeEnd			 = freeAt(*second),
			};
		}

	} // namespace

	std::optional<WallBand> wallBand(const ConstructionWorld& world, const world::Frame& frame, const WallSegment& segment) {
		const std::optional<WallInFrame> inReach = inFrame(frame, world, segment);
		if (!inReach) {
			return std::nullopt;
		}
		const auto meters = [](const geometry::Vec2i64& millimeters) {
			const auto perMeter = static_cast<double>(geometry::kMillimetersPerMeter);
			return glm::vec2{
				static_cast<float>(static_cast<double>(millimeters.x) / perMeter), static_cast<float>(static_cast<double>(millimeters.y) / perMeter)
			};
		};
		return bandOf(world, segment, [&](const Vertex& vertex) { return meters(vertex.id == segment.v0 ? inReach->start : inReach->end); });
	}

	std::optional<std::array<geometry::Vec2i64, 2>> pointsBesideOpening(
		const ConstructionWorld& world, const world::Frame& frame, const Opening& opening, std::span<const SeamClosure> closures
	) {
		const WallSegment* host = world.getSegment(opening.segment);
		if (host == nullptr) {
			return std::nullopt;
		}
		const std::optional<geometry::Vec2i64> first = vertexInFrame(frame, world, host->v0);
		const std::optional<geometry::Vec2i64> second = vertexInFrame(frame, world, host->v1);
		if (!first || !second) {
			return std::nullopt;
		}
		const auto beside = [&](bool left) { return regionProbe(world, closures, *host, *first, *second, opening.t, left); };
		return std::array{beside(true), beside(false)};
	}

	WallClosure::WallClosure(const ConstructionWorld& world, SegmentId segmentId) {
		if (const StructureGroup* structure = world.structureOfWall(segmentId)) {
			*this = WallClosure(world, segmentId, BuiltSeamClosures(world, *structure));
		}
	}

	WallClosure::WallClosure(const ConstructionWorld& world, SegmentId segmentId, const BuiltSeamClosures& builtClosures) {
		const WallSegment* segment = world.getSegment(segmentId);
		const Vertex*	   first = segment != nullptr ? world.getVertex(segment->v0) : nullptr;
		const Vertex*	   second = segment != nullptr ? world.getVertex(segment->v1) : nullptr;
		if (first == nullptr || second == nullptr) {
			return;
		}
		const glm::dvec2 run = world::offsetExact(first->point, second->point);
		const glm::vec2	 direction = glm::vec2(glm::normalize(run));
		const glm::vec2	 left{-direction.y, direction.x};
		const float		 halfThickness = halfThicknessMeters(*segment);
		const auto		 halfLength = static_cast<float>(glm::length(run) * 0.5);
		const WallStand	 leftStand{
			 .midpoint = world::lerp(first->point, second->point, 0.5), .outward = left, .halfThicknessMeters = halfThickness, .halfLengthMeters = halfLength
		 };
		const WallStand rightStand{.midpoint = leftStand.midpoint, .outward = -left, .halfThicknessMeters = halfThickness, .halfLengthMeters = halfLength};
		sides = {leftStand, rightStand};
		frame = builtClosures.frame();
		const std::optional<geometry::Vec2i64> firstMm = inFrame(frame, world, *first);
		const std::optional<geometry::Vec2i64> secondMm = inFrame(frame, world, *second);
		if (!firstMm || !secondMm) {
			return;
		}
		std::vector<SeamClosure>		scratch;
		const std::vector<SeamClosure>& closures = builtClosures.takingAsBuilt(segmentId, scratch);
		if (!closesALoop(world, frame, *segment, closures)) {
			return;
		}

		// The regions once the segment is built: each room, and open ground last. Built doors join the
		// regions either side of them, unless locked.
		rooms = detectRooms(world, builtClosures.structure(), closures, segmentId);
		regionRoots.resize(rooms.size() + 1);
		std::iota(regionRoots.begin(), regionRoots.end(), std::size_t{0});
		for (const Opening& opening : world.openings()) {
			if (opening.state != FoundationState::Built || !isDoor(opening) || opening.setting == DoorSetting::LockedClosed) {
				continue;
			}
			const std::optional<std::array<geometry::Vec2i64, 2>> beside = pointsBesideOpening(world, frame, opening);
			if (!beside) {
				continue;
			}
			const std::size_t one = rootOf(regionRoots, regionAt(rooms, (*beside)[0]));
			const std::size_t other = rootOf(regionRoots, regionAt(rooms, (*beside)[1]));
			regionRoots[one] = other;
		}
		for (std::size_t region = 0; region < regionRoots.size(); ++region) {
			regionRoots[region] = rootOf(regionRoots, region);
		}
		const std::size_t open = regionRoots[rooms.size()];
		const std::size_t leftRoot = regionRoots[regionAt(rooms, regionProbe(world, closures, *segment, *firstMm, *secondMm, 0.5, true))];
		const std::size_t rightRoot = regionRoots[regionAt(rooms, regionProbe(world, closures, *segment, *firstMm, *secondMm, 0.5, false))];
		oneSideOut = (leftRoot == open) != (rightRoot == open);
		if (!oneSideOut) {
			return;
		}
		shutRoot = leftRoot == open ? rightRoot : leftRoot;
		WallStand						 outside = leftRoot == open ? leftStand : rightStand;
		auto							 region = std::make_shared<ShutRegion>(ShutRegion{.frame = frame, .rooms = {}});
		for (std::size_t room = 0; room < rooms.size(); ++room) {
			if (regionRoots[room] == shutRoot) {
				region->rooms.push_back({.ring = rooms[room].ring, .holes = rooms[room].holes});
			}
		}
		outside.shutRegion = std::move(region);
		sides = {std::move(outside)};
	}

	bool WallClosure::shutsIn(const world::WorldPoint& point) const {
		return oneSideOut && frame.reaches(point) && regionRoots[regionAt(rooms, frame.millimeters(point))] == shutRoot;
	}

	std::vector<WallStand> wallStands(const ConstructionWorld& world, SegmentId segment) {
		return WallClosure(world, segment).stands();
	}

	std::vector<WallStand> wallStands(const ConstructionWorld& world, SegmentId segment, const BuiltSeamClosures& builtClosures) {
		return WallClosure(world, segment, builtClosures).stands();
	}

} // namespace construction
