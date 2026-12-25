#include "SeenFeather.h"

#include <core/Int128.h>
#include <predicates/Predicates.h>

#include <cedar/primitives/Primitives.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

namespace worldview {

	using geometry::Vec2i64;
	using geometry::globe::SpaceBox;

	namespace {

		// How far off a piece's middle its outer side is read.
		constexpr double kProbeMm = 2.0;
		// The side of a cell of the cut's lookup grid.
		constexpr std::int64_t kCutGridMm = 4000;
		// A cell not drawn for this many frames is let go; it is built again when it comes back into view.
		constexpr std::uint64_t kCellKeptFrames = 240;
		constexpr double		kFanStep = kFeatherFanStepDegrees * std::numbers::pi / 180.0;

		glm::dvec2 toDouble(const Vec2i64& point) {
			return {static_cast<double>(point.x), static_cast<double>(point.y)};
		}

		Vec2i64 rounded(glm::dvec2 point) {
			return {std::llround(point.x), std::llround(point.y)};
		}

		std::int64_t cellOf(std::int64_t millimetres, std::int64_t size) {
			const std::int64_t cell = millimetres / size;
			return millimetres % size < 0 ? cell - 1 : cell;
		}

		// The seen ground and its feather are drawn from frames of their own, and a pending shape can lie on the record's
		// edge, so edges that are one on the ground can be a millimetre or two apart here. The feather's pieces go this
		// far past their edges so that no pixel shows undarkened between them.
		constexpr double kOverlapMm = 10.0;

		void upload(std::span<const ValueTriangle> pieces, std::vector<cedar::InstancedMeshHandle>& meshes) {
			meshes.clear();
			for (const cedar::TessellatedMesh& mesh : valueMeshes(pieces)) {
				meshes.push_back(cedar::Primitives::uploadInstancedMesh(mesh, 1));
			}
		}

		bool boxesMeet(const Vec2i64& firstLow, const Vec2i64& firstHigh, const Vec2i64& secondLow, const Vec2i64& secondHigh) {
			return firstLow.x <= secondHigh.x && secondLow.x <= firstHigh.x && firstLow.y <= secondHigh.y && secondLow.y <= firstHigh.y;
		}

		void boxOf(const std::vector<Vec2i64>& ring, Vec2i64& low, Vec2i64& high) {
			low = ring.front();
			high = ring.front();
			for (const Vec2i64& point : ring) {
				low = {std::min(low.x, point.x), std::min(low.y, point.y)};
				high = {std::max(high.x, point.x), std::max(high.y, point.y)};
			}
		}

		// Its doubled area taken about its first corner, exactly.
		bool counterClockwise(const std::vector<Vec2i64>& ring) {
			geometry::Int128 doubled{0};
			for (std::size_t k = 1; k + 1 < ring.size(); ++k) {
				doubled = doubled + geometry::cross(ring[k] - ring.front(), ring[k + 1] - ring.front());
			}
			return doubled.sign() >= 0;
		}

		bool convexRing(const std::vector<Vec2i64>& ring) {
			for (std::size_t k = 0; k < ring.size(); ++k) {
				const Vec2i64& previous = ring[(k + ring.size() - 1) % ring.size()];
				const Vec2i64& next = ring[(k + 1) % ring.size()];
				if (geometry::cross(ring[k] - previous, next - ring[k]).sign() < 0) {
					return false;
				}
			}
			return true;
		}

		// A segment of the cut: its ends, whose it is (-1 the record's), and where along it it is split.
		struct Segment {
			Vec2i64				 start;
			Vec2i64				 end;
			int					 owner = -1;
			std::vector<double>	 splits;
			std::vector<Vec2i64> splitPoints;
		};

		// Whether `point` lies strictly inside the segment from `from` to `to`, on its line between its ends.
		bool strictlyWithin(const Vec2i64& point, const Vec2i64& from, const Vec2i64& to) {
			if (point == from || point == to || geometry::cross(to - from, point - from).sign() != 0) {
				return false;
			}
			const geometry::Int128 along = geometry::dot(point - from, to - from);
			return along.sign() > 0 && along < geometry::dot(to - from, to - from);
		}

		double alongOf(const Vec2i64& point, const Segment& segment) {
			const glm::dvec2 along = toDouble(segment.end - segment.start);
			return glm::dot(toDouble(point - segment.start), along) / glm::dot(along, along);
		}

		void split(Segment& segment, const Vec2i64& point) {
			if (point == segment.start || point == segment.end) {
				return;
			}
			segment.splits.push_back(alongOf(point, segment));
			segment.splitPoints.push_back(point);
		}

		void meet(Segment& first, Segment& second) {
			const int startSide = geometry::cross(first.end - first.start, second.start - first.start).sign();
			const int endSide = geometry::cross(first.end - first.start, second.end - first.start).sign();
			const int otherStart = geometry::cross(second.end - second.start, first.start - second.start).sign();
			const int otherEnd = geometry::cross(second.end - second.start, first.end - second.start).sign();
			if (startSide * endSide < 0 && otherStart * otherEnd < 0) {
				const glm::dvec2 along = toDouble(first.end - first.start);
				const glm::dvec2 otherAlong = toDouble(second.end - second.start);
				const glm::dvec2 offset = toDouble(second.start - first.start);
				const double	 share =
					(offset.x * otherAlong.y - offset.y * otherAlong.x) / (along.x * otherAlong.y - along.y * otherAlong.x);
				const Vec2i64 crossing = first.start + rounded(share * along);
				split(first, crossing);
				split(second, crossing);
				return;
			}
			for (const Vec2i64& end : {second.start, second.end}) {
				if (strictlyWithin(end, first.start, first.end)) {
					split(first, end);
				}
			}
			for (const Vec2i64& end : {first.start, first.end}) {
				if (strictlyWithin(end, second.start, second.end)) {
					split(second, end);
				}
			}
		}

		// The point just off the middle of the piece on its right, its outer side.
		Vec2i64 outerProbe(const Vec2i64& start, const Vec2i64& end) {
			const glm::dvec2 along = toDouble(end - start);
			const double	 length = glm::length(along);
			return start + rounded(along / 2.0 + glm::dvec2{along.y, -along.x} / length * kProbeMm);
		}

		// The box round what changed between a shape's last cut and now, the corners either has that the
		// other lacks and the sides at them, grown by twice the feather: the pending mask covers each shape grown by the feather, so a
		// record edge that far ahead of a moving side now lies inside it and must be cut with it.
		void appendChangedBox(
			const std::vector<Vec2i64>&			before,
			const std::vector<Vec2i64>&			after,
			std::int64_t						featherMm,
			std::vector<CutBox>& out
		) {
			const std::int64_t margin = 2 * featherMm;
			bool			   any = false;
			Vec2i64			   low{0, 0};
			Vec2i64			   high{0, 0};
			const auto		   take = [&](const Vec2i64& point) {
				low = any ? Vec2i64{std::min(low.x, point.x), std::min(low.y, point.y)} : point;
				high = any ? Vec2i64{std::max(high.x, point.x), std::max(high.y, point.y)} : point;
				any = true;
			};
			for (const auto& [ring, other] : {std::pair{&before, &after}, std::pair{&after, &before}}) {
				for (std::size_t corner = 0; corner < ring->size(); ++corner) {
					if (std::ranges::find(*other, (*ring)[corner]) == other->end()) {
						take((*ring)[corner]);
						take((*ring)[(corner + 1) % ring->size()]);
						take((*ring)[(corner + ring->size() - 1) % ring->size()]);
					}
				}
			}
			if (any) {
				out.push_back({low - Vec2i64{margin, margin}, high + Vec2i64{margin, margin}});
			}
		}

	} // namespace

	void cutSeenBoundary(
		std::span<const std::vector<Vec2i64>* const> shapes,
		std::span<const DirectedEdge>				 recordEdges,
		const std::function<bool(const Vec2i64&)>&	 inRecord,
		std::span<const CutBox>		 region,
		std::vector<DirectedEdge>&					 out,
		SeenCutCounts&								 counts
	) {
		const auto inRegion = [&region](const Vec2i64& from, const Vec2i64& to) {
			if (region.empty()) {
				return true;
			}
			const Vec2i64 low{std::min(from.x, to.x), std::min(from.y, to.y)};
			const Vec2i64 high{std::max(from.x, to.x), std::max(from.y, to.y)};
			return std::ranges::any_of(region, [&](const CutBox& box) { return boxesMeet(low, high, box.low, box.high); });
		};
		std::vector<std::vector<Vec2i64>> rings;
		std::vector<Vec2i64>			  lows;
		std::vector<Vec2i64>			  highs;
		rings.reserve(shapes.size());
		std::vector<Segment> segments;
		for (const DirectedEdge& edge : recordEdges) {
			if (edge.first != edge.second) {
				segments.push_back({.start = edge.first, .end = edge.second, .owner = -1});
			}
		}
		counts.recordEdges += segments.size();
		for (const std::vector<Vec2i64>* shape : shapes) {
			if (shape->size() < 3) {
				continue;
			}
			std::vector<Vec2i64> ring = *shape;
			if (!counterClockwise(ring)) {
				std::ranges::reverse(ring);
			}
			const int owner = static_cast<int>(rings.size());
			for (std::size_t k = 0; k < ring.size(); ++k) {
				const Vec2i64& to = ring[(k + 1) % ring.size()];
				if (ring[k] != to) {
					segments.push_back({.start = ring[k], .end = to, .owner = owner});
					++counts.shapeSides;
				}
			}
			Vec2i64 low;
			Vec2i64 high;
			boxOf(ring, low, high);
			lows.push_back(low);
			highs.push_back(high);
			rings.push_back(std::move(ring));
		}
		counts.shapes += rings.size();
		if (rings.empty()) {
			return;
		}

		// With a region, only the segments that can split a piece meeting it are cut: those meeting it, and
		// those meeting the box round them, where their crossings lie.
		std::vector<bool> wanted(segments.size(), region.empty());
		if (!region.empty()) {
			bool	any = false;
			Vec2i64 around{0, 0};
			Vec2i64 aroundHigh{0, 0};
			for (const Segment& segment : segments) {
				if (inRegion(segment.start, segment.end)) {
					const Vec2i64 low{std::min(segment.start.x, segment.end.x), std::min(segment.start.y, segment.end.y)};
					const Vec2i64 high{std::max(segment.start.x, segment.end.x), std::max(segment.start.y, segment.end.y)};
					around = any ? Vec2i64{std::min(around.x, low.x), std::min(around.y, low.y)} : low;
					aroundHigh = any ? Vec2i64{std::max(aroundHigh.x, high.x), std::max(aroundHigh.y, high.y)} : high;
					any = true;
				}
			}
			for (std::size_t index = 0; any && index < segments.size(); ++index) {
				const Segment& segment = segments[index];
				const Vec2i64  low{std::min(segment.start.x, segment.end.x), std::min(segment.start.y, segment.end.y)};
				const Vec2i64  high{std::max(segment.start.x, segment.end.x), std::max(segment.start.y, segment.end.y)};
				wanted[index] = boxesMeet(low, high, around, aroundHigh);
			}
		}

		// Every pair of segments of different owners that can meet, found through a grid of their boxes.
		std::unordered_map<std::uint64_t, std::vector<std::size_t>> grid;
		const auto													keyOf = [](std::int64_t x, std::int64_t y) {
			 return (static_cast<std::uint64_t>(x) << 32U) ^ (static_cast<std::uint64_t>(y) & 0xFFFFFFFFULL);
		};
		for (std::size_t index = 0; index < segments.size(); ++index) {
			if (!wanted[index]) {
				continue;
			}
			const Segment& segment = segments[index];
			for (std::int64_t y = cellOf(std::min(segment.start.y, segment.end.y), kCutGridMm);
				 y <= cellOf(std::max(segment.start.y, segment.end.y), kCutGridMm);
				 ++y) {
				for (std::int64_t x = cellOf(std::min(segment.start.x, segment.end.x), kCutGridMm);
					 x <= cellOf(std::max(segment.start.x, segment.end.x), kCutGridMm);
					 ++x) {
					grid[keyOf(x, y)].push_back(index);
				}
			}
		}
		std::vector<std::pair<std::size_t, std::size_t>> pairs;
		for (const auto& [cell, members] : grid) {
			for (std::size_t first = 0; first < members.size(); ++first) {
				for (std::size_t second = first + 1; second < members.size(); ++second) {
					const std::size_t one = std::min(members[first], members[second]);
					const std::size_t two = std::max(members[first], members[second]);
					if (segments[one].owner != segments[two].owner) {
						pairs.emplace_back(one, two);
					}
				}
			}
		}
		std::ranges::sort(pairs);
		pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
		for (const auto& [one, two] : pairs) {
			meet(segments[one], segments[two]);
		}

		// Whether a point lies in a shape other than `except`, a side counting as in: by the sides a ray
		// from it toward +x crosses, read from rows of kCutGridMm, so a probe reads the sides of its row
		// and not every side of every shape in the cluster.
		std::unordered_map<std::int64_t, std::vector<std::size_t>> rows;
		for (std::size_t index = 0; index < segments.size(); ++index) {
			const Segment& segment = segments[index];
			if (segment.owner < 0) {
				continue;
			}
			for (std::int64_t row = cellOf(std::min(segment.start.y, segment.end.y), kCutGridMm);
				 row <= cellOf(std::max(segment.start.y, segment.end.y), kCutGridMm);
				 ++row) {
				rows[row].push_back(index);
			}
		}
		std::vector<std::uint8_t> parity(rings.size(), 0);
		const auto				  insideShape = [&](const Vec2i64& point, int except) {
			   const auto found = rows.find(cellOf(point.y, kCutGridMm));
			   if (found == rows.end()) {
				   return false;
			   }
			   std::ranges::fill(parity, std::uint8_t{0});
			   for (const std::size_t index : found->second) {
				   const Segment& segment = segments[index];
				   if (segment.owner == except) {
					   continue;
				   }
				   const int side = geometry::cross(segment.end - segment.start, point - segment.start).sign();
				   if (side == 0 && (point == segment.start || point == segment.end || strictlyWithin(point, segment.start, segment.end))) {
					   return true;
				   }
				   const bool upward = segment.start.y <= point.y && segment.end.y > point.y;
				   const bool downward = segment.end.y <= point.y && segment.start.y > point.y;
				   if ((upward && side > 0) || (downward && side < 0)) {
					   parity[static_cast<std::size_t>(segment.owner)] ^= 1U;
				   }
			   }
			   return std::ranges::any_of(parity, [](std::uint8_t odd) { return odd != 0U; });
		};
		for (std::size_t index = 0; index < segments.size(); ++index) {
			if (!wanted[index]) {
				continue;
			}
			Segment&				 segment = segments[index];
			std::vector<std::size_t> order(segment.splits.size());
			std::iota(order.begin(), order.end(), std::size_t{0});
			std::ranges::sort(order, [&segment](std::size_t first, std::size_t second) {
				return segment.splits[first] < segment.splits[second];
			});
			Vec2i64 from = segment.start;
			for (std::size_t piece = 0; piece <= order.size(); ++piece) {
				const Vec2i64 to = piece < order.size() ? segment.splitPoints[order[piece]] : segment.end;
				if (to == from || !inRegion(from, to)) {
					from = to;
					continue;
				}
				const Vec2i64 probe = outerProbe(from, to);
				const bool	  kept = segment.owner < 0 ? !insideShape(probe, -1) : !inRecord(probe) && !insideShape(probe, segment.owner);
				if (kept) {
					out.emplace_back(from, to);
					++counts.kept;
				}
				from = to;
			}
		}
	}

	void appendGrownByFeather(const std::vector<Vec2i64>& shape, double featherMm, std::vector<std::vector<glm::dvec2>>& out) {
		if (shape.size() < 3) {
			return;
		}
		std::vector<Vec2i64> ring = shape;
		if (!counterClockwise(ring)) {
			std::ranges::reverse(ring);
		}
		const std::size_t count = ring.size();
		const auto		  outward = [&](std::size_t side) {
			   const glm::dvec2 along = toDouble(ring[(side + 1) % count]) - toDouble(ring[side]);
			   const double		length = glm::length(along);
			   return length > 0.0 ? glm::dvec2{along.y, -along.x} / length : glm::dvec2{0.0};
		};
		// The arc round corner k from the side before it's outward normal to the side after's.
		const auto appendArc = [&](std::size_t corner, std::vector<glm::dvec2>& into) {
			const glm::dvec2 from = outward((corner + count - 1) % count);
			const glm::dvec2 to = outward(corner);
			const double	 sweep = std::atan2(from.x * to.y - from.y * to.x, glm::dot(from, to));
			const auto		 steps = std::max(1, static_cast<int>(std::ceil(std::abs(sweep) / kFanStep)));
			for (int step = 0; step <= steps; ++step) {
				const double	 angle = sweep * static_cast<double>(step) / static_cast<double>(steps);
				const glm::dvec2 turn{
					from.x * std::cos(angle) - from.y * std::sin(angle), from.x * std::sin(angle) + from.y * std::cos(angle)
				};
				into.push_back(toDouble(ring[corner]) + featherMm * turn);
			}
		};
		if (convexRing(ring)) {
			std::vector<glm::dvec2> grownRing;
			for (std::size_t corner = 0; corner < count; ++corner) {
				appendArc(corner, grownRing);
			}
			out.push_back(std::move(grownRing));
			return;
		}
		std::vector<glm::dvec2> outline;
		for (const Vec2i64& point : ring) {
			outline.push_back(toDouble(point));
		}
		out.push_back(std::move(outline));
		for (std::size_t side = 0; side < count; ++side) {
			const glm::dvec2 from = toDouble(ring[side]);
			const glm::dvec2 to = toDouble(ring[(side + 1) % count]);
			const glm::dvec2 offset = featherMm * outward(side);
			out.push_back({from, to, to + offset, from + offset});
			const Vec2i64& previous = ring[(side + count - 1) % count];
			if (geometry::cross(ring[side] - previous, ring[(side + 1) % count] - ring[side]).sign() > 0) {
				std::vector<glm::dvec2> fan{from};
				appendArc(side, fan);
				out.push_back(std::move(fan));
			}
		}
	}

	void SeenFeather::buildCell(const geometry::globe::SeenCells& cellsOfRecord, const geometry::globe::SeenCell& name, Cell& cell) {
		cell.frame = world::Frame::at(cellsOfRecord.frame(name).origin());
		edges.clear();
		// What darkens the cell's ground is within a feather of it, and the cells beside it draw the same there.
		cellsOfRecord.appendEdges(name, feather, edges);
		cell.edges = edges.size();
		cell.pieces.clear();
		appendFeather(edges, static_cast<double>(feather), kOverlapMm, cell.pieces);
		cell.reachMm = 0.0;
		for (const ValueTriangle& piece : cell.pieces) {
			for (const glm::dvec2 point : piece.points) {
				cell.reachMm = std::max(cell.reachMm, glm::length(point));
			}
		}
		upload(cell.pieces, cell.meshes);
		cell.built = true;
		cell.stale = false;
	}

	void SeenFeather::updateCells(
		const vision::globe::SeenArea& seen, const SpaceBox& near, const geometry::globe::Place& middle, bool changed
	) {
		const geometry::globe::SeenCells cellsOfRecord(seen.globe(), seen.record());
		if (foundEpoch != seen.epoch() || !foundNear.has_value() || foundNear->low != near.low || foundNear->high != near.high) {
			cellsNear = cellsOfRecord.near(near);
			foundNear = near;
			foundEpoch = seen.epoch();
		}
		frameCounts.cellsVisited = cellsNear.size();
		drawnCells.clear();
		dueCells.clear();
		for (const geometry::globe::SeenCell& name : cellsNear) {
			Cell& cell = cells[name];
			cell.frameNumber = frameNumber;
			if (!cell.built || cell.stale) {
				dueCells.emplace_back(name, &cell);
			}
		}
		// Cells with nothing yet first, nearest the view's centre first; stale cells, which draw as they
		// were, wait behind them.
		if (dueCells.size() > kSeenFeatherCellBuildsPerFrame) {
			const glm::dvec3 centre(geometry::globe::directionOf(middle));
			const auto		 rank = [&](const std::pair<geometry::globe::SeenCell, Cell*>& due) {
				  const glm::dvec3 way(geometry::globe::directionOf(cellsOfRecord.frame(due.first).origin()));
				  return std::pair{due.second->built, -glm::dot(glm::normalize(way), glm::normalize(centre))};
			};
			std::ranges::stable_sort(dueCells, {}, rank);
		}
		std::size_t rebuiltEdges = 0;
		for (const auto& [name, cell] : dueCells) {
			if (frameCounts.cellsRebuilt == kSeenFeatherCellBuildsPerFrame) {
				frameCounts.cellsWaiting = dueCells.size() - frameCounts.cellsRebuilt;
				break;
			}
			buildCell(cellsOfRecord, name, *cell);
			++frameCounts.cellsRebuilt;
			rebuiltEdges += cell->edges;
		}
		frameCounts.cellEdgesRead = rebuiltEdges;
		if (frameCounts.cellsRebuilt > 0 && changed) {
			frameCounts.epochCellsLast = frameCounts.cellsRebuilt;
			frameCounts.epochEdgesLast = rebuiltEdges;
		}
		for (auto it = cells.begin(); it != cells.end();) {
			if (frameNumber - it->second.frameNumber > kCellKeptFrames) {
				it = cells.erase(it);
				continue;
			}
			if (it->second.frameNumber == frameNumber && !it->second.meshes.empty()) {
				drawnCells.push_back(&it->second);
			}
			++it;
		}
		frameCounts.cellsDrawn = drawnCells.size();
	}

	// `shapes` are its shapes this frame. Its cut is redone where they changed since the last (7.2).
	void SeenFeather::updateCluster(const vision::globe::SeenArea& seen, Cluster& cluster) {
		const world::Frame first = world::Frame::at(shapes.front()->frame.origin());
		const bool		   whole = !cluster.built || cluster.cut.size() != shapes.size() || cluster.frame != first;
		if (whole) {
			cluster.frame = first;
			cluster.cut.clear();
			cluster.cut.resize(shapes.size());
		}
		const Vec2i64 twice{2 * feather, 2 * feather};
		region.clear();
		bool any = whole;
		for (std::size_t index = 0; index < shapes.size(); ++index) {
			const SeenShape& now = *shapes[index];
			Cluster::Shape&	 was = cluster.cut[index];
			if (!whole && was.given == now.frame.origin() && was.outline == now.outline) {
				continue;
			}
			geometry::Ring moved = now.frame.origin() == cluster.frame.globe().origin()
									   ? now.outline
									   : geometry::globe::carried(now.frame, cluster.frame.globe(), now.outline);
			if (!whole) {
				appendChangedBox(was.inCluster, moved, feather, region);
			}
			any = true;
			was.given = now.frame.origin();
			was.outline = now.outline;
			was.inCluster = std::move(moved);
			boxOf(was.inCluster, was.box.low, was.box.high);
			was.box = {was.box.low - twice, was.box.high + twice};
		}
		cluster.box = shapes.front()->box;
		for (const SeenShape* shape : shapes) {
			cluster.box = cluster.box.with(shape->box);
		}
		cluster.box = cluster.box.grown(2 * feather);
		if (!any || (!whole && region.empty())) {
			return;
		}

		CutBox read = whole ? cluster.cut.front().box : region.front();
		const auto take = [&read](const CutBox& box) {
			read.low = {std::min(read.low.x, box.low.x), std::min(read.low.y, box.low.y)};
			read.high = {std::max(read.high.x, box.high.x), std::max(read.high.y, box.high.y)};
		};
		for (const Cluster::Shape& shape : cluster.cut) {
			take(shape.box); // the edges last until the record changes, for the cuts to come
		}
		const geometry::globe::SeenGroundInFrame record(seen.record().mesh(), cluster.frame.globe(), cluster.recordEdges);
		record.meshEdgesNear(read.low, read.high, scratch, edges);
		const auto meets = [](const DirectedEdge& edge, const CutBox& box) {
			const Vec2i64 low{std::min(edge.first.x, edge.second.x), std::min(edge.first.y, edge.second.y)};
			const Vec2i64 high{std::max(edge.first.x, edge.second.x), std::max(edge.first.y, edge.second.y)};
			return boxesMeet(low, high, box.low, box.high);
		};
		if (whole) {
			std::erase_if(edges, [&](const DirectedEdge& edge) {
				return std::ranges::none_of(cluster.cut, [&](const Cluster::Shape& shape) { return meets(edge, shape.box); });
			});
			cluster.boundary.clear();
		} else {
			const auto inRegion = [&](const DirectedEdge& edge) {
				return std::ranges::any_of(region, [&](const CutBox& box) { return meets(edge, box); });
			};
			std::erase_if(edges, [&](const DirectedEdge& edge) { return !inRegion(edge); });
			std::erase_if(cluster.boundary, inRegion);
		}
		std::vector<const geometry::Ring*> outlines;
		for (const Cluster::Shape& shape : cluster.cut) {
			outlines.push_back(&shape.inCluster);
		}
		const auto inRecord = [&](const Vec2i64& point) {
			return seen.record().holds(cluster.frame.globe().toPlace(point));
		};
		cutSeenBoundary(outlines, edges, inRecord, region, cluster.boundary, frameCounts.cut);
		// In one order whether the cut was made whole or redone in part, which a reused address can decide.
		std::ranges::sort(cluster.boundary);
		cluster.grown.clear();
		for (const geometry::Ring* outline : outlines) {
			appendGrownByFeather(*outline, static_cast<double>(feather), cluster.grown);
		}
		cluster.pieces.clear();
		appendFeather(cluster.boundary, static_cast<double>(feather), kOverlapMm, cluster.pieces);
		upload(cluster.pieces, cluster.meshes);
		cluster.built = true;
		++frameCounts.clustersCut;
	}

	// The pending shapes near the view, in clusters whose feathers can touch, each cut on its own and
	// kept until its shapes or the record there change.
	void SeenFeather::updateClusters(const vision::globe::SeenArea& seen, const SpaceBox& near) {
		pendingNear.clear();
		for (const SeenShape* shape : seen.pendingInOrder()) {
			if (shape->outline.size() >= 3 && shape->box.grown(feather).meets(near)) {
				pendingNear.push_back(shape);
			}
		}
		frameCounts.pendingShapes = pendingNear.size();
		parents.resize(pendingNear.size());
		std::iota(parents.begin(), parents.end(), std::size_t{0});
		const auto root = [this](std::size_t index) {
			while (parents[index] != index) {
				parents[index] = parents[parents[index]];
				index = parents[index];
			}
			return index;
		};
		for (std::size_t first = 0; first < pendingNear.size(); ++first) {
			const SpaceBox reach = pendingNear[first]->box.grown(4 * feather);
			for (std::size_t second = first + 1; second < pendingNear.size(); ++second) {
				if (reach.meets(pendingNear[second]->box)) {
					parents[root(first)] = root(second);
				}
			}
		}
		members.resize(std::max(members.size(), pendingNear.size()));
		for (std::vector<std::size_t>& group : members) {
			group.clear();
		}
		for (std::size_t index = 0; index < pendingNear.size(); ++index) {
			members[root(index)].push_back(index);
		}
		drawnClusters.clear();
		for (const std::vector<std::size_t>& indices : members) {
			if (indices.empty()) {
				continue;
			}
			// A cluster is known by which shapes it holds, as the record holds them, so a leg that moves keeps its
			// cluster and its cut is redone only where its shapes changed (7.2). The shapes stay in the order the record
			// gives them; where they lie in memory only finds the last cut.
			std::uint64_t key = 1469598103934665603ULL;
			shapes.clear();
			for (const std::size_t index : indices) {
				key ^= static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pendingNear[index]));
				key *= 1099511628211ULL;
				shapes.push_back(pendingNear[index]);
			}
			++frameCounts.clusters;
			Cluster& cluster = clusters[key];
			updateCluster(seen, cluster);
			cluster.frameNumber = frameNumber;
			frameCounts.pendingPieces += cluster.pieces.size();
			drawnClusters.push_back(&cluster);
		}
		std::erase_if(clusters, [this](const auto& entry) { return entry.second.frameNumber != frameNumber; });
	}

	void SeenFeather::update(
		const vision::globe::SeenArea& seen,
		std::span<const SpaceBox>	   changed,
		const SpaceBox&				   view,
		const geometry::globe::Place&  middle,
		std::int64_t				   featherMm
	) {
		++frameNumber;
		frameCounts = Counts{
			.epochCellsLast = frameCounts.epochCellsLast, .epochEdgesLast = frameCounts.epochEdgesLast, .changedBoxes = changed.size()
		};
		if (featherMm != feather) {
			feather = featherMm;
			cells.clear();
			clusters.clear();
		}
		if (!changed.empty()) {
			const geometry::globe::SeenCells cellsOfRecord(seen.globe(), seen.record());
			const auto						 reached = [&](const SpaceBox& box) {
				  return std::ranges::any_of(changed, [&](const SpaceBox& change) { return change.meets(box); });
			};
			// By a corner of the cube a cell's edges come from up to twice the feather past its box.
			for (auto& [name, cell] : cells) {
				cell.stale = cell.stale || reached(cellsOfRecord.box(name).grown(2 * feather));
			}
			std::erase_if(clusters, [&](const auto& entry) { return reached(entry.second.box); });
		}
		// A cell draws edges up to the feather past it, a feather deep.
		const SpaceBox near = view.grown(2 * feather);
		updateCells(seen, near, middle, !changed.empty());
		updateClusters(seen, near);
	}

} // namespace worldview
