#include "RectangleSnap.h"

#include "SnapEngine.h"
#include "SnapGuidesDetail.h"

#include <assets/ConstructionRegistry.h>
#include <core/Vec2i64.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace construction {

	namespace {

		constexpr double kMinimumSideMeters = 0.001;

		// The offset's length rounded half up to the increment, its sign kept.
		double roundedSide(double offset, double increment) {
			return (offset < 0.0 ? -1.0 : 1.0) * snap_guides::roundHalfUp(std::abs(offset) / increment) * increment;
		}

		// A side to the millimetre without trailing zeros: "4", "3.5", "0.125". A value
		// exactly halfway between two millimetres (a multiple of 1/16 m that is odd) rounds
		// up, as the prototype's toFixed does; printf would round it to even.
		std::string trimmedMetres(double meters) {
			double rounded = meters;
			const double sixteenths = meters * 16.0;
			if (sixteenths == std::floor(sixteenths) && std::fmod(sixteenths, 2.0) == 1.0) {
				rounded = std::floor(meters * 1000.0 + 0.5) / 1000.0;
			}
			char buffer[48];
			std::snprintf(buffer, sizeof(buffer), "%.3f", rounded);
			std::string text = buffer;
			while (text.back() == '0') {
				text.pop_back();
			}
			if (text.back() == '.') {
				text.pop_back();
			}
			return text + " m";
		}

	} // namespace

	RectangleCornerSnap snapRectangleCorner(
		const ConstructionWorld&		  world,
		const assets::SnappingConfig&	  snapping,
		const DrawingAids&				  aids,
		::Foundation::Vec2				  cursor,
		std::optional<::Foundation::Vec2> firstCorner,
		bool							  freeform
	) {
		if (freeform) {
			return {cursor, RectangleSnapKind::None};
		}
		// The freeform tool's own queries and radii, so both tools land on existing geometry alike, an
		// exact tie included (the last of the equal hits).
		if (const auto corner = nearestFoundationCorner(world, cursor, snapping.vertexSnapRadiusMeters)) {
			return {corner->point, RectangleSnapKind::Vertex};
		}
		if (const auto edge = nearestFoundationEdge(world, cursor, snapping.edgeSnapRadiusMeters)) {
			return {edge->point, RectangleSnapKind::Edge};
		}
		const double increment = static_cast<double>(snapping.lengthIncrementMeters);
		if (!firstCorner || !aids.roundLengths || increment <= 0.0) {
			return {cursor, RectangleSnapKind::None};
		}
		const double startX = firstCorner->x;
		const double startY = firstCorner->y;
		return {
			{static_cast<float>(startX + roundedSide(cursor.x - startX, increment)),
			 static_cast<float>(startY + roundedSide(cursor.y - startY, increment))},
			RectangleSnapKind::Rounded
		};
	}

	std::optional<RectangleShape> rectangleFromCorners(::Foundation::Vec2 firstCorner, ::Foundation::Vec2 secondCorner) {
		const double width = std::abs(static_cast<double>(secondCorner.x) - static_cast<double>(firstCorner.x));
		const double depth = std::abs(static_cast<double>(secondCorner.y) - static_cast<double>(firstCorner.y));
		if (!(width > kMinimumSideMeters && depth > kMinimumSideMeters)) {
			return std::nullopt;
		}
		const float left = std::min(firstCorner.x, secondCorner.x);
		const float right = std::max(firstCorner.x, secondCorner.x);
		const float bottom = std::min(firstCorner.y, secondCorner.y);
		const float top = std::max(firstCorner.y, secondCorner.y);

		RectangleShape shape;
		shape.ring = {
			geometry::quantize({left, bottom}),
			geometry::quantize({right, bottom}),
			geometry::quantize({right, top}),
			geometry::quantize({left, top}),
		};
		shape.widthMeters = static_cast<float>(width);
		shape.depthMeters = static_cast<float>(depth);
		shape.label = trimmedMetres(width) + " x " + trimmedMetres(depth);
		return shape;
	}

} // namespace construction
