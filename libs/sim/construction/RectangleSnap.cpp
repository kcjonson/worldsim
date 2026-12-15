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

		constexpr std::int64_t kMinimumSideMillimeters = 1;

		// The offset's length rounded half up to the increment, its sign kept.
		double roundedSide(double offset, double increment) {
			return (offset < 0.0 ? -1.0 : 1.0) * static_cast<double>(geometry::roundHalfUp(std::abs(offset) / increment)) * increment;
		}

		// A side in metres without trailing zeros: "4", "3.5", "0.125".
		std::string trimmedMetres(std::int64_t millimeters) {
			char buffer[48];
			std::snprintf(
				buffer,
				sizeof(buffer),
				"%lld.%03lld",
				static_cast<long long>(millimeters / geometry::kMillimetersPerMeter),
				static_cast<long long>(millimeters % geometry::kMillimetersPerMeter)
			);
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
		const ToolFrame&				  frame,
		const assets::SnappingConfig&	  snapping,
		const DrawingAids&				  aids,
		::cedar::Vec2				  cursor,
		std::optional<geometry::Vec2i64>  firstCorner,
		bool							  freeform
	) {
		const auto placedAt = [&frame](const geometry::Vec2i64& placed, RectangleSnapKind kind) {
			return RectangleCornerSnap{.point = frame.metersFloat(placed), .kind = kind, .placed = placed};
		};
		if (freeform) {
			return placedAt(frame.stored(cursor), RectangleSnapKind::None);
		}
		// The freeform tool's own queries and radii, so both tools land on existing geometry alike, an
		// exact tie included (the last of the equal hits).
		if (const auto corner = nearestFoundationCorner(world, frame, cursor, snapping.vertexSnapRadiusMeters)) {
			return placedAt(corner->corner, RectangleSnapKind::Vertex);
		}
		if (const auto edge = nearestFoundationEdge(world, frame, cursor, snapping.edgeSnapRadiusMeters)) {
			return placedAt(world::rounded(edge->foot.from, edge->foot.offsetMillimeters), RectangleSnapKind::Edge);
		}
		const double increment = static_cast<double>(snapping.lengthIncrementMeters);
		if (!firstCorner || !aids.roundLengths || increment <= 0.0) {
			return placedAt(frame.stored(cursor), RectangleSnapKind::None);
		}
		const geometry::Vec2d sides =
			(geometry::Vec2d{cursor.x, cursor.y} - frame.meters(*firstCorner)) * static_cast<double>(geometry::kMillimetersPerMeter);
		const double		  incrementMillimeters = increment * static_cast<double>(geometry::kMillimetersPerMeter);
		return placedAt(
			world::rounded(*firstCorner, {roundedSide(sides.x, incrementMillimeters), roundedSide(sides.y, incrementMillimeters)}),
			RectangleSnapKind::Rounded
		);
	}

	std::optional<RectangleShape> rectangleFromCorners(const geometry::Vec2i64& firstCorner, const geometry::Vec2i64& secondCorner) {
		const std::int64_t width = std::abs(secondCorner.x - firstCorner.x);
		const std::int64_t depth = std::abs(secondCorner.y - firstCorner.y);
		if (width <= kMinimumSideMillimeters || depth <= kMinimumSideMillimeters) {
			return std::nullopt;
		}
		const std::int64_t left = std::min(firstCorner.x, secondCorner.x);
		const std::int64_t right = std::max(firstCorner.x, secondCorner.x);
		const std::int64_t bottom = std::min(firstCorner.y, secondCorner.y);
		const std::int64_t top = std::max(firstCorner.y, secondCorner.y);

		RectangleShape shape;
		shape.ring = {{left, bottom}, {right, bottom}, {right, top}, {left, top}};
		shape.widthMeters = static_cast<float>(static_cast<double>(width) / static_cast<double>(geometry::kMillimetersPerMeter));
		shape.depthMeters = static_cast<float>(static_cast<double>(depth) / static_cast<double>(geometry::kMillimetersPerMeter));
		shape.label = trimmedMetres(width) + " x " + trimmedMetres(depth);
		return shape;
	}

} // namespace construction
