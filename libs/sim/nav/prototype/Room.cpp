#include "Room.h"

#include <globe/PlacePredicates.h>
#include <globe/Spots.h>
#include <nav/NavMesh.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>

namespace prototype {

	using geometry::globe::KindMesh;
	using geometry::globe::PlainVector3;
	using geometry::globe::Segment;
	using geometry::globe::SpaceBox;
	using geometry::globe::SpotLine;

	namespace {

		constexpr double kPieceMillimeters = 2'000.0;
		constexpr double kStepMillimeters = 50.0;
		constexpr double kRoundingMillimeters = 10.0; // places are to one, and so is each edge a way was pulled in along

		// The edges of what can't be walked on near a box.
		void addBlocked(const KindMesh& mesh, const SpaceBox& box, std::vector<SpotLine>& lines, std::int64_t& looked) {
			for (const std::int32_t triangle : mesh.trianglesNear(box)) {
				++looked;
				const auto& at = mesh.triangles()[static_cast<std::size_t>(triangle)];
				if (!mesh.triangleLive(triangle) || geometry::nav::truthTraversable(at)) {
					continue;
				}
				std::array<PlainVector3, 3> corners;
				for (std::size_t corner = 0; corner < 3; ++corner) {
					corners[corner] = spotOf(mesh.globe(), mesh.vertices()[at.v[corner]]);
				}
				for (std::size_t corner = 0; corner < 3; ++corner) {
					lines.push_back({corners[corner], corners[(corner + 1) % 3]});
				}
			}
		}

		void addEdge(const KindMesh& mesh, const SpaceBox& box, std::vector<SpotLine>& lines, std::int64_t& looked) {
			for (const Segment& link : mesh.meshEdgesNear(box)) {
				++looked;
				lines.push_back({spotOf(mesh.globe(), link.start), spotOf(mesh.globe(), link.end)});
			}
		}

		SpaceBox boxAlong(const SpotLine& piece, double reach) {
			SpaceBox all{glm::i64vec3(std::numeric_limits<std::int64_t>::max()), glm::i64vec3(std::numeric_limits<std::int64_t>::min())};
			forEachBoxAlong(piece, reach, [&](const SpaceBox& box) { all = all.with(box); });
			return all;
		}

		// Whether a line goes over the narrowest place between two of those beside it, if that is narrower than `width`, within
		// `width` of one of `granted` and not on the very spot of it.
		bool goesThroughGap(
			const SpotLine& line, const PlainVector3& left, const std::vector<SpotLine>& lines, std::span<const PlainVector3> granted, double width,
			std::int64_t& looked
		) {
			if (std::ranges::none_of(granted, [&](const PlainVector3& each) { return lengthOf(nearestOn(line, each) - each) < width; })) {
				return false;
			}
			const PlainVector3 way = line.to - line.from;
			for (std::size_t at = 0; at < lines.size(); ++at) {
				for (std::size_t other = at + 1; other < lines.size(); ++other) {
					++looked;
					const SpotLine& one = lines[at];
					const SpotLine& two = lines[other];
					SpotLine		gap{one.from, nearestOn(two, one.from)};
					for (const SpotLine& each :
						 {SpotLine{one.to, nearestOn(two, one.to)}, SpotLine{two.from, nearestOn(one, two.from)}, SpotLine{two.to, nearestOn(one, two.to)}}) {
						gap = lengthOf(each.to - each.from) < lengthOf(gap.to - gap.from) ? each : gap;
					}
					const double first = dot(gap.from - line.from, left);
					const double second = dot(gap.to - line.from, left);
					if (lengthOf(gap.to - gap.from) >= width - kRoundingMillimeters || first * second >= 0.0) {
						continue;
					}
					const PlainVector3 spot = gap.from + (gap.to - gap.from) * (first / (first - second));
					const double	   share = dot(spot - line.from, way) / dot(way, way);
					if (share < 0.0 || share > 1.0) {
						continue;
					}
					const auto isAt = [&](double reach) {
						return std::ranges::any_of(granted, [&](const PlainVector3& each) { return lengthOf(each - spot) < reach; });
					};
					if (isAt(width) && !isAt(kRoundingMillimeters)) {
						return true;
					}
				}
			}
			return false;
		}

	} // namespace

	bool isClearOf(const KindMesh& mesh, const PlainVector3& spot, double radiusMillimeters, std::int64_t& looked) {
		const SpaceBox		  box = boxAlong({spot, spot}, radiusMillimeters);
		std::vector<SpotLine> lines;
		addBlocked(mesh, box, lines, looked);
		addEdge(mesh, box, lines, looked);
		return std::ranges::none_of(lines, [&](const SpotLine& line) {
			return lengthOf(nearestOn(line, spot) - spot) < radiusMillimeters;
		});
	}

	bool isOpenAlong(const KindMesh& mesh, const SpotLine& line, double reach, std::int64_t& looked) {
		bool				  isOpen = true;
		std::vector<SpotLine> lines;
		forEachBoxAlong(line, reach, [&](const SpaceBox& box) {
			if (!isOpen) {
				return;
			}
			lines.clear();
			addBlocked(mesh, box, lines, looked);
			addEdge(mesh, box, lines, looked);
			isOpen = std::ranges::none_of(lines, [&](const SpotLine& each) { return each.isWithin(line, reach); });
		});
		return isOpen;
	}

	bool hasRoom(const RoomArgs& args, std::int64_t& looked) {
		const double		  width = 2.0 * args.radiusMillimeters;
		std::vector<SpotLine> lines;
		for (std::size_t place = 1; place < args.way.size(); ++place) {
			const PlainVector3& from = args.way[place - 1];
			const PlainVector3	way = args.way[place] - from;
			const double		length = lengthOf(way);
			if (length == 0.0) {
				continue;
			}
			const PlainVector3 left = cross(from, way);
			const double	   pieces = std::ceil(length / kPieceMillimeters);
			for (double piece = 0.0; piece < pieces; ++piece) {
				const SpotLine line{from + way * (piece / pieces), from + way * ((piece + 1.0) / pieces)};
				const SpaceBox box = boxAlong(line, width);
				const bool	   isUntested = std::ranges::any_of(args.untested, [&](const SpaceBox& each) { return each.meets(box); });
				lines.clear();
				++looked;
				if (args.solids != nullptr) {
					args.solids->eachNear(box, [&](OutlineId, const std::vector<PlainVector3>& corners, const SpaceBox&) {
						for (std::size_t corner = 0; corner < corners.size(); ++corner) {
							lines.push_back({corners[corner], corners[(corner + 1) % corners.size()]});
						}
					});
				}
				if (!isUntested && lines.empty()) {
					continue;
				}
				addBlocked(args.mesh, box, lines, looked);
				if (args.solids != nullptr) {
					addEdge(args.mesh, box, lines, looked);
				}
				looked += static_cast<std::int64_t>(lines.size());
				std::erase_if(lines, [&](const SpotLine& each) { return distanceBetween(line, each) >= width; });
				if (lines.size() < 2) {
					continue;
				}
				if (goesThroughGap(line, left, lines, args.granted, width, looked)) {
					return false;
				}
				const double steps = std::ceil(lengthOf(line.to - line.from) / kStepMillimeters);
				for (double step = 0.0; step <= steps; ++step) {
					const PlainVector3 spot = line.from + (line.to - line.from) * (step / steps);
					if (std::ranges::any_of(args.granted, [&](const PlainVector3& each) { return lengthOf(each - spot) < width; })) {
						continue;
					}
					std::array<double, 2> nearest{width, width}; // on the left and on the right
					for (const SpotLine& each : lines) {
						const PlainVector3 gap = nearestOn(each, spot) - spot;
						double&			   side = nearest[dot(gap, left) > 0.0 ? 0 : 1];
						side = std::min(side, lengthOf(gap));
					}
					looked += static_cast<std::int64_t>(lines.size());
					if (nearest[0] + nearest[1] < width - kRoundingMillimeters) {
						return false;
					}
				}
			}
		}
		return true;
	}

} // namespace prototype
