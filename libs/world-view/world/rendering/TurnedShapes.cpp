#include "world/rendering/TurnedShapes.h"

#include <assets/TurnQuanta.h>
#include <utils/WorldHash.h>
#include <world/camera/WorldCamera.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace worldview {

	namespace {

		class Turner {
		  public:
			explicit Turner(std::uint32_t turnQuanta)
				: turn(static_cast<double>(turnQuanta) * 2.0 * std::numbers::pi / static_cast<double>(assets::kTurnQuantaPerTurn)) {}

			void operator()(geometry::Vec2i64& point) const {
				point = direction(point);
			}
			void operator()(geometry::Ring& ring) const {
				for (geometry::Vec2i64& point : ring) {
					(*this)(point);
				}
			}
			[[nodiscard]] geometry::Vec2i64 direction(const geometry::Vec2i64& run) const {
				const glm::dvec2 turned = turn.toView(glm::dvec2(static_cast<double>(run.x), static_cast<double>(run.y)));
				return {std::llround(turned.x), std::llround(turned.y)};
			}

		  private:
			world::ViewTurn turn;
		};

	} // namespace

	construction::WallGraphShape turnedShape(const construction::WallGraphShape& shape, std::uint32_t turnQuanta) {
		construction::WallGraphShape turned = shape;
		if (turnQuanta == 0) {
			return turned;
		}
		const Turner turn(turnQuanta);
		turn(turned.origin);
		for (geometry::WallSegment& segment : turned.geometrySegments) {
			turn(segment.a);
			turn(segment.b);
		}
		std::ranges::for_each(turned.bands.bands, turn);
		std::ranges::for_each(turned.bands.junctions, turn);
		for (std::vector<geometry::Vec2i64>& vertices : turned.bands.junctionVertices) {
			std::ranges::for_each(vertices, turn);
		}
		std::ranges::for_each(turned.bands.brokenJunctions, turn);
		for (geometry::WallFill& fill : turned.fills) {
			turn(fill.ring);
		}
		for (construction::WallSeamEnd& end : turned.seamEnds) {
			turn(end.reachTo);
		}
		for (construction::WallNotchSpec& notch : turned.notches) {
			turn(notch.from);
			turn(notch.to);
		}
		// The outline is taken of the turned walls, as wallGraphShapes takes it, so it and the views' regions, cut from the
		// same walls, meet to the millimetre.
		turned.footprint = geometry::wallPiecesAndOutline(turned.geometrySegments, {}, turned.bands, turned.fills).outline;
		turned.footprintHash = foundation::hashCombine(shape.footprintHash, turnQuanta);
		turned.shapeHash = foundation::hashCombine(shape.shapeHash, turnQuanta);
		return turned;
	}

	construction::FloorGroup turnedShape(const construction::FloorGroup& shape, std::uint32_t turnQuanta) {
		construction::FloorGroup turned = shape;
		if (turnQuanta == 0) {
			return turned;
		}
		const Turner turn(turnQuanta);
		turn(turned.origin);
		for (construction::FloorMember& member : turned.members) {
			turn(member.ring);
			std::ranges::for_each(member.holes, turn);
			// Drawn out first: a direction is a run of the outline, and a short one would turn by whole millimetres.
			constexpr std::int64_t kDrawnOut = 1000;
			member.floorDirection = turn.direction(member.floorDirection * kDrawnOut);
		}
		for (geometry::RegionPolygon& piece : turned.floor) {
			turn(piece.outer);
			std::ranges::for_each(piece.holes, turn);
		}
		for (std::array<geometry::Vec2i64, 2>& seam : turned.seams) {
			std::ranges::for_each(seam, turn);
		}
		for (geometry::RegionPolygon& neighbour : turned.neighbours) {
			turn(neighbour.outer);
			std::ranges::for_each(neighbour.holes, turn);
		}
		turned.shapeHash = foundation::hashCombine(shape.shapeHash, turnQuanta);
		return turned;
	}

} // namespace worldview
