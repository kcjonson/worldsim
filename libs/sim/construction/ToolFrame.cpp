#include "ToolFrame.h"

#include <ecs/EntityPosition.h>


namespace construction {

	namespace {

		constexpr double kPerMeter = static_cast<double>(geometry::kMillimetersPerMeter);

	} // namespace

	ToolFrame::ToolFrame(world::Frame frame)
		: frame_(frame),
		  anchorStored_(ecs::playFrameMillimeters(frame.point(geometry::Vec2i64{0, 0}))) {}

	ToolFrame ToolFrame::at(world::WorldPoint subject) {
		return ToolFrame(world::Frame::at(subject));
	}

	geometry::Vec2d ToolFrame::meters(const geometry::Vec2i64& stored) const {
		const geometry::Vec2i64 millimeters = local(stored);
		return {static_cast<double>(millimeters.x) / kPerMeter, static_cast<double>(millimeters.y) / kPerMeter};
	}

	::cedar::Vec2 ToolFrame::metersFloat(const geometry::Vec2i64& stored) const {
		const geometry::Vec2d exact = meters(stored);
		return {static_cast<float>(exact.x), static_cast<float>(exact.y)};
	}

	std::vector<::cedar::Vec2> ToolFrame::metersFloat(const geometry::Ring& stored) const {
		std::vector<::cedar::Vec2> result;
		result.reserve(stored.size());
		for (const geometry::Vec2i64& vertex : stored) {
			result.push_back(metersFloat(vertex));
		}
		return result;
	}

	geometry::Vec2i64 ToolFrame::stored(::cedar::Vec2 frameMeters) const {
		return stored(geometry::Vec2d{static_cast<double>(frameMeters.x), static_cast<double>(frameMeters.y)});
	}

	geometry::Vec2i64 ToolFrame::stored(geometry::Vec2d frameMeters) const {
		return stored(geometry::Vec2i64{geometry::roundHalfUp(frameMeters.x * kPerMeter), geometry::roundHalfUp(frameMeters.y * kPerMeter)});
	}

	geometry::Vec2d ToolFrame::storedMillimeters(::cedar::Vec2 frameMeters) const {
		return {
			static_cast<double>(frameMeters.x) * kPerMeter + static_cast<double>(anchorStored_.x),
			static_cast<double>(frameMeters.y) * kPerMeter + static_cast<double>(anchorStored_.y),
		};
	}

	geometry::Ring ToolFrame::stored(const std::vector<::cedar::Vec2>& frameMeters) const {
		geometry::Ring result;
		result.reserve(frameMeters.size());
		for (const ::cedar::Vec2& vertex : frameMeters) {
			result.push_back(stored(vertex));
		}
		return result;
	}

	::cedar::Vec2 ToolFrame::meters(world::WorldPoint point) const {
		const glm::vec2 inFrame = frame_.meters(point);
		return {inFrame.x, inFrame.y};
	}

} // namespace construction
