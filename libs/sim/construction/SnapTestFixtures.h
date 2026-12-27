#pragma once

// Test-only helpers shared by the snap engine tests (building-construction D12, Tests):
// the drawing aids the tuned prototype's cases run with, its polar and rectangle helpers,
// the worked example's points, and a world committed the way the tools commit one.

#include "ConstructionPoints.test.h"
#include "ConstructionWorld.h"
#include "DrawingAids.h"
#include "SnapEngine.h"
#include "SnapGuidesDetail.h"
#include "SnapShapes.h"

#include <assets/ConstructionRegistry.h>
#include <core/Vec2i64.h>

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <numbers>
#include <utility>
#include <vector>

namespace construction::snap_test {

	using ::cedar::Vec2;

	inline constexpr double		  kRadiansPerDegree = std::numbers::pi / 180.0;
	inline constexpr std::int64_t kWallHalfThicknessMm = 100; // a 0.2 m wall

	// The cases build SnappingConfig{} as it is: its catch metres are the prototype's (the screen pixels at
	// assets::kSnapTuningPixelsPerMeter) and its length increment is given straight as the prototype's 0.1 m.

	/// Every guide helper and the angle step on, common lengths and length rounding off:
	/// the prototype's legacy mode, in which the guide cases are checked.
	inline DrawingAids guideAidsOn() {
		DrawingAids aids;
		aids.angleSteps = true;
		aids.guidesFromShape = true;
		aids.alignToExistingBuildings = true;
		aids.guidesFromNorthAndSouth = true;
		aids.guideCrossings = true;
		return aids;
	}

	/// Every aid on, common lengths and length rounding included: the prototype's page
	/// defaults, in which D12's length cases are checked.
	inline DrawingAids everyAidOn() {
		DrawingAids aids = guideAidsOn();
		aids.commonLengths = true;
		aids.roundLengths = true;
		return aids;
	}

	inline DrawingAids allAidsOff() {
		return DrawingAids{};
	}

	/// The Basic and Freeform presets' aids: every helper off, Round lengths on.
	inline DrawingAids helpersOffAids() {
		return DrawingAids{.roundLengths = true};
	}

	inline SnapInput foundationInput(const DrawingAids& aids = guideAidsOn()) {
		return SnapInput{.aids = aids};
	}

	inline SnapInput wallInput(const DrawingAids& aids = guideAidsOn()) {
		return SnapInput{.aids = aids, .wallHalfThicknessMm = kWallHalfThicknessMm};
	}

	/// The point `distance` from `origin` at `angleDegrees` from +x.
	inline Vec2 polar(Vec2 origin, double angleDegrees, double distance) {
		return {
			static_cast<float>(static_cast<double>(origin.x) + std::cos(angleDegrees * kRadiansPerDegree) * distance),
			static_cast<float>(static_cast<double>(origin.y) + std::sin(angleDegrees * kRadiansPerDegree) * distance)
		};
	}

	/// Meters to millimeters, halves rounding up, as the prototype quantizes.
	inline geometry::Vec2i64 millimeters(double x, double y) {
		return {static_cast<std::int64_t>(std::floor(x * 1000.0 + 0.5)), static_cast<std::int64_t>(std::floor(y * 1000.0 + 0.5))};
	}

	inline Vec2 meters(const geometry::Vec2i64& point) {
		return geometry::dequantize(point);
	}

	/// The frame the committed pieces are written in: the tests' float points are its metres.
	using construction::test::drawing::landingFrame;

	/// Landing-frame metres as landing-frame millimetres, as a tool hands them to the validator.
	inline geometry::Vec2i64 stored(Vec2 point) {
		return nearestMillimeter(point);
	}
	inline geometry::Ring stored(const std::vector<Vec2>& points) {
		return nearestMillimeters(points);
	}

	/// The ring (x, y), then `length` along `angleDegrees`, then `depth` along the angle plus
	/// 90 degrees, then back, each corner rounded to the millimeter. Counter-clockwise.
	inline geometry::Ring rectangle(double x, double y, double angleDegrees, double length, double depth) {
		const double alongX = std::cos(angleDegrees * kRadiansPerDegree);
		const double alongY = std::sin(angleDegrees * kRadiansPerDegree);
		const double acrossX = -alongY;
		const double acrossY = alongX;
		return {
			millimeters(x, y),
			millimeters(x + alongX * length, y + alongY * length),
			millimeters(x + alongX * length + acrossX * depth, y + alongY * length + acrossY * depth),
			millimeters(x + acrossX * depth, y + acrossY * depth),
		};
	}

	/// How far `point` is from the line through `node` at `angleDegrees`.
	inline double distanceFromLine(Vec2 node, double angleDegrees, Vec2 point) {
		const double offsetX = static_cast<double>(point.x) - static_cast<double>(node.x);
		const double offsetY = static_cast<double>(point.y) - static_cast<double>(node.y);
		return std::abs(offsetX * std::sin(angleDegrees * kRadiansPerDegree) - offsetY * std::cos(angleDegrees * kRadiansPerDegree));
	}

	inline double distanceBetween(Vec2 first, Vec2 second) {
		return std::hypot(
			static_cast<double>(first.x) - static_cast<double>(second.x), static_cast<double>(first.y) - static_cast<double>(second.y)
		);
	}

	/// The angle (degrees) at `corner` between the edges toward `previous` and `next`.
	inline double cornerDegrees(Vec2 previous, Vec2 corner, Vec2 next) {
		const double towardPreviousX = static_cast<double>(previous.x) - static_cast<double>(corner.x);
		const double towardPreviousY = static_cast<double>(previous.y) - static_cast<double>(corner.y);
		const double towardNextX = static_cast<double>(next.x) - static_cast<double>(corner.x);
		const double towardNextY = static_cast<double>(next.y) - static_cast<double>(corner.y);
		const double crossProduct = towardPreviousX * towardNextY - towardPreviousY * towardNextX;
		const double dotProduct = towardPreviousX * towardNextX + towardPreviousY * towardNextY;
		return std::abs(std::atan2(crossProduct, dotProduct)) / kRadiansPerDegree;
	}

	/// Placed points round to the millimeter, as a click commits them.
	inline Vec2 placed(Vec2 point) {
		return geometry::dequantize(geometry::quantize(point));
	}

	// The worked example: a 6 m by 4 m rectangle at 30 degrees, each corner to the millimeter.
	inline const Vec2 kWorkedPoint0{0.0F, 0.0F};
	inline const Vec2 kWorkedPoint1{5.196F, 3.0F};
	inline const Vec2 kWorkedPoint2{3.196F, 6.464F};
	inline const Vec2 kWorkedPoint3{-2.0F, 3.464F};

	/// A construction world built as the tools build one: foundations committed in order
	/// (ids ascending), walls committed as free-standing chains.
	struct SnapWorld {
		ConstructionWorld world;
		world::Frame	  frame = landingFrame(); // the building's

		FoundationId addFoundation(const geometry::Ring& ring) {
			const CommitResult result = world.commitFoundation(frame, ring, "Wood");
			EXPECT_TRUE(result.ok());
			return result.id;
		}

		FoundationId addFoundation(std::initializer_list<std::pair<double, double>> corners) {
			geometry::Ring ring;
			for (const auto& [x, y] : corners) {
				ring.push_back(millimeters(x, y));
			}
			return addFoundation(ring);
		}

		/// A free-standing chain drawn in one commit, so it is one owner for common lengths.
		void addWall(const std::vector<geometry::Vec2i64>& chain) {
			const std::uint64_t placementOrder = world.version();
			for (std::size_t index = 0; index + 1 < chain.size(); ++index) {
				EXPECT_TRUE(
					world.commitSegment(frame, chain[index], chain[index + 1], "Wood", "Standard", kInvalidFoundation, placementOrder).ok()
				);
			}
		}
	};

	/// Every snap of a world as the tools ask it, in one frame, of the world as it is when asked.
	class WorldSnaps {
	  public:
		WorldSnaps(const assets::SnappingConfig& snapping, const ConstructionWorld& world, const world::Frame& frame)
			: snapping_(&snapping),
			  world_(&world),
			  frame_(frame) {}
		WorldSnaps(const assets::SnappingConfig&& snapping, const ConstructionWorld& world, const world::Frame& frame) = delete;

		[[nodiscard]] SnapResult snap(const std::vector<Vec2>& points, Vec2 cursor, const SnapInput& input) const {
			const SnapShapes shapes = foundationSnapShapes(*world_, frame_);
			return SnapEngine(*snapping_, shapes).snap(points, cursor, input);
		}
		[[nodiscard]] SnapResult snapWall(const std::vector<Vec2>& points, Vec2 cursor, const SnapInput& input) const {
			const SnapShapes shapes = foundationSnapShapes(*world_, frame_);
			return SnapEngine(*snapping_, shapes).snapWall(*world_, points, cursor, input);
		}
		[[nodiscard]] OpeningSnap snapOpening(Vec2 cursor, float openingWidthMeters) const {
			return construction::snapOpening(*world_, frame_, *snapping_, cursor, openingWidthMeters);
		}

	  private:
		const assets::SnappingConfig* snapping_;
		const ConstructionWorld*	  world_;
		world::Frame				  frame_;
	};

	/// The guide study a snap reads, for asserting what a stage decided.
	inline snap_guides::GuideStudy studyGuides(
		const assets::SnappingConfig& snapping,
		const ConstructionWorld&	  world,
		const std::vector<Vec2>&	  points,
		Vec2						  cursor,
		const DrawingAids&			  aids,
		snap_guides::SnapTool		  tool = snap_guides::SnapTool::Foundation
	) {
		const SnapShapes				shapes = foundationSnapShapes(world, landingFrame());
		const snap_guides::GuideContext context{
			.snapping = &snapping,
			.shapes = &shapes,
			.walls = &world,
			.points = &points,
			.cursor = {static_cast<double>(cursor.x), static_cast<double>(cursor.y)},
			.aids = aids,
			.tool = tool,
			.wallHalfThicknessMm = tool == snap_guides::SnapTool::Wall ? kWallHalfThicknessMm : 0,
		};
		snap_guides::GuideStudy study;
		snap_guides::studyGuides(context, study);
		return study;
	}

} // namespace construction::snap_test
