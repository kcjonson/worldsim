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

		// Whether a line goes over the narrowest place between two of those beside it, if that is narrower than `width`, and not on the
		// very spot of an end.
		bool goesThroughGap(
			const SpotLine& line, const PlainVector3& left, const std::vector<SpotLine>& lines, std::span<const PlainVector3> ends, double width,
			std::int64_t& looked
		) {
			constexpr double	kSlackMillimeters = 1.0; // for a gap right at a bend, which is the end of one stretch and the start of another
			const PlainVector3	way = line.to - line.from;
			const double		slack = kSlackMillimeters / lengthOf(way);
			std::vector<double> sides; // of each that is all on one side, which one
			for (const SpotLine& each : lines) {
				const double from = dot(each.from - line.from, left);
				const double to = dot(each.to - line.from, left);
				sides.push_back(from * to > 0.0 ? std::copysign(1.0, from) : 0.0);
			}
			for (std::size_t at = 0; at < lines.size(); ++at) {
				for (std::size_t other = at + 1; other < lines.size(); ++other) {
					if (sides[at] * sides[other] > 0.0) {
						continue; // nothing between them is on the line
					}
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
					if (share >= -slack && share <= 1.0 + slack &&
						std::ranges::none_of(ends, [&](const PlainVector3& each) { return lengthOf(each - spot) < kRoundingMillimeters; })) {
						return true;
					}
				}
			}
			return false;
		}

		bool goesInto(const std::vector<PlainVector3>& corners, std::span<const PlainVector3> way, std::int64_t& looked) {
			looked += static_cast<std::int64_t>(corners.size() * way.size());
			for (std::size_t place = 1; place < way.size(); ++place) {
				for (std::size_t corner = 0; corner < corners.size(); ++corner) {
					if (distanceBetween({way[place - 1], way[place]}, {corners[corner], corners[(corner + 1) % corners.size()]}) == 0.0) {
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
				// Well inside detailed ground its own widths tell of all there is.
				if (args.detailed != nullptr && !isUntested && args.detailed->meshEdgesNear(box).empty()) {
					continue;
				}
				args.solids.eachNear(box, [&](OutlineId, const std::vector<PlainVector3>& corners, const SpaceBox&) {
					// A wall he goes into has a door there, and the mesh knows what is solid beside that.
					if (args.detailed != nullptr && goesInto(corners, args.way, looked)) {
						return;
					}
					for (std::size_t corner = 0; corner < corners.size(); ++corner) {
						lines.push_back({corners[corner], corners[(corner + 1) % corners.size()]});
					}
				});
				if (args.detailed == nullptr) {
					if (!isUntested && lines.empty()) {
						continue;
					}
					addEdge(args.sparse, box, lines, looked);
				} else {
					addBlocked(*args.detailed, box, lines, looked);
				}
				addBlocked(args.sparse, box, lines, looked);
				looked += static_cast<std::int64_t>(lines.size());
				std::erase_if(lines, [&](const SpotLine& each) { return distanceBetween(line, each) >= width; });
				if (goesThroughGap(line, left, lines, args.ends, width, looked)) {
					return false;
				}
			}
		}
		return true;
	}

} // namespace prototype
