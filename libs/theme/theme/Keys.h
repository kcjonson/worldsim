#pragma once

// One key of an InputSnapshot: theme::key(frame.input, sitka::Key::Escape).pressed().

#include <sitka/input/InputTypes.h>

#include <cstddef>

namespace theme {

	inline const sitka::ButtonState& key(const sitka::InputSnapshot& input, sitka::Key which) {
		return input.keys.at(static_cast<std::size_t>(which));
	}

} // namespace theme
