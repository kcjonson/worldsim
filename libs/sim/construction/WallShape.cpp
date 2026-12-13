#include "construction/WallShape.h"

#include "construction/OpeningGeometry.h"

#include <assets/ConstructionRegistry.h>
#include <utils/WorldHash.h>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <string>
#include <unordered_map>
#include <utility>

namespace construction {

	namespace {

		std::uint64_t hashPoint(std::uint64_t hash, const geometry::Vec2i64& point) {
			return foundation::hashCombine(foundation::hashCombine(hash, static_cast<std::uint64_t>(point.x)), static_cast<std::uint64_t>(point.y));
		}

		std::uint64_t hashText(std::uint64_t hash, const std::string& text) {
			return foundation::hashCombine(hash, foundation::hashBytes(text.data(), text.size()));
		}

	} // namespace

	std::vector<WallGraphShape> wallGraphShapes(const ConstructionWorld& world, double taperFraction) {
		const std::vector<WallSegment>&	   records = world.segments();
		std::vector<std::size_t>		   usable;
		std::vector<geometry::WallSegment> usableSegments;
		for (std::size_t index = 0; index < records.size(); ++index) {
			const WallSegment& record = records[index];
			const Vertex*	   start = world.getVertex(record.v0);
			const Vertex*	   end = world.getVertex(record.v1);
			const std::int64_t half = halfThicknessMm(record);
			if (start != nullptr && end != nullptr && half > 0) {
				usable.push_back(index);
				usableSegments.push_back({start->pos, end->pos, half});
			}
		}
		const std::unordered_map<SegmentId, OpeningGaps> gapsBySegment = openingGapsBySegment(world, {});

		std::vector<WallGraphShape> shapes;
		for (std::vector<std::size_t> graph : geometry::connectedWallGraphs(usableSegments)) {
			std::sort(graph.begin(), graph.end(), [&](std::size_t left, std::size_t right) {
				return records[usable[left]].id < records[usable[right]].id;
			});
			WallGraphShape shape;
			for (const std::size_t usableIndex : graph) {
				const WallSegment& record = records[usable[usableIndex]];
				shape.segments.push_back(record.id);
				shape.geometrySegments.push_back(usableSegments[usableIndex]);
				shape.taperMm.push_back(std::llround(taperFraction * static_cast<double>(2 * usableSegments[usableIndex].halfThicknessMm)));
				shape.built.push_back(isBuilt(record) ? 1 : 0);
			}
			shape.bands = geometry::resolveWallBands(shape.geometrySegments, geometry::kDefaultMiterLimit);

			std::uint64_t shapeHash = foundation::kFnvOffset;
			for (std::size_t member = 0; member < graph.size(); ++member) {
				const WallSegment& record = records[usable[graph[member]]];
				shapeHash = foundation::hashCombine(shapeHash, record.id);
				shapeHash = hashText(shapeHash, record.material);
				shapeHash = foundation::hashCombine(shapeHash, static_cast<std::uint64_t>(shape.taperMm[member]));
				shapeHash = foundation::hashCombine(shapeHash, shape.built[member]);
				// A rejected graph has no footprint to hash, and its centrelines come from these.
				const geometry::WallSegment& segment = shape.geometrySegments[member];
				shapeHash = hashPoint(hashPoint(shapeHash, segment.a), segment.b);
				shapeHash = foundation::hashCombine(shapeHash, static_cast<std::uint64_t>(segment.halfThicknessMm));
			}

			if (shape.accepted()) {
				shape.footprint = geometry::wallPiecesAndOutline(shape.geometrySegments, {}, shape.bands).outline;
				shape.origin = shape.footprint.front().from;
				std::uint64_t footprintHash = foundation::kFnvOffset;
				for (const geometry::OutlineEdge& edge : shape.footprint) {
					shape.origin = std::min(shape.origin, edge.from);
					footprintHash = hashPoint(hashPoint(footprintHash, edge.from), edge.to);
				}
				shape.footprintHash = footprintHash;
				shapeHash = foundation::hashCombine(shapeHash, footprintHash);

				for (std::size_t member = 0; member < graph.size(); ++member) {
					const WallSegment& record = records[usable[graph[member]]];
					const auto		   gaps = gapsBySegment.find(record.id);
					if (gaps == gapsBySegment.end()) {
						continue;
					}
					const OpeningGaps& openings = gaps->second;
					for (std::size_t index = 0; index < openings.gaps.size(); ++index) {
						const Opening* opening = world.getOpening(openings.openings[index]);
						WallNotchSpec  notch;
						notch.opening = openings.openings[index];
						notch.segment = record.id;
						const geometry::WallSegment& wall = shape.geometrySegments[member];
						notch.from = pointAlong(wall.a, wall.b, openings.gaps[index].fromMm);
						notch.to = pointAlong(wall.a, wall.b, openings.gaps[index].toMm);
						notch.wallHalfMm = shape.geometrySegments[member].halfThicknessMm;
						notch.openingHalfMm = opening != nullptr ? openingHalfThicknessMm(*opening) : 0;
						notch.sillMm = openings.types[index]->sillMm;
						notch.headMm = openings.types[index]->headMm;
						notch.door = openings.types[index]->pathable;
						notch.built = opening != nullptr && opening->state == FoundationState::Built;
						shape.notches.push_back(notch);
						shapeHash = foundation::hashCombine(shapeHash, notch.opening);
						shapeHash = hashPoint(hashPoint(shapeHash, notch.from), notch.to);
						shapeHash = foundation::hashCombine(shapeHash, (notch.door ? 2U : 0U) | (notch.built ? 1U : 0U));
						for (const std::int64_t value : {notch.openingHalfMm, notch.sillMm, notch.headMm}) {
							shapeHash = foundation::hashCombine(shapeHash, static_cast<std::uint64_t>(value));
						}
						if (opening != nullptr) {
							shapeHash = hashText(hashText(shapeHash, opening->type), opening->material);
						}
					}
				}
			}
			shape.shapeHash = shapeHash;
			shapes.push_back(std::move(shape));
		}
		std::sort(shapes.begin(), shapes.end(), [](const WallGraphShape& left, const WallGraphShape& right) {
			return left.segments.front() < right.segments.front();
		});
		return shapes;
	}

	std::vector<WallRegion> wallRegions(const WallGraphShape& shape, std::span<const std::uint16_t> heightSteps, std::span<const std::uint8_t> takenDown) {
		const std::size_t count = shape.geometrySegments.size();
		const auto		  goingDown = [&](std::size_t index) { return !takenDown.empty() && takenDown[index] != 0U && shape.built[index] == 0U; };
		std::vector<std::size_t> parent(count);
		std::iota(parent.begin(), parent.end(), std::size_t{0});
		const auto root = [&](std::size_t index) {
			while (parent[index] != index) {
				index = parent[index] = parent[parent[index]];
			}
			return index;
		};
		for (std::size_t first = 0; first < count; ++first) {
			const geometry::WallSegment& one = shape.geometrySegments[first];
			for (std::size_t second = first + 1; second < count; ++second) {
				const geometry::WallSegment& other = shape.geometrySegments[second];
				const bool					 touch = one.a == other.a || one.a == other.b || one.b == other.a || one.b == other.b;
				if (touch && heightSteps[first] == heightSteps[second] && shape.built[first] == shape.built[second] && goingDown(first) == goingDown(second)) {
					parent[root(second)] = root(first);
				}
			}
		}
		std::vector<WallRegion>	 regions;
		std::vector<std::size_t> regionOfRoot(count, count);
		for (std::size_t index = 0; index < count; ++index) {
			const std::size_t top = root(index);
			if (regionOfRoot[top] == count) {
				regionOfRoot[top] = regions.size();
				regions.push_back(
					{.members = {}, .heightSteps = heightSteps[index], .blueprint = shape.built[index] == 0U, .takenDown = goingDown(index)}
				);
			}
			regions[regionOfRoot[top]].members.push_back(index);
		}
		return regions;
	}

	std::uint16_t wallFullHeightSteps(float wallHeightMeters, float heightStepMeters) {
		const double steps = std::round(static_cast<double>(wallHeightMeters) / static_cast<double>(heightStepMeters));
		return static_cast<std::uint16_t>(std::clamp(steps, 1.0, static_cast<double>(kMaxWallHeightSteps)));
	}

	std::uint16_t wallHeightSteps(float progress, std::uint16_t fullSteps) {
		if (!(progress > 0.0F)) {
			return 0; // none, and no number: lround of a NaN is undefined
		}
		const double share = std::clamp(static_cast<double>(progress), 0.0, 1.0);
		return static_cast<std::uint16_t>(std::lround(share * static_cast<double>(fullSteps)));
	}

} // namespace construction
