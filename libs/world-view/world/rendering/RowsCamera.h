#pragma once

// Where what is measured along a field's rows (fields::RowAxes) is in a frame, and the camera to draw it with.

#include <assets/placement/RenderFrame.h>
#include <cedar/primitives/WorldCamera.h>
#include <core/Vec2i64.h>
#include <fields/RowAxes.h>

#include <glm/vec2.hpp>

#include <optional>

namespace worldview {

	/// Where the rows run in their own frame, from its east toward its south.
	[[nodiscard]] double rowRadians(const fields::RowAxes& rows);

	struct RowsInView {
		glm::vec2					   origin{0.0F}; // in the frame drawn
		cedar::Primitives::WorldCamera camera;
	};

	/// For a mesh in metres along `rows` and across them from `origin`, or nullopt when nothing within `reachMeters` of there
	/// is in view.
	[[nodiscard]] std::optional<RowsInView>
	rowsInView(const fields::RowAxes& rows, const geometry::Vec2i64& origin, float reachMeters, const assets::RenderFrame& frame);

} // namespace worldview
