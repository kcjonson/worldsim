#include "WayCheck.h"

#include "Play.h"
#include "WalkCheck.h"

#include <globe/Cutting.h>
#include <globe/Frame.h>
#include <globe/SpaceGrid.h>
#include <nav/NavMesh.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace prototype {

	using geometry::globe::Frame;
	using geometry::globe::KindMesh;
	using geometry::globe::Place;
	using geometry::globe::SpaceBox;
	using geometry::nav::NavTriangle;

	namespace {

		constexpr double kRadiusMeters = static_cast<double>(kMoverRadiusMillimeters) / 1000.0;
		constexpr double kRoundingMeters = 0.01; // WalkCheck.cpp's

		bool isSameThere(std::int32_t triangle, const KindMesh& one, const KindMesh& other) {
			const auto at = static_cast<std::size_t>(triangle);
			if (at >= other.triangles().size() || !other.triangleLive(triangle) || one.isDetailed(triangle) != other.isDetailed(triangle)) {
				return false;
			}
			const NavTriangle& here = one.triangles()[at];
			const NavTriangle& there = other.triangles()[at];
			if (here.faceBlocker != there.faceBlocker || here.faceOpening != there.faceOpening || here.edgeOpening != there.edgeOpening ||
				here.edgeClearWidthMm != there.edgeClearWidthMm) {
				return false;
			}
			for (std::size_t corner = 0; corner < 3; ++corner) {
				// An edge that is the end of the ground now needn't have been.
				if (one.vertices()[here.v[corner]] != other.vertices()[there.v[corner]] ||
					(here.neighbor[corner] < 0) != (there.neighbor[corner] < 0)) {
					return false;
				}
			}
			return true;
		}

		SpaceBox boxBeside(const KindMesh& mesh, const Place& from, const Place& to) {
			return boxRound(mesh.globe(), std::array{from, to}).grown(kMoverRadiusMillimeters + 1);
		}

		bool isSameBeside(const Place& from, const Place& to, const KindMesh& began, const KindMesh& newest) {
			return std::ranges::all_of(began.trianglesNear(boxBeside(began, from, to)), [&](std::int32_t triangle) {
				return !began.triangleLive(triangle) || isSameThere(triangle, began, newest);
			});
		}

		double across(const glm::dvec2& one, const glm::dvec2& other) {
			return one.x * other.y - one.y * other.x;
		}

		double distanceTo(const glm::dvec2& from, const glm::dvec2& to, const glm::dvec2& spot) {
			const glm::dvec2 line = to - from;
			const double	 along = std::clamp(glm::dot(spot - from, line) / std::max(glm::dot(line, line), 1.0e-12), 0.0, 1.0);
			return glm::length(from + line * along - spot);
		}

		// What walkOver doesn't look at, as nothing solid is there: where the ground ends, and doors too narrow to go through.
		struct Beside {
			double nearestEnd = kRadiusMeters;
			bool   isThroughNarrowDoor = false;
		};
		Beside besideOf(const KindMesh& mesh, const Place& start, const Place& end) {
			const Frame		 frame(mesh.globe(), start);
			const glm::dvec2 from(0.0);
			const glm::dvec2 to = frame.toMeters(end);
			Beside			 beside;
			for (const std::int32_t triangle : mesh.trianglesNear(boxBeside(mesh, start, end))) {
				if (!mesh.triangleLive(triangle)) {
					continue;
				}
				const NavTriangle& at = mesh.triangles()[static_cast<std::size_t>(triangle)];
				for (std::size_t edge = 0; edge < 3; ++edge) {
					const bool isEnd = at.neighbor[edge] < 0;
					const bool isNarrowDoor =
						at.edgeOpening[edge] != geometry::nav::kNoOpening && at.edgeClearWidthMm[edge] < 2 * kMoverRadiusMillimeters;
					if (!isEnd && !isNarrowDoor) {
						continue;
					}
					const glm::dvec2 first = frame.toMeters(mesh.vertices()[at.v[edge]]);
					const glm::dvec2 second = frame.toMeters(mesh.vertices()[at.v[(edge + 1) % 3]]);
					const bool		 isCrossed = across(to - from, first - from) * across(to - from, second - from) < 0.0 &&
										   across(second - first, from - first) * across(second - first, to - first) < 0.0;
					beside.isThroughNarrowDoor = beside.isThroughNarrowDoor || (isNarrowDoor && isCrossed);
					if (isEnd) {
						beside.nearestEnd = isCrossed ? 0.0
													  : std::min(
															{beside.nearestEnd,
															 distanceTo(from, to, first),
															 distanceTo(from, to, second),
															 distanceTo(first, second, from),
															 distanceTo(first, second, to)}
														);
					}
				}
			}
			return beside;
		}

		// The search cuts corners by a little (WalkCheck.h), so what was as near when it was found is no reason to search again.
		bool isNearer(double now, double before) {
			return now < std::min(kRadiusMeters, before) - kRoundingMeters;
		}

		bool isPieceOpen(const Place& from, const Place& to, const KindMesh& began, const KindMesh& newest, bool keepsToDetailed) {
			const auto walkOn = [&](const KindMesh& mesh) {
				return walkOver(mesh, {from, to}, kMoverRadiusMillimeters, keepsToDetailed);
			};
			const Walk walk = walkOn(newest);
			if (!walk.fault.empty() || (walk.isTight && isNearer(walk.nearestMeters, walkOn(began).nearestMeters))) {
				return false;
			}
			const Beside beside = besideOf(newest, from, to);
			return !beside.isThroughNarrowDoor &&
				   (!isNearer(beside.nearestEnd, kRadiusMeters) || !isNearer(beside.nearestEnd, besideOf(began, from, to).nearestEnd));
		}

	} // namespace

	bool isStillOpen(const std::vector<Place>& waypoints, const KindMesh& began, const KindMesh& newest, bool keepsToDetailed) {
		constexpr double kPieceMillimeters = 4000.0;
		for (std::size_t leg = 0; leg + 1 < waypoints.size(); ++leg) {
			const glm::dvec3 from(directionOf(waypoints[leg]));
			const glm::dvec3 along = glm::dvec3(directionOf(waypoints[leg + 1])) - from;
			const auto		 pieces = static_cast<int>(std::ceil(glm::length(along) / kPieceMillimeters));
			Place			 start = waypoints[leg];
			for (int piece = 1; piece <= pieces; ++piece) {
				const Place end =
					piece == pieces ? waypoints[leg + 1] : placeToward(began.globe(), from + along * (static_cast<double>(piece) / pieces));
				if (!isSameBeside(start, end, began, newest) && !isPieceOpen(start, end, began, newest, keepsToDetailed)) {
					return false;
				}
				start = end;
			}
		}
		return true;
	}

} // namespace prototype
