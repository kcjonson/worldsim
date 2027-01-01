#include "WorldPointer.h"

#include "scenes/game/world/construction/DrawingSystem.h"

#include <cmath>

namespace world_sim {

	PointerTarget pointerTarget(
		glm::vec2									  windowPointer,
		int											  windowWidth,
		int											  windowHeight,
		float										  uiScale,
		const std::function<bool(glm::vec2 uiPoint)>& interfaceHit
	) {
		if (windowPointer.x < 0.0F || windowPointer.y < 0.0F || windowPointer.x >= static_cast<float>(windowWidth) ||
			windowPointer.y >= static_cast<float>(windowHeight)) {
			return PointerTarget::OutsideWindow;
		}
		return interfaceHit(windowPointer / uiScale) ? PointerTarget::Interface : PointerTarget::World;
	}

	void WindowPresence::observe(sitka::InputEvent::Type type) {
		using Type = sitka::InputEvent::Type;
		switch (type) {
			case Type::PointerEnter:
				pointerInWindow = true;
				break;
			case Type::PointerLeave:
				pointerInWindow = false;
				break;
			case Type::FocusGained:
			case Type::KeyDown:
			case Type::Char:
			case Type::PointerDown:
				windowFocused = true;
				break;
			case Type::FocusLost:
				windowFocused = false;
				break;
			default:
				break;
		}
	}

	void WindowPresence::syncPointer(bool snapshotPointerInWindow) {
		pointerInWindow = snapshotPointerInWindow;
	}

	bool pointerWithTool(PointerTarget target, bool pointerInWindow, bool windowFocused, bool backgroundLaunch) {
		return pointerInWindow && target != PointerTarget::OutsideWindow && (windowFocused || backgroundLaunch);
	}

	bool toolReachesGround(PointerTarget target, bool strokeHeld) {
		return target == PointerTarget::World || (strokeHeld && target == PointerTarget::Interface);
	}

	std::optional<ToolPointer> toolPointer(std::optional<ToolKind> drawingTool) {
		if (!drawingTool) {
			return std::nullopt;
		}
		switch (*drawingTool) {
			case ToolKind::Rectangle:
				return ToolPointer::Gesture;
			case ToolKind::Paint:
				return ToolPointer::Stroke;
			case ToolKind::Freeform:
			case ToolKind::Modify:
			case ToolKind::Wall:
			case ToolKind::Opening:
				return ToolPointer::Clicks;
		}
		return ToolPointer::Clicks;
	}

	PointerAction toolPointerAction(
		PointerInput			   input,
		sitka::MouseButton		   button,
		PointerTarget			   target,
		bool					   withTool,
		std::optional<ToolPointer> tool,
		bool					   pressPending
	) {
		const bool			takesPress = tool == ToolPointer::Gesture || tool == ToolPointer::Stroke;
		const PointerAction offWorldEnd = tool == ToolPointer::Stroke ? PointerAction::EndStroke : PointerAction::CancelPress;
		const bool			onWorld = withTool && target == PointerTarget::World;
		switch (input) {
			case PointerInput::Press:
				return takesPress && button == sitka::MouseButton::Left && onWorld ? PointerAction::DeliverPress : PointerAction::Ignore;
			case PointerInput::LeftButtonUpThisFrame:
				return pressPending ? offWorldEnd : PointerAction::Ignore;
			case PointerInput::Release:
				if (!tool) {
					return PointerAction::PassOn;
				}
				if (button == sitka::MouseButton::Right) {
					return PointerAction::RightClick;
				}
				if (button != sitka::MouseButton::Left) {
					return PointerAction::Ignore;
				}
				if (onWorld) {
					return PointerAction::DeliverClick;
				}
				return takesPress ? offWorldEnd : PointerAction::Ignore;
		}
		return PointerAction::Ignore;
	}

	bool secondClickOfDoubleClick(
		const std::optional<PointerRelease>& previous, const PointerRelease& release, const DoubleClickLimits& limits
	) {
		if (!previous) {
			return false;
		}
		const glm::vec2 offset = release.position - previous->position;
		return release.timeSeconds - previous->timeSeconds <= limits.seconds && std::hypot(offset.x, offset.y) <= limits.pixels;
	}

	ReleaseAction WallDoubleClick::release(const PointerRelease& release, ToolKind tool, const DoubleClickLimits& limits) {
		if (tool != ToolKind::Wall) {
			forget();
			return ReleaseAction::Click;
		}
		if (secondClickOfDoubleClick(lastRelease, release, limits)) {
			forget();
			return ReleaseAction::EndChain;
		}
		lastRelease = release;
		return ReleaseAction::Click;
	}

} // namespace world_sim
