#pragma once

// Where the pointer is for the game scene, on the world, on the interface, or outside the
// window, and what the scene does with a press or release for the drawing tools. The pointer
// and the world are in the window's logical pixels; the interface lays out in ui px, each
// `uiScale` logical pixels (the Interface size), so its hit test takes the pointer divided by
// the scale. The one place that division happens for world input.

#include <sitka/input/InputTypes.h>

#include <glm/vec2.hpp>

#include <functional>
#include <optional>

namespace world_sim {

	enum class ToolKind;

	enum class PointerTarget {
		World,
		Interface,
		OutsideWindow,
	};

	/// `windowPointer` in logical pixels, the window `windowWidth` by `windowHeight` of them;
	/// `interfaceHit` answers whether a point in ui px lies on the interface.
	[[nodiscard]] PointerTarget pointerTarget(
		glm::vec2									  windowPointer,
		int											  windowWidth,
		int											  windowHeight,
		float										  uiScale,
		const std::function<bool(glm::vec2 uiPoint)>& interfaceHit
	);

	/// The window as the game scene's events tell it, one event at a time, so a release is judged by
	/// the events before it and not by the frame's end: whether the pointer is in the window
	/// (PointerEnter, PointerLeave) and whether the window has the focus (FocusGained, FocusLost).
	/// No event is dispatched while the app is paused, so a FocusGained can be lost; a key pressed, a
	/// character typed, or a button pressed reaches only a focused window, so each proves the focus.
	struct WindowPresence {
		bool pointerInWindow = false;
		bool windowFocused = true; // no event comes when the window opens

		void observe(sitka::InputEvent::Type type);

		/// Each frame starts from the frame's snapshot, which is the window system's word at the frame's
		/// end; it recovers an enter or a leave that was never dispatched because the app was paused.
		void syncPointer(bool snapshotPointerInWindow);
	};

	/// Whether the drawing tools follow the pointer: it is in the window (`pointerInWindow`, the
	/// window system's word, and `target` inside the window's bounds) and the window has the focus.
	/// A background launch's window opens unfocused and is driven by injected input, so there the
	/// focus does not count.
	[[nodiscard]] bool pointerWithTool(PointerTarget target, bool pointerInWindow, bool windowFocused, bool backgroundLaunch);

	/// Whether the drawing tool on takes the ground under the pointer: on the world, and under the interface too while a
	/// stroke is held, so that the brush doesn't jump past what it went under.
	[[nodiscard]] bool toolReachesGround(PointerTarget target, bool strokeHeld);

	/// What reaches the game scene: a button pressed or released over the window (handleEvent),
	/// or a frame with the left button up (update(), which also sees a release the interface
	/// took and a button let go while the window had no focus).
	enum class PointerInput {
		Press,
		Release,
		LeftButtonUpThisFrame,
	};

	/// What the game scene does with it, for the tool on (a drawing tool or an order tool).
	enum class PointerAction {
		DeliverPress, // the tool's press: DrawingSystem::handlePress, OrderTool::press
		DeliverClick, // the tool's release: DrawingSystem::handleClick, OrderTool::release
		CancelPress,  // DrawingSystem::cancelPress, OrderTool::cancelPress
		EndStroke,	  // the brush is lifted off the world: DrawingSystem::releaseStroke
		RightClick,	  // DrawingSystem::rightClick; an order tool is left
		Ignore,		  // nothing takes it
		PassOn,		  // no tool is on: placement or selection takes the release
	};

	/// How a tool takes the pointer: a gesture tool (the Rectangle drawing tool, the order tools) takes a left press
	/// and its release as one RectangleGesture; the Paint tool takes them as a stroke, which ends wherever the button
	/// comes up, unless the window lost the focus first, which drops it; any other tool takes its releases as clicks.
	enum class ToolPointer {
		Clicks,
		Gesture,
		Stroke,
	};

	/// How the drawing tool `drawingTool` takes the pointer; none with no drawing tool on.
	[[nodiscard]] std::optional<ToolPointer> toolPointer(std::optional<ToolKind> drawingTool);

	/// The tools' routing. A gesture tool and the Paint tool alone take a press, a left one on the
	/// world; a left release off the world, or a frame with the left button up while a press waits,
	/// cancels a gesture's press and ends a stroke. Any tool takes a left release on the world as a click, and a right release as a
	/// right-click. A press or a left release while the pointer is not with the tool
	/// (pointerWithTool) places nothing. `tool` is how the tool on takes the pointer, if one is on.
	[[nodiscard]] PointerAction toolPointerAction(
		PointerInput			   input,
		sitka::MouseButton		   button,
		PointerTarget			   target,
		bool					   withTool,
		std::optional<ToolPointer> tool,
		bool					   pressPending
	);

	/// A left release, by the app's clock (seconds) and where it was (logical pixels).
	struct PointerRelease {
		double	  timeSeconds = 0.0;
		glm::vec2 position{};
	};

	/// How close two left releases are to make a double-click (snapping.xml): in time, and in
	/// straight-line distance in logical pixels, each limit inclusive.
	struct DoubleClickLimits {
		double seconds = 0.0;
		float  pixels = 0.0F;
	};

	/// Whether `release` is the second click of a double-click: within `limits` of `previous`.
	/// With no previous release, it is not.
	[[nodiscard]] bool secondClickOfDoubleClick(
		const std::optional<PointerRelease>& previous, const PointerRelease& release, const DoubleClickLimits& limits
	);

	/// What a left release on the world does with a drawing tool on (WallDoubleClick::release).
	enum class ReleaseAction {
		Click,	  // DrawingSystem::handleClick
		EndChain, // the second click of a wall double-click: it places nothing, DrawingSystem::finishChain
	};

	/// The wall tool's double-click: the last left release it was handed, the first click of a
	/// possible pair. GameScene keeps one and forgets it wherever the chain ends or the pointer's
	/// continuity breaks (Backspace, Enter, Esc, a right-click, a tool starting or ending, a pause).
	class WallDoubleClick {
	  public:
		/// A left release on the world with `tool` on. With the wall tool, the second click of a
		/// double-click ends the chain, as Enter does, and consumes the pair, so a third release is a
		/// first click again; any other release is a click, remembered as the first of a pair. Under
		/// any other tool a release is a click and remembers nothing.
		[[nodiscard]] ReleaseAction release(const PointerRelease& release, ToolKind tool, const DoubleClickLimits& limits);

		/// The next release is a first click.
		void forget() { lastRelease.reset(); }

	  private:
		std::optional<PointerRelease> lastRelease;
	};

} // namespace world_sim
