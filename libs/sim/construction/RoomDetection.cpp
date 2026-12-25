#include "RoomDetection.h"

#include "SnapGuidesDetail.h"
#include "StructureFrame.h"

#include <arrangement/Arrangement.h>
#include <arrangement/HalfEdge.h>
#include <assets/ConstructionRegistry.h>
#include <boolean/RingBoolean.h>
#include <core/Int128.h>
#include <core/IntegerDivision.h>
#include <offset/WallOffset.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace construction {

	namespace {

		// The arrangement provenance of a seam link from a free end, and of a cap across the slot between two walls
		// back to back, numbered down from kFirstSeamCapProvenance by the closure's index: not walls, so no room names
		// them among its walls.
		constexpr std::int64_t kSeamLinkProvenance = -1;
		constexpr std::int64_t kFirstSeamCapProvenance = -2;

		// How far each wall's band is grown, at its sides and its ends, when judging whether a face is closed ground:
		// half the widest gap a seam closure accepts between two bands (each flush inset's safety and the slack) and a
		// millimetre for the rounding of band corners, so the millimetre slots between bands that closures meet read as
		// closed too.
		constexpr std::int64_t kClosedGapGrowthMm = (2 * snap_guides::kFlushInsetSafetyMm + kSeamSlackMm + 1 + 1) / 2;

		// The band of a wall from `start` to `end` grown by kClosedGapGrowthMm all round, its ends rounded to the
		// millimetre.
		geometry::Ring grownBand(const geometry::Vec2i64& start, const geometry::Vec2i64& end, std::int64_t halfThicknessMm) {
			const double			alongX = static_cast<double>(end.x - start.x);
			const double			alongY = static_cast<double>(end.y - start.y);
			const double			scale = static_cast<double>(kClosedGapGrowthMm) / std::hypot(alongX, alongY);
			const geometry::Vec2d past{alongX * scale, alongY * scale};
			return geometry::band(
				world::rounded(start, {-past.x, -past.y}), world::rounded(end, past), halfThicknessMm + kClosedGapGrowthMm
			);
		}

		std::pair<geometry::Vec2i64, geometry::Vec2i64> boundsOf(const geometry::Ring& ring) {
			geometry::Vec2i64 low = ring.front();
			geometry::Vec2i64 high = ring.front();
			for (const geometry::Vec2i64& point : ring) {
				low = {std::min(low.x, point.x), std::min(low.y, point.y)};
				high = {std::max(high.x, point.x), std::max(high.y, point.y)};
			}
			return {low, high};
		}

		geometry::Ring faceRing(const geometry::HalfEdgeMesh& mesh, const geometry::Face& face) {
			geometry::Ring ring;
			ring.reserve(face.halfEdges.size());
			for (std::size_t he : face.halfEdges) {
				ring.push_back(mesh.vertices[mesh.halfEdges[he].origin]);
			}
			return ring;
		}

		// A point strictly inside `ring` and outside every hole, found on horizontal
		// lines halfway between consecutive distinct vertex heights (no vertex lies on
		// them, so every edge they meet is a proper crossing). Crossings pair up into
		// inside spans; the midpoint of the widest span that the exact query confirms
		// wins, the lowest line and then the leftmost span taking ties.
		std::optional<geometry::Vec2i64> pointInsideRoom(const geometry::Ring& ring, const std::vector<geometry::Ring>& holes) {
			std::vector<const geometry::Ring*> boundaries;
			boundaries.reserve(holes.size() + 1);
			boundaries.push_back(&ring);
			for (const geometry::Ring& hole : holes) {
				boundaries.push_back(&hole);
			}

			std::vector<std::int64_t> heights;
			for (const geometry::Ring* boundary : boundaries) {
				for (const geometry::Vec2i64& v : *boundary) {
					heights.push_back(v.y);
				}
			}
			std::sort(heights.begin(), heights.end());
			heights.erase(std::unique(heights.begin(), heights.end()), heights.end());

			std::optional<geometry::Vec2i64> best;
			std::int64_t					 bestWidth = 0;
			std::vector<std::int64_t>		 crossings;
			for (std::size_t i = 0; i + 1 < heights.size(); ++i) {
				if (heights[i + 1] - heights[i] < 2) {
					continue;
				}
				const std::int64_t y = heights[i] + (heights[i + 1] - heights[i]) / 2;

				crossings.clear();
				for (const geometry::Ring* boundary : boundaries) {
					const std::size_t n = boundary->size();
					for (std::size_t k = 0; k < n; ++k) {
						geometry::Vec2i64 low = (*boundary)[k];
						geometry::Vec2i64 high = (*boundary)[(k + 1) % n];
						if ((low.y < y) == (high.y < y)) {
							continue;
						}
						if (low.y > high.y) {
							std::swap(low, high);
						}
						// Both factors are bounded by one edge's extent, so the product fits.
						crossings.push_back(low.x + geometry::floorDiv((y - low.y) * (high.x - low.x), high.y - low.y));
					}
				}
				std::sort(crossings.begin(), crossings.end());

				for (std::size_t k = 0; k + 1 < crossings.size(); k += 2) {
					const std::int64_t width = crossings[k + 1] - crossings[k];
					if (width <= bestWidth) {
						continue;
					}
					const geometry::Vec2i64 candidate{crossings[k] + width / 2, y};
					if (pointInRoom(candidate, ring, holes) == geometry::PointInPolygon::Inside) {
						best = candidate;
						bestWidth = width;
					}
				}
			}
			return best;
		}

	} // namespace

	geometry::PointInPolygon pointInRoom(const geometry::Vec2i64&			point,
										 const geometry::Ring&				ring,
										 const std::vector<geometry::Ring>& holes) {
		const geometry::PointInPolygon outer = geometry::pointInPolygon(point, ring);
		if (outer != geometry::PointInPolygon::Inside) {
			return outer;
		}
		for (const geometry::Ring& hole : holes) {
			switch (geometry::pointInPolygon(point, hole)) {
				case geometry::PointInPolygon::Inside:
					return geometry::PointInPolygon::Outside;
				case geometry::PointInPolygon::OnBoundary:
					return geometry::PointInPolygon::OnBoundary;
				case geometry::PointInPolygon::Outside:
					break;
			}
		}
		return geometry::PointInPolygon::Inside;
	}

	std::vector<RoomFace> detectRooms(const ConstructionWorld& world, SegmentId takenAsBuilt) {
		std::vector<RoomFace> rooms;
		for (const StructureGroup& structure : world.structures()) {
			for (RoomFace& room : detectRooms(world, structure, seamClosures(world, structure, SeamWalls::Built, takenAsBuilt), takenAsBuilt)) {
				rooms.push_back(std::move(room));
			}
		}
		return rooms;
	}

	std::vector<RoomFace> detectRooms(
		const ConstructionWorld& world, const StructureGroup& structure, const std::vector<SeamClosure>& closures, SegmentId takenAsBuilt
	) {
		const world::Frame& frame = structure.frame;
		// Where a seam link ends part way along a wall, the room's outline turns there, so the wall goes in split.
		std::unordered_map<SegmentId, std::vector<geometry::Vec2i64>> feetOn;
		for (const SeamClosure& closure : closures) {
			for (const SeamLink& link : closure.links) {
				feetOn[link.fromWall].push_back(link.from);
				feetOn[link.toWall].push_back(link.to);
			}
		}

		// Gather built wall centerlines as arrangement input, tagged with the wall
		// SegmentId so extracted faces carry it back as provenance. Openings
		// (doors/windows) do NOT split a segment -- a doored wall is still one
		// centerline -- so whole segments enclose; no opening handling is needed.
		std::vector<geometry::InputSegment> inputs;
		inputs.reserve(world.segments().size() + closures.size());
		// What is solid: each wall's band and each closure's fill, for faces a closure bounds.
		std::vector<geometry::Ring> solid;
		std::int64_t				widestHalf = 0;
		for (const SeamClosure& closure : closures) {
			solid.push_back(closure.fill);
		}
		for (const WallSegment& seg : world.segments()) {
			if ((seg.state != FoundationState::Built && seg.id != takenAsBuilt) || !structure.holdsWall(seg.id)) {
				continue;
			}
			const std::optional<geometry::Vec2i64> start = vertexInFrame(frame, world, seg.v0);
			const std::optional<geometry::Vec2i64> finish = vertexInFrame(frame, world, seg.v1);
			if (!start || !finish) {
				continue;
			}
			const geometry::Vec2i64& v0 = *start;
			const geometry::Vec2i64& v1 = *finish;
			const assets::ThicknessPreset* preset =
				assets::ConstructionRegistry::Get().getThicknessPreset(seg.material, seg.thicknessPreset);
			if (preset != nullptr && preset->halfThicknessMm > 0 && v0 != v1) {
				solid.push_back(grownBand(v0, v1, preset->halfThicknessMm));
				widestHalf = std::max(widestHalf, preset->halfThicknessMm);
			}
			// SegmentId is uint64 but InputSegment::index is int64. SegmentIds are
			// allocated from a counter starting at 1 and never approach INT64_MAX, so
			// this narrowing is value-preserving and round-trips exactly back to a
			// SegmentId via the provenance below.
			const auto provenance = static_cast<std::int64_t>(seg.id);
			const auto feet = feetOn.find(seg.id);
			if (feet == feetOn.end()) {
				inputs.push_back({v0, v1, provenance});
				continue;
			}
			std::vector<geometry::Vec2i64>& stops = feet->second;
			const geometry::Vec2i64			 direction = v1 - v0;
			std::ranges::sort(stops, [&](const geometry::Vec2i64& first, const geometry::Vec2i64& second) {
				return std::tuple(geometry::dot(first - v0, direction), first) < std::tuple(geometry::dot(second - v0, direction), second);
			});
			geometry::Vec2i64 from = v0;
			for (const geometry::Vec2i64& stop : stops) {
				if (stop != from && stop != v1) {
					inputs.push_back({from, stop, provenance});
					from = stop;
				}
			}
			inputs.push_back({from, v1, provenance});
		}
		for (std::size_t index = 0; index < closures.size(); ++index) {
			const SeamClosure& closure = closures[index];
			const std::int64_t provenance = closure.shape == SeamClosureShape::BackToBack
												? kFirstSeamCapProvenance - static_cast<std::int64_t>(index)
												: kSeamLinkProvenance;
			for (const SeamLink& link : closure.links) {
				if (link.from != link.to) {
					inputs.push_back({link.from, link.to, provenance});
				}
			}
		}

		std::vector<RoomFace> rooms;
		if (inputs.empty()) {
			return rooms;
		}

		const geometry::Arrangement	 arrangement = geometry::buildArrangement(inputs);
		const geometry::HalfEdgeMesh mesh = geometry::extractFaces(arrangement);

		for (const geometry::Face& face : mesh.faces) {
			if (face.outer || !face.representativePoint.has_value()) {
				continue; // skip outer boundary cycles and any degenerate bounded face
			}
			if (std::ranges::none_of(face.provenance, [](std::int64_t provenance) { return provenance >= 0; })) {
				continue; // seam links alone enclose nothing
			}
			// Closed ground, not a room: a face with a seam link or cap that no one could stand in. The slot between
			// walls back to back, capped at its ends, is a face whose every wall is one of a closure capped on it; any
			// other, such as a pocket where the links between corners cross, is one that the wall bands (grown to close
			// the slots between them) and the closure fills cover whole. A wall back to back somewhere else keeps a room.
			std::unordered_set<std::int64_t> slotWalls;
			for (const std::int64_t provenance : face.provenance) {
				if (provenance <= kFirstSeamCapProvenance) {
					const SeamClosure& closure = closures[static_cast<std::size_t>(kFirstSeamCapProvenance - provenance)];
					slotWalls.insert(static_cast<std::int64_t>(closure.wall));
					slotWalls.insert(static_cast<std::int64_t>(closure.partner));
				}
			}
			const bool slot = !slotWalls.empty() && std::ranges::all_of(face.provenance, [&slotWalls](std::int64_t provenance) {
				return provenance < 0 || slotWalls.contains(provenance);
			});
			const auto covered = [&] {
				const geometry::Ring ring = faceRing(mesh, face);
				const auto [low, high] = boundsOf(ring);
				std::vector<std::vector<geometry::Ring>> without;
				for (const geometry::Ring& piece : solid) {
					const auto [pieceLow, pieceHigh] = boundsOf(piece);
					if (pieceLow.x <= high.x && low.x <= pieceHigh.x && pieceLow.y <= high.y && low.y <= pieceHigh.y) {
						without.push_back({piece});
					}
				}
				return geometry::regionOfFills({{ring}}, without).empty();
			};
			// So is a pocket no bigger than the square between four corners at one point: the short walls that join others
			// where foundations became one can leave one there.
			const std::int64_t across = 2 * (widestHalf + kClosedGapGrowthMm);
			const bool		   pocket = face.signedAreaDoubled <= geometry::Int128::product(2 * across, across);
			const bool		   linked = std::ranges::any_of(face.provenance, [](std::int64_t provenance) { return provenance < 0; });
			if (slot || pocket || (linked && covered())) {
				continue;
			}

			RoomFace room;
			room.frame = frame;
			// Bounded faces are CCW (sign >= 0 -- that is how `outer` is defined), so
			// the exact doubled area is non-negative; holes are subtracted below.
			room.areaDoubled = face.signedAreaDoubled;
			room.representativePoint = *face.representativePoint;
			room.ring = faceRing(mesh, face);

			room.boundingSegmentIds.reserve(face.provenance.size());
			for (const std::int64_t provenance : face.provenance) {
				if (provenance >= 0) {
					room.boundingSegmentIds.push_back(static_cast<SegmentId>(provenance));
				}
			}

			rooms.push_back(std::move(room));
		}

		// Each wall group's outward cycle winds CW. One standing free inside a room is
		// a hole of the smallest room whose ring strictly contains it; its vertices
		// lie on its own group's rings, so only another group's room can contain one.
		// Areas are compared before any hole is subtracted.
		std::vector<std::pair<std::size_t, geometry::Ring>> holeParents;
		for (const geometry::Face& face : mesh.faces) {
			if (!face.outer) {
				continue;
			}
			geometry::Ring			hole = faceRing(mesh, face);
			const geometry::Vec2i64 probe = hole.front();
			std::size_t				parent = std::numeric_limits<std::size_t>::max();
			for (std::size_t ri = 0; ri < rooms.size(); ++ri) {
				if (geometry::pointInPolygon(probe, rooms[ri].ring) != geometry::PointInPolygon::Inside) {
					continue;
				}
				if (parent == std::numeric_limits<std::size_t>::max() || rooms[ri].areaDoubled < rooms[parent].areaDoubled) {
					parent = ri;
				}
			}
			if (parent != std::numeric_limits<std::size_t>::max()) {
				holeParents.emplace_back(parent, std::move(hole));
			}
		}
		for (auto& [parent, hole] : holeParents) {
			rooms[parent].areaDoubled = rooms[parent].areaDoubled + geometry::signedAreaDoubled(hole);
			rooms[parent].holes.push_back(std::move(hole));
		}

		for (RoomFace& room : rooms) {
			// areaDoubled is 2x area in mm^2; /2 for area, /1e6 for mm^2 -> m^2.
			room.area = static_cast<float>(std::fabs(room.areaDoubled.toDouble()) / 2.0e6);
			if (room.holes.empty() ||
				pointInRoom(room.representativePoint, room.ring, room.holes) == geometry::PointInPolygon::Inside) {
				continue;
			}
			// When the scan finds nothing the face's own point stays, unverified: it may lie in a hole.
			if (const std::optional<geometry::Vec2i64> point = pointInsideRoom(room.ring, room.holes)) {
				room.representativePoint = *point;
			}
		}

		return rooms;
	}

} // namespace construction
