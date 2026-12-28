#include "ItemClearance.h"

#include "DrawnAreas.h"
#include "OpeningGeometry.h"
#include "SeamClosure.h"
#include "StructureFrame.h"

#include <assets/ConstructionRegistry.h>
#include <boolean/RingBoolean.h>
#include <core/Vec2i64.h>
#include <offset/WallOffset.h>
#include <polygon/Polygon.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <unordered_map>

namespace construction {

	namespace {

		// The exact tests read integer coordinates, and a face counts as shared ground only with a lattice point strictly
		// inside it, so they run in micrometres: in millimetres a sliver up to 2 mm wide would read as no overlap at all.
		constexpr double kUnitsPerMeter = 1.0e6;
		constexpr double kUnitsPerMillimeter = 1.0e3;
		// A miter at a sharp corner is held to this many insets, so the taken-in ring keeps near its outline.
		constexpr double kMiterLimit = 4.0;

		struct Box {
			glm::vec2 lower{0.0F, 0.0F};
			glm::vec2 upper{0.0F, 0.0F};

			[[nodiscard]] bool meets(const Box& other) const {
				return lower.x <= other.upper.x && upper.x >= other.lower.x && lower.y <= other.upper.y && upper.y >= other.lower.y;
			}
		};

		Box boxOf(const std::vector<glm::vec2>& ring) {
			Box box{ring.front(), ring.front()};
			for (const glm::vec2 point : ring) {
				box.lower = glm::min(box.lower, point);
				box.upper = glm::max(box.upper, point);
			}
			return box;
		}

		std::optional<Box> boxOfAll(const std::vector<std::vector<glm::vec2>>& rings) {
			std::optional<Box> box;
			for (const std::vector<glm::vec2>& ring : rings) {
				if (ring.empty()) {
					continue;
				}
				const Box next = boxOf(ring);
				box = box.has_value() ? Box{glm::min(box->lower, next.lower), glm::max(box->upper, next.upper)} : next;
			}
			return box;
		}

		// `ring` in micrometres, counter-clockwise, consecutive repeats dropped; nothing when that leaves fewer than three
		// points, no area, or a ring that crosses itself.
		std::optional<geometry::Ring> toLattice(const std::vector<glm::vec2>& ring) {
			geometry::Ring out;
			out.reserve(ring.size());
			for (const glm::vec2 point : ring) {
				const geometry::Vec2i64 rounded{
					geometry::roundHalfUp(static_cast<double>(point.x) * kUnitsPerMeter),
					geometry::roundHalfUp(static_cast<double>(point.y) * kUnitsPerMeter)
				};
				if (out.empty() || out.back() != rounded) {
					out.push_back(rounded);
				}
			}
			while (out.size() > 1 && out.back() == out.front()) {
				out.pop_back();
			}
			if (out.size() < 3 || geometry::windingOrder(out) == geometry::Winding::Degenerate || !geometry::isSimple(out).pass) {
				return std::nullopt;
			}
			geometry::ensureCounterClockwise(out);
			return out;
		}

		// `ring` in metres, from integer units `unitsPerMeter` to the metre.
		std::vector<glm::vec2> toMeters(const geometry::Ring& ring, double unitsPerMeter) {
			std::vector<glm::vec2> out;
			out.reserve(ring.size());
			for (const geometry::Vec2i64& point : ring) {
				out.push_back({static_cast<float>(static_cast<double>(point.x) / unitsPerMeter), static_cast<float>(static_cast<double>(point.y) / unitsPerMeter)});
			}
			return out;
		}

		// `ring` (micrometres) with every edge moved left by `inset`, inward where it winds counter-clockwise and outward
		// where clockwise: each corner where its two moved edges cross, the miter held to kMiterLimit insets. Nothing when
		// the result is not a simple ring.
		std::optional<geometry::Ring> insetBy(const geometry::Ring& ring, double inset) {
			const std::size_t		count = ring.size();
			std::vector<glm::dvec2> inward(count);
			for (std::size_t index = 0; index < count; ++index) {
				const geometry::Vec2i64& from = ring[index];
				const geometry::Vec2i64& to = ring[(index + 1) % count];
				const glm::dvec2		 along{static_cast<double>(to.x - from.x), static_cast<double>(to.y - from.y)};
				const double			 length = glm::length(along);
				inward[index] = length > 0.0 ? glm::dvec2{-along.y, along.x} / length : glm::dvec2{0.0, 0.0};
			}
			geometry::Ring out;
			out.reserve(count);
			for (std::size_t index = 0; index < count; ++index) {
				const glm::dvec2 before = inward[(index + count - 1) % count];
				const glm::dvec2 after = inward[index];
				glm::dvec2		 miter = (before + after) * (inset / std::max(1.0 + glm::dot(before, after), 1e-9));
				const double	 miterLength = glm::length(miter);
				if (miterLength > kMiterLimit * inset) {
					miter *= kMiterLimit * inset / miterLength;
				}
				const geometry::Vec2i64 moved = ring[index] + geometry::Vec2i64{geometry::roundHalfUp(miter.x), geometry::roundHalfUp(miter.y)};
				if (out.empty() || out.back() != moved) {
					out.push_back(moved);
				}
			}
			if (out.size() < 3 || geometry::windingOrder(out) != geometry::windingOrder(ring) || !geometry::isSimple(out).pass) {
				return std::nullopt;
			}
			return out;
		}

		// The ring taken in (a clockwise one, a hole, let out) by `insetMm`, by half of that where a part is too narrow for
		// all of it, and as it is where too narrow for that: such a ring meets what touches it.
		geometry::Ring takenInLattice(const geometry::Ring& ring, double insetMm) {
			for (const double inset : {insetMm * kUnitsPerMillimeter, insetMm * kUnitsPerMillimeter * 0.5}) {
				if (std::optional<geometry::Ring> taken = insetBy(ring, inset)) {
					return std::move(*taken);
				}
			}
			return ring;
		}

		/// Walls as the offsetter takes them, the id of each, and the world's openings.
		struct StandingWalls {
			std::vector<geometry::WallSegment>		   segments;
			std::vector<SegmentId>					   ids;
			std::unordered_map<SegmentId, OpeningGaps> openings;

			/// The bands of the walls `graph` indexes, connected through shared ends.
			[[nodiscard]] geometry::WallBands bandsOf(const std::vector<std::size_t>& graph) const {
				std::vector<geometry::WallSegment> members;
				std::vector<SegmentId>			   memberIds;
				members.reserve(graph.size());
				memberIds.reserve(graph.size());
				for (const std::size_t index : graph) {
					members.push_back(segments[index]);
					memberIds.push_back(ids[index]);
				}
				return wallBandsClearOfOpenings(members, memberIds, openings);
			}
		};

		// Every wall segment of `structure` with a thickness that `which` takes, as the offsetter takes it, in its
		// frame's millimetres.
		StandingWalls wallSegmentsOf(const ConstructionWorld& world, const StructureGroup& structure, WallsOf which) {
			StandingWalls walls{.segments = {}, .ids = {}, .openings = openingGapsBySegment(world, {})};
			for (const WallSegment& segment : world.segments()) {
				if ((which == WallsOf::Built && !isBuilt(segment)) || !structure.holdsWall(segment.id)) {
					continue;
				}
				const std::optional<geometry::Vec2i64> first = vertexInFrame(structure.frame, world, segment.v0);
				const std::optional<geometry::Vec2i64> second = vertexInFrame(structure.frame, world, segment.v1);
				const assets::ThicknessPreset* preset = assets::ConstructionRegistry::Get().getThicknessPreset(segment.material, segment.thicknessPreset);
				if (!first || !second || preset == nullptr || preset->halfThicknessMm <= 0 || *first == *second) {
					continue;
				}
				walls.segments.push_back({*first, *second, preset->halfThicknessMm});
				walls.ids.push_back(segment.id);
			}
			return walls;
		}

		// Of the walls `frame` reaches whole, with a thickness, those joined to one of `points` through shared ends, as
		// geometry::connectedWallGraphs groups them: found by the walls at each vertex.
		StandingWalls wallsJoinedTo(const ConstructionWorld& world, const world::Frame& frame, const geometry::Ring& points) {
			std::set<geometry::Vec2i64>				   joints(points.begin(), points.end());
			std::set<VertexId>						   followed;
			std::map<SegmentId, geometry::WallSegment> joined;
			const auto								   follow = [&](const Vertex& from) {
				std::vector<const Vertex*> ahead{&from};
				while (!ahead.empty()) {
					const Vertex& vertex = *ahead.back();
					ahead.pop_back();
					if (!followed.insert(vertex.id).second) {
						continue;
					}
					for (const SegmentId id : vertex.segments) {
						if (joined.contains(id)) {
							continue;
						}
						const WallSegment&				 wall = *world.getSegment(id);
						const std::optional<WallInFrame> ends = inFrame(frame, world, wall);
						const assets::ThicknessPreset*	 preset = assets::ConstructionRegistry::Get().getThicknessPreset(wall.material, wall.thicknessPreset);
						if (!ends || preset == nullptr || preset->halfThicknessMm <= 0 || ends->start == ends->end) {
							continue;
						}
						joined.emplace(id, geometry::WallSegment{ends->start, ends->end, preset->halfThicknessMm});
						joints.insert({ends->start, ends->end});
						ahead.push_back(world.getVertex(wall.v0));
						ahead.push_back(world.getVertex(wall.v1));
					}
				}
			};
			// Two vertices can be one point in this frame, of two structures or by its rounding, so the vertices are read
			// again until none is left at a joint.
			for (bool found = true; found;) {
				found = false;
				for (const Vertex& vertex : world.vertices()) {
					const std::optional<geometry::Vec2i64> at = inFrame(frame, world, vertex);
					if (at && joints.contains(*at) && !followed.contains(vertex.id)) {
						follow(vertex);
						found = true;
					}
				}
			}
			StandingWalls walls{.segments = {}, .ids = {}, .openings = openingGapsBySegment(world, {})};
			for (const auto& [id, wall] : joined) {
				walls.segments.push_back(wall);
				walls.ids.push_back(id);
			}
			return walls;
		}

		// A ring in a frame's millimetres in its metres.
		std::vector<glm::vec2> millimetersToMeters(const geometry::Ring& ring) {
			return toMeters(ring, static_cast<double>(geometry::kMillimetersPerMeter));
		}

		// The same in another frame's metres, each corner through its place: two frames of one building are turned from each
		// other near a pole. `to` must reach it all.
		std::vector<glm::vec2> millimetersToMeters(const geometry::Ring& ring, const world::Frame& from, const world::Frame& to) {
			if (from == to) {
				return millimetersToMeters(ring);
			}
			std::vector<glm::vec2> out;
			out.reserve(ring.size());
			for (const geometry::Vec2i64& point : ring) {
				out.push_back(to.meters(from.point(point)));
			}
			return out;
		}

		// A ring in millimetres, as it is wound, in the lattice's micrometres.
		geometry::Ring latticeOfMillimeters(std::span<const geometry::Vec2i64> ring) {
			const auto	   unitsPerMillimeter = static_cast<std::int64_t>(kUnitsPerMillimeter);
			geometry::Ring out;
			out.reserve(ring.size());
			for (const geometry::Vec2i64& point : ring) {
				out.push_back({point.x * unitsPerMillimeter, point.y * unitsPerMillimeter});
			}
			return out;
		}

		// The box, in metres, of a ring in millimetres that has a point.
		Box boxOfMillimeters(std::span<const geometry::Vec2i64> ring) {
			const auto meters = [](const geometry::Vec2i64& point) {
				const double perMeter = static_cast<double>(geometry::kMillimetersPerMeter);
				return glm::vec2{
					static_cast<float>(static_cast<double>(point.x) / perMeter), static_cast<float>(static_cast<double>(point.y) / perMeter)
				};
			};
			Box box{meters(ring.front()), meters(ring.front())};
			for (const geometry::Vec2i64& point : ring) {
				box.lower = glm::min(box.lower, meters(point));
				box.upper = glm::max(box.upper, meters(point));
			}
			return box;
		}

		// An entry's rings (metres in its own frame) in `frame`'s metres: the entry's own when the frames agree, else
		// moved into `moved`, which keeps its storage from one call to the next.
		const std::vector<std::vector<glm::vec2>>& ringsIn(
			const world::Frame& frame, const ecs::PlacedItemIndex::Entry& entry, const std::vector<std::vector<glm::vec2>>& rings,
			std::vector<std::vector<glm::vec2>>& moved
		) {
			if (frame == entry.frame) {
				return rings;
			}
			moved.resize(rings.size());
			for (std::size_t index = 0; index < rings.size(); ++index) {
				moved[index].clear();
				for (const glm::vec2 vertex : rings[index]) {
					moved[index].push_back(frame.meters(entry.frame.point(vertex)));
				}
			}
			return moved;
		}

		bool anyMeet(const std::vector<std::vector<glm::vec2>>& first, const std::vector<std::vector<glm::vec2>>& second) {
			return std::ranges::any_of(first, [&second](const std::vector<glm::vec2>& ring) {
				return std::ranges::any_of(second, [&ring](const std::vector<glm::vec2>& other) { return ringsMeet(ring, other); });
			});
		}

		// A convex ring's corners, counter-clockwise, and each one's inward normal on the edge it starts.
		constexpr std::size_t kMaxConvexCorners = 8;
		struct ConvexRing {
			std::array<glm::vec2, kMaxConvexCorners> corners;
			std::array<glm::vec2, kMaxConvexCorners> inward;
			std::size_t								 count = 0;

			/// How deep inside every edge `point` is; below 0 outside one.
			[[nodiscard]] float depth(glm::vec2 point) const {
				float least = std::numeric_limits<float>::max();
				for (std::size_t i = 0; i < count; ++i) {
					least = std::min(least, glm::dot(point - corners[i], inward[i]));
				}
				return least;
			}
		};

		// Nothing for a ring that is not plainly convex, or has more corners than kMaxConvexCorners.
		std::optional<ConvexRing> convexRing(const std::vector<glm::vec2>& ring) {
			if (ring.size() < 3 || ring.size() > kMaxConvexCorners) {
				return std::nullopt;
			}
			ConvexRing convex;
			convex.count = ring.size();
			float area = 0.0F;
			for (std::size_t i = 0; i < ring.size(); ++i) {
				const glm::vec2 from = ring[i] - ring[0];
				const glm::vec2 to = ring[(i + 1) % ring.size()] - ring[0];
				area += from.x * to.y - to.x * from.y;
			}
			for (std::size_t i = 0; i < ring.size(); ++i) {
				convex.corners[i] = area > 0.0F ? ring[i] : ring[ring.size() - 1 - i];
			}
			constexpr float kShortestEdge = 1e-3F;
			constexpr float kLeastTurn = 1e-3F; // the sine of it
			int				turnsBack = 0;
			for (std::size_t i = 0; i < convex.count; ++i) {
				const glm::vec2 along = convex.corners[(i + 1) % convex.count] - convex.corners[i];
				const float		length = glm::length(along);
				if (length < kShortestEdge) {
					return std::nullopt;
				}
				convex.inward[i] = glm::vec2{-along.y, along.x} / length;
			}
			for (std::size_t i = 0; i < convex.count; ++i) {
				const glm::vec2 here = convex.inward[i];
				const glm::vec2 next = convex.inward[(i + 1) % convex.count];
				if (here.x * next.y - here.y * next.x < kLeastTurn) {
					return std::nullopt;
				}
				turnsBack += (here.x > 0.0F) != (next.x > 0.0F) ? 1 : 0;
			}
			// More than once round is a star, which crosses itself.
			return turnsBack <= 2 ? std::optional(convex) : std::nullopt;
		}

		// Whether two convex rings meet (ringsMeet), when it is plain without the exact test: an edge of one has the other
		// wholly beyond it, or the middle of what they share is well past the tolerance inside both.
		std::optional<bool> convexRingsMeet(const std::vector<glm::vec2>& first, const std::vector<glm::vec2>& second) {
			constexpr float					kPlainlyApart = 1e-4F;
			constexpr float					kPlainlyInside = 5e-3F;
			const std::optional<ConvexRing> one = convexRing(first);
			const std::optional<ConvexRing> other = one.has_value() ? convexRing(second) : std::nullopt;
			if (!other.has_value()) {
				return std::nullopt;
			}
			const auto beyondAnEdge = [](const ConvexRing& ring, const ConvexRing& past) {
				for (std::size_t edge = 0; edge < ring.count; ++edge) {
					float nearest = std::numeric_limits<float>::lowest();
					for (std::size_t i = 0; i < past.count; ++i) {
						nearest = std::max(nearest, glm::dot(past.corners[i] - ring.corners[edge], ring.inward[edge]));
					}
					if (nearest < -kPlainlyApart) {
						return true;
					}
				}
				return false;
			};
			if (beyondAnEdge(*one, *other) || beyondAnEdge(*other, *one)) {
				return false;
			}
			// What they share: the one cut by each edge of the other.
			std::array<glm::vec2, 2 * kMaxConvexCorners> shared{};
			std::size_t									 count = one->count;
			std::copy_n(one->corners.begin(), count, shared.begin());
			for (std::size_t edge = 0; edge < other->count && count > 0; ++edge) {
				std::array<glm::vec2, 2 * kMaxConvexCorners> kept{};
				std::size_t									 keptCount = 0;
				const auto inside = [&](glm::vec2 point) { return glm::dot(point - other->corners[edge], other->inward[edge]); };
				for (std::size_t i = 0; i < count; ++i) {
					const glm::vec2 here = shared[i];
					const glm::vec2 next = shared[(i + 1) % count];
					const float		hereInside = inside(here);
					const float		nextInside = inside(next);
					if (hereInside >= 0.0F && keptCount < kept.size()) {
						kept[keptCount++] = here;
					}
					if ((hereInside >= 0.0F) != (nextInside >= 0.0F) && keptCount < kept.size()) {
						kept[keptCount++] = here + (next - here) * (hereInside / (hereInside - nextInside));
					}
				}
				shared = kept;
				count = keptCount;
			}
			if (count == 0) {
				return std::nullopt;
			}
			glm::vec2 middle{0.0F, 0.0F};
			for (std::size_t i = 0; i < count; ++i) {
				middle += (shared[i] - shared[0]) / static_cast<float>(count);
			}
			middle += shared[0];
			return std::min(one->depth(middle), other->depth(middle)) > kPlainlyInside ? std::optional(true) : std::nullopt;
		}

		std::vector<const ecs::PlacedItemIndex::Entry*>
		othersNear(const ecs::PlacedItemIndex& items, const world::Frame& frame, const ecs::ItemOutlines& held, ecs::EntityID ignore) {
			std::vector<const ecs::PlacedItemIndex::Entry*> near;
			std::vector<std::vector<glm::vec2>> rings = held.reserved.empty() ? held.collider : held.reserved;
			rings.insert(rings.end(), held.flat.begin(), held.flat.end());
			const std::optional<Box> box = boxOfAll(rings);
			if (!box.has_value()) {
				return near;
			}
			items.query(frame, box->lower, box->upper, near);
			if (ignore != ecs::kInvalidEntity) {
				std::erase_if(near, [ignore](const ecs::PlacedItemIndex::Entry* entry) { return entry->entity == ignore; });
			}
			return near;
		}

		bool wallsMeet(const std::vector<std::vector<glm::vec2>>& wallRings, const std::vector<std::vector<glm::vec2>>& rings) {
			const std::optional<Box> box = boxOfAll(rings);
			return box.has_value() && std::ranges::any_of(wallRings, [&](const std::vector<glm::vec2>& wall) {
					   return !wall.empty() && boxOf(wall).meets(*box) && anyMeet({wall}, rings);
				   });
		}

	} // namespace

	std::string_view placementRefusalLabel(PlacementRefusal refusal) {
		switch (refusal) {
			case PlacementRefusal::OverlapsItem:
				return "Overlaps an item";
			case PlacementRefusal::WallInTheWay:
				return "A wall is in the way";
			case PlacementRefusal::TooTallIndoors:
				return "Too tall for indoors";
			case PlacementRefusal::BeingRemoved:
				return "Being removed";
			case PlacementRefusal::OnField:
				return "Overlaps a field";
			case PlacementRefusal::NotBuildableGround:
				return "Not buildable ground";
			case PlacementRefusal::Unexplored:
				return "Unexplored";
			case PlacementRefusal::TooClose:
				return "Too close";
			case PlacementRefusal::NoRoomToUse:
				return "No room to use it";
			case PlacementRefusal::UseAreaUnexplored:
				return "Use area unexplored";
			case PlacementRefusal::BlocksAnotherItem:
				return "Blocks another item";
			case PlacementRefusal::TooCloseToPole:
				return "The ground is unbuildable";
			case PlacementRefusal::NotPlaceable:
				return "Not a placeable item";
		}
		return {};
	}

	bool ringsMeet(const std::vector<glm::vec2>& first, const std::vector<glm::vec2>& second) {
		if (first.empty() || second.empty() || !boxOf(first).meets(boxOf(second))) {
			return false;
		}
		if (const std::optional<bool> plain = convexRingsMeet(first, second)) {
			return *plain;
		}
		const std::optional<geometry::Ring> firstLattice = toLattice(first);
		const std::optional<geometry::Ring> secondLattice = toLattice(second);
		if (!firstLattice.has_value() || !secondLattice.has_value()) {
			return true;
		}
		// Each taken in by half the tolerance, so the answer is the same whichever shape is first.
		const double half = static_cast<double>(kFlushToleranceMm) * 0.5;
		return geometry::ringsInteriorOverlap(takenInLattice(*firstLattice, half), takenInLattice(*secondLattice, half));
	}

	bool ringMeetsRegion(
		const std::vector<glm::vec2>&			   ring,
		const std::vector<glm::vec2>&			   outer,
		const std::vector<std::vector<glm::vec2>>& holes
	) {
		if (!ringsMeet(ring, outer)) {
			return false;
		}
		if (holes.empty()) {
			return true;
		}
		const std::optional<geometry::Ring> ringLattice = toLattice(ring);
		const std::optional<geometry::Ring> outerLattice = toLattice(outer);
		if (!ringLattice.has_value() || !outerLattice.has_value()) {
			return true;
		}
		const double			half = static_cast<double>(kFlushToleranceMm) * 0.5;
		geometry::RegionPolygon region{.outer = takenInLattice(*outerLattice, half), .holes = {}};
		for (const std::vector<glm::vec2>& hole : holes) {
			if (std::optional<geometry::Ring> holeLattice = toLattice(hole)) {
				std::ranges::reverse(*holeLattice);
				region.holes.push_back(takenInLattice(*holeLattice, half));
			}
		}
		return geometry::ringsInteriorOverlap(takenInLattice(*ringLattice, half), region);
	}

	std::vector<glm::vec2> takenIn(const std::vector<glm::vec2>& ring) {
		const std::optional<geometry::Ring> lattice = toLattice(ring);
		return lattice.has_value() ? toMeters(takenInLattice(*lattice, static_cast<double>(kFlushToleranceMm)), kUnitsPerMeter) : ring;
	}

	std::vector<std::vector<glm::vec2>> wallOutlines(const ConstructionWorld& world, const world::Frame& frame, WallsOf which) {
		std::vector<std::vector<glm::vec2>> outlines;
		for (const StructureGroup& structure : world.structures()) {
			appendWallOutlines(world, structure, frame, which, outlines);
		}
		return outlines;
	}

	void appendWallOutlines(
		const ConstructionWorld& world, const StructureGroup& structure, const world::Frame& frame, WallsOf which,
		std::vector<std::vector<glm::vec2>>& outlines
	) {
		if (!frame.reaches(structure.frame.origin())) {
			return;
		}
		const StandingWalls walls = wallSegmentsOf(world, structure, which);
		for (const std::vector<std::size_t>& graph : geometry::connectedWallGraphs(walls.segments)) {
			const geometry::WallBands bands = walls.bandsOf(graph);
			for (const std::vector<geometry::Ring>* rings : {&bands.bands, &bands.junctions}) {
				for (const geometry::Ring& ring : *rings) {
					if (!ring.empty()) {
						outlines.push_back(millimetersToMeters(ring, structure.frame, frame));
					}
				}
			}
		}
		for (const SeamClosure& closure : seamClosures(world, structure, which == WallsOf::Built ? SeamWalls::Built : SeamWalls::Every)) {
			outlines.push_back(millimetersToMeters(closure.fill, structure.frame, frame));
		}
	}

	std::vector<std::vector<glm::vec2>> drawnWallOutline(
		const ConstructionWorld& world, const world::Frame& frame, const geometry::Ring& chain, std::int64_t halfThicknessMm
	) {
		if (chain.size() < 2 || halfThicknessMm <= 0 || chain[chain.size() - 2] == chain.back()) {
			return {};
		}
		StandingWalls walls = wallsJoinedTo(world, frame, chain);
		for (std::size_t index = 0; index + 1 < chain.size(); ++index) {
			const geometry::Vec2i64 from = chain[index];
			const geometry::Vec2i64 to = chain[index + 1];
			if (from != to) {
				walls.segments.push_back({from, to, halfThicknessMm});
				walls.ids.push_back(kInvalidSegment);
			}
		}
		const std::size_t					drawn = walls.segments.size() - 1;
		const geometry::WallBands			bands = wallBandsClearOfOpenings(walls.segments, walls.ids, walls.openings);
		std::vector<std::vector<glm::vec2>> outline;
		if (!bands.bands[drawn].empty()) {
			outline.push_back(millimetersToMeters(bands.bands[drawn]));
		}
		for (std::size_t junction = 0; junction < bands.junctions.size(); ++junction) {
			if (std::ranges::find(bands.junctionSegments[junction], drawn) != bands.junctionSegments[junction].end()) {
				outline.push_back(millimetersToMeters(bands.junctions[junction]));
			}
		}
		return outline;
	}
	std::optional<PlacementRefusal> bodyRefusal(
		const ecs::PlacedItemIndex& items, const world::Frame& frame, const std::vector<std::vector<glm::vec2>>& wallRings,
		const ecs::ItemOutlines& held, ecs::EntityID ignore
	) {
		std::vector<std::vector<glm::vec2>> movedCollider;
		std::vector<std::vector<glm::vec2>> movedFlat;
		for (const ecs::PlacedItemIndex::Entry* other : othersNear(items, frame, held, ignore)) {
			const std::vector<std::vector<glm::vec2>>& collider = ringsIn(frame, *other, other->world.collider, movedCollider);
			const std::vector<std::vector<glm::vec2>>& flat = ringsIn(frame, *other, other->world.flat, movedFlat);
			if (anyMeet(held.collider, collider) || anyMeet(held.flat, flat) || anyMeet(held.flat, collider) || anyMeet(held.collider, flat)) {
				return PlacementRefusal::OverlapsItem;
			}
		}
		if (wallsMeet(wallRings, held.collider) || wallsMeet(wallRings, held.flat)) {
			return PlacementRefusal::WallInTheWay;
		}
		return std::nullopt;
	}

	bool isOverWallHeight(float itemHeightMeters, std::int64_t wallHeightMm) {
		return geometry::roundHalfUp(static_cast<double>(itemHeightMeters) * static_cast<double>(geometry::kMillimetersPerMeter)) > wallHeightMm;
	}

	std::optional<PlacementRefusal> indoorHeightRefusal(
		const ecs::ItemOutlines&  held,
		const world::Frame&		  frame,
		float					  itemHeightMeters,
		std::span<const RoomFace> rooms,
		std::int64_t			  wallHeightMm
	) {
		if (!isOverWallHeight(itemHeightMeters, wallHeightMm) || rooms.empty()) {
			return std::nullopt;
		}
		// Every footprint the item covers, taken in by the tolerance so one flush against a wall's face stands outside the
		// room behind it; nothing for a degenerate one, which stands in every room its box meets.
		struct Footprint {
			Box							  box;
			std::optional<geometry::Ring> lattice;
		};
		std::vector<Footprint> footprints;
		for (const std::vector<std::vector<glm::vec2>>* rings : {&held.collider, &held.flat}) {
			for (const std::vector<glm::vec2>& ring : *rings) {
				if (ring.empty()) {
					continue;
				}
				std::optional<geometry::Ring> lattice = toLattice(ring);
				if (lattice.has_value()) {
					lattice = takenInLattice(*lattice, static_cast<double>(kFlushToleranceMm));
				}
				footprints.push_back({.box = boxOf(ring), .lattice = std::move(lattice)});
			}
		}
		for (const RoomFace& room : rooms) {
			if (room.ring.size() < 3) {
				continue;
			}
			// The room is read in the item's frame, as the footprints are.
			const std::optional<geometry::Ring> ring = movedToFrame(room.frame, frame, room.ring);
			if (!ring.has_value()) {
				continue;
			}
			const Box roomBox = boxOfMillimeters(*ring);
			// The room's fill, built for the first footprint near it: its ring with its holes wound against it.
			std::vector<geometry::Ring> fill;
			for (const Footprint& footprint : footprints) {
				if (!footprint.box.meets(roomBox)) {
					continue;
				}
				if (!footprint.lattice.has_value()) {
					return PlacementRefusal::TooTallIndoors;
				}
				if (fill.empty()) {
					fill.push_back(latticeOfMillimeters(*ring));
					for (const geometry::Ring& hole : room.holes) {
						if (const std::optional<geometry::Ring> moved = movedToFrame(room.frame, frame, hole)) {
							fill.push_back(latticeOfMillimeters(*moved));
						}
					}
				}
				if (!geometry::regionOfFills({{*footprint.lattice}, fill}, {}).empty()) {
					return PlacementRefusal::TooTallIndoors;
				}
			}
		}
		return std::nullopt;
	}

	std::optional<PlacementRefusal> clearanceRefusal(
		const ecs::PlacedItemIndex& items, const world::Frame& frame, const std::vector<std::vector<glm::vec2>>& wallRings,
		const ecs::ItemOutlines& held, ecs::EntityID ignore
	) {
		std::vector<std::vector<glm::vec2>> movedCollider;
		std::vector<std::vector<glm::vec2>> movedReserved;
		for (const ecs::PlacedItemIndex::Entry* other : othersNear(items, frame, held, ignore)) {
			if (anyMeet(ringsIn(frame, *other, other->world.collider, movedCollider), held.reserved) ||
				anyMeet(held.collider, ringsIn(frame, *other, other->world.reserved, movedReserved))) {
				return PlacementRefusal::TooClose;
			}
		}
		if (wallsMeet(wallRings, held.reserved)) {
			return PlacementRefusal::TooClose;
		}
		return std::nullopt;
	}

	bool wallMeetsItems(const ecs::PlacedItemIndex& items, const world::Frame& frame, const std::vector<std::vector<glm::vec2>>& wall) {
		const std::optional<Box> box = boxOfAll(wall);
		if (!box.has_value()) {
			return false;
		}
		std::vector<const ecs::PlacedItemIndex::Entry*> near;
		items.query(frame, box->lower, box->upper, near);
		std::vector<std::vector<glm::vec2>> moved;
		return std::ranges::any_of(near, [&](const ecs::PlacedItemIndex::Entry* entry) {
			return anyMeet(wall, ringsIn(frame, *entry, entry->world.reserved, moved)) ||
				   anyMeet(wall, ringsIn(frame, *entry, entry->world.flat, moved));
		});
	}

	bool itemMeetsArea(const ecs::PlacedItemIndex& items, const world::Frame& frame, const std::vector<glm::vec2>& area) {
		if (area.empty()) {
			return false;
		}
		const Box										box = boxOf(area);
		std::vector<const ecs::PlacedItemIndex::Entry*> near;
		items.query(frame, box.lower, box.upper, near);
		const std::vector<std::vector<glm::vec2>> areaRings{area};
		std::vector<std::vector<glm::vec2>>		  moved;
		return std::ranges::any_of(near, [&](const ecs::PlacedItemIndex::Entry* entry) {
			return anyMeet(areaRings, ringsIn(frame, *entry, entry->world.collider, moved)) ||
				   anyMeet(areaRings, ringsIn(frame, *entry, entry->world.flat, moved));
		});
	}

	bool bodyMeetsRemoval(const ConstructionWorld& world, const world::Frame& frame, const ecs::ItemOutlines& held) {
		for (const FloorRemoval& removal : world.removals()) {
			if (!std::ranges::all_of(removal.piece, [&frame](const world::WorldPoint& point) { return frame.reaches(point); })) {
				continue;
			}
			const auto metersOf = [&frame](const world::PointRing& ring) {
				std::vector<glm::vec2> meters;
				meters.reserve(ring.size());
				for (const world::WorldPoint& point : ring) {
					meters.push_back(frame.meters(point));
				}
				return meters;
			};
			const std::vector<glm::vec2>		piece = metersOf(removal.piece);
			std::vector<std::vector<glm::vec2>> holes;
			holes.reserve(removal.pieceHoles.size());
			for (const world::PointRing& hole : removal.pieceHoles) {
				holes.push_back(metersOf(hole));
			}
			const auto meetsPiece = [&](const std::vector<glm::vec2>& ring) {
				return ringMeetsRegion(ring, piece, holes);
			};
			if (std::ranges::any_of(held.collider, meetsPiece) || std::ranges::any_of(held.flat, meetsPiece)) {
				return true;
			}
		}
		return false;
	}

	const DrawnArea* fieldUnder(const DrawnAreas& areas, const world::Frame& frame, const ecs::ItemOutlines& held) {
		for (const std::vector<std::vector<glm::vec2>>* rings : {&held.collider, &held.flat}) {
			for (const std::vector<glm::vec2>& ring : *rings) {
				geometry::Ring outline;
				outline.reserve(ring.size());
				for (const glm::vec2 point : ring) {
					outline.push_back(geometry::quantize(point));
				}
				geometry::ensureCounterClockwise(outline);
				if (const DrawnArea* field = areas.conflictWith(frame, outline, AreaKind::Foundation)) {
					return field;
				}
			}
		}
		return nullptr;
	}
} // namespace construction
