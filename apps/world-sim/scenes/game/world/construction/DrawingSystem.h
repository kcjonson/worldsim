#pragma once

// DrawingSystem - foundation AND wall drawing tools for the construction system.
//
// Sibling of PlacementSystem (building-construction D11). Owns the structure
// tools' state machines, the SnapEngine and ConstructionValidator (both engine
// pure-logic), and the app-level ConstructionWorld topology store. An area is drawn
// in frame meters; on close its ring, in whole millimetres, goes to the AreaTarget being
// drawn, a foundation's or a field's, which judges and commits it (AreaTarget.h).
//
// The tools share the one state machine, selected by activeTool_:
//   Freeform:   a CLOSED polygon. snap() / AreaTarget::judgePoint / shapeRefusal /
//     commit. Origin-close commits, and so does a point back on the edge of the
//     area the first point is on (closeOnEdge).
//   Rectangle:  two opposite corners, by two clicks or a press-drag-release.
//     snapRectangleCorner / rectangleFromCorners, then the polygon's close checks and
//     commit on the rectangle's ring.
//   Paint:      the ground a brush passes over while the button is held (geometry::PaintedArea),
//     for the uses that offer it (AreaTarget::paintPointLimit). It takes no snap; the release
//     commits the outline the preview shows.
//   Modify:     a change to one existing area, drawn in Freeform. An open
//     chain from the target's edge or a hole's of it, outside it (an addition) or inside it (a cut,
//     with Ctrl held or the strip's toggle); AreaModify::judgeChainPoint per point, and the
//     point landing on that edge again commits with the judgeChain result the
//     move already holds.
//   Wall:       a polyline chain on a single host foundation
//     (building-construction Walls). snapWall() / validateWallPoint /
//     commitWallSegments: each consecutive pair's span checks and commit, then the
//     clearance and the seam rule on the whole chain. The chain ends
//     on right-click / Esc / Enter, or on a point that lands on its first point
//     (closesWallChain), which closes the loop. The host foundation is the
//     one the FIRST point lands on; later points that leave it are rejected.
//
// Input order in GameScene is GameUI -> DrawingSystem -> PlacementSystem ->
// SelectionSystem: while drawing, this consumes clicks before placement/
// selection get them (GameUI still gets first dibs).
//
// Rendering here is INTERIM: it draws the in-progress preview AND committed
// foundations, unbuilt walls, and their openings via Primitives so the tools are verifiable end to
// end; built walls draw with height in the wall views, among the uprights (EntityRenderer::render). C6 replaces
// committed-foundation rendering with the baked element-emitter + progress prefix. The two halves
// draw in different world layers (see world-depth-sorting.md): renderCommitted
// is the flat ground sub-layer between terrain and the entity pass, so every
// entity paints over a building; renderPreview rides above the entities with
// the other cursor ghosts.

#include "CommittedGeometryCache.h"
#include "DrawingFeedback.h"
#include "FieldGeometryCache.h"
#include "FieldTarget.h"
#include "FoundationTarget.h"
#include "RowDirection.h"
#include "scenes/game/world/RectangleGesture.h"

#include <construction/ConstructionValidator.h>
#include <construction/ConstructionWorld.h>
#include <construction/SnapEngine.h>
#include <construction/SnapShapes.h>

#include <boolean/PaintedArea.h>
#include <cedar/graphics/Color.h>
#include <cedar/math/Types.h>
#include <cedar/vector/Types.h>
#include <ecs/EntityID.h>
#include <ecs/World.h>
#include <polygon/ChainSplice.h>
#include <world/camera/WorldCamera.h>
#include <world/coordinates/Frame.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace assets {
	struct ThicknessPreset;
	struct OpeningTypeDef;
	struct PreviewStyle;
} // namespace assets

namespace ecs {
	class NavigationSystem;
	class PlayerVisibilitySystem;
} // namespace ecs

namespace world_sim {

	/// Drawing tool state. Idle when no tool is on; Drawing while collecting
	/// points. There is no separate "armed but no points" state: activation enters
	/// Drawing with an empty point list, the first click places the origin.
	enum class DrawingState {
		Idle,
		Drawing,
	};

	/// Which structure tool is active while Drawing.
	enum class ToolKind {
		Rectangle, // an area by two opposite corners (D13)
		Paint,	   // an area as the ground a brush passes over
		Freeform,  // an area as a polygon, point by point
		Modify,	   // an existing area: an addition, or a cut
		Wall,
		Opening,
	};

	/// Live status of the in-progress shape, surfaced to the config strip.
	struct DrawingStatus {
		bool						  active = false;		  // tool is on (config strip visible)
		bool						  wall = false;			  // true while the wall tool is active (config strip shows presets)
		// True while the opening tool is active: the config strip shows the type and its thickness presets.
		bool								  opening = false;
		bool								  modify = false;		  // true while Modify is on (material locked to the target's)
		bool								  modifySubtract = false; // Modify: the next commit cuts (Ctrl held, or the toggle on Subtract)
		bool								  subtractToggle = false; // Modify: the strip's Add and Subtract toggle on Subtract
		bool								  finishesOnEdge = false; // Freeform: the click finishes the shape on the edge it started on
		std::optional<assets::DrawingMode>	  mode;					  // the area tool while one is on (the strip's picker)
		bool								  offersPaint = false;	  // an area tool: what it draws can be painted
		geometry::BrushShape				  brushShape = geometry::BrushShape::Circle;
		float								  brushWidthMeters = 0.0F;
		AreaUse							   use = AreaUse::Foundation; // what an area tool draws
		std::optional<std::int32_t>		   rowMillidegrees;			  // which way its rows run, for a use that has them, once there is a shape
		int							  pointCount = 0;
		float areaSquareMeters = 0.0F; // the shape's area: the closed polygon (0 until >= 3 pts), the pending rectangle, Modify's outline
		float areaDeltaSquareMeters = 0.0F;		  // Modify: the outline the commit would leave minus the target's current area
		std::string modifyTakes;				  // Modify: what the cut the click would commit cancels (cutTakesText), empty when nothing
		std::string clears;						  // a field: what the shape so far would clear (leftText), empty when nothing or not known
		bool		valid = true;				  // current cursor placement / shape validity
		std::string message;					  // validity reason (empty when valid)
		std::string material;					  // active material name

		// Wall readouts (meaningful only when wall == true).
		std::string thicknessPreset;			// active preset name (Light/Standard/Heavy)
		float		segmentLengthMeters = 0.0F; // length of the rubber-band segment
		float		totalLengthMeters = 0.0F;	// summed length of the committed chain so far
		uint32_t	wallCost = 0;				// materials the walls of the chain so far will need
		float		wallWork = 0.0F;			// work units of the chain so far

		// Opening readouts (meaningful only when opening == true).
		std::string openingType;			   // active opening type name (Door/Window)
		float		openingWidthMeters = 0.0F; // clear width of the active opening type
		std::string openingThickness;		   // active opening thickness preset name (Thin/Regular/Thick)
		// The thickness presets the wall under the pointer cannot take (construction::openingFitsWall);
		// empty off a wall. The strip offers the rest.
		std::vector<std::string> openingThicknessesRefused;
	};

	/// What the tool holds right now, as plain data for the dev state view (`what=drawing`). Built on
	/// request by DrawingSystem::snapshot(); nothing in the frame loop fills it. Every place in it is metres in
	/// `frame`, the tool's frame (DrawingSystem::toolFrame).
	struct DrawingSnapshot {
		/// What the pointer proposed on its last move: the snapped point and what placed it.
		struct Snap {
			cedar::Vec2					 point{0.0F, 0.0F};
			construction::SnapKind				 kind = construction::SnapKind::None;
			construction::RectangleSnapKind		 rectangleKind = construction::RectangleSnapKind::None; // the Rectangle tool's corner snap
			std::vector<construction::SnapGuide> guides;
			construction::LengthSnapKind		 lengthSnap = construction::LengthSnapKind::None;
			float								 lengthMeters = 0.0F;			// what the length step set; 0 when it set nothing
			std::optional<float>				 segmentLengthMeters;			// last placed point to the snapped point, whatever set it; none with no placed point
			std::size_t							 matchedEdgeCount = 0;
			std::vector<float>					 commonLengths;		 // the kept common lengths, best first
			bool								 closesShape = false; // the next click closes the shape (the Rectangle tool: commits it)
		};

		/// What the next click would do, as clickVerdict() reads it.
		struct Verdict {
			bool		valid = true;
			bool		proposed = true;
			std::string reason; // empty unless refused
		};

		/// The ground painted since the press.
		struct Stroke {
			std::size_t points = 0;
			std::size_t holes = 0;
		};

		world::Frame									frame;
		std::optional<ToolKind>							tool;
		float											lengthIncrementMeters = 0.0F; // what Round lengths rounds to at the current zoom
		construction::FoundationId						modifyTarget = construction::kInvalidFoundation; // Modify only
		bool											modifySubtract = false;						   // Modify only: the next commit cuts
		std::string										openingType;								   // the opening tool only
		construction::FoundationId						wallHost = construction::kInvalidFoundation;   // the wall tool only
		bool											followingPointer = false;
		std::optional<cedar::Vec2>					pointer;			  // the pointer before any snap, while following it
		bool										pressPending = false; // the Rectangle or Paint tool saw a press and awaits its release
		std::optional<Stroke>						stroke;				  // the Paint tool, while the button is held
		std::vector<cedar::Vec2>					points;				  // placed (the Rectangle tool: its first corner)
		std::vector<cedar::Vec2>					rectangleCorners;	  // the pending rectangle, empty when none
		std::string										rectangleLabel;
		std::optional<Snap>								snap;		 // none while paused, and for the opening and Paint tools
		std::optional<construction::OpeningSnap>		openingSnap; // the opening tool, while following the pointer
		Verdict											verdict;
		DrawingStatus									status;
	};

	/// Whether the player may cancel removal `removal`: it exists, and no work has gone into taking its floor up.
	/// The removal's panel offers Cancel by it and DrawingSystem::cancelRemovalForPlayer refuses by it.
	[[nodiscard]] bool removalMayBeCancelled(
		const ecs::World& world, const construction::ConstructionWorld& constructionWorld, construction::RemovalId removal
	);

	/// Whether ordering the structure on `entity` down cancels it: a blueprint no build work has gone into leaves the
	/// topology as the order is given (ConstructionSystem::cancelBlueprint), so its panel's button reads Cancel. What was
	/// delivered to it lands at the site, and its entity goes, in the next update. A structure with work done is torn down
	/// as demolition work instead.
	[[nodiscard]] bool orderDownCancels(const ecs::World& world, ecs::EntityID entity);

	class DrawingSystem {
	  public:
		struct Callbacks {
			/// Show/hide the config strip (tool active state).
			std::function<void(bool)> onToolActive;
			/// Push a toast (title, message) for commit/reject feedback.
			std::function<void(const std::string&, const std::string&)> onToast;
			/// Floors that touched became one, and walls with them: what was selected may go by another id.
			std::function<void(const construction::Merged&)> onMerged;
		};

		struct Args {
			ecs::World*					world;
			world::WorldCamera*			camera;
			ecs::NavigationSystem*		navigation; // the ground gates (BuildableOnceCleared, foundations and walls); the dev verbs' too
			// The door and window ghost's color where it can go, every tool's where the shape
			// can't, and a matched length's label, from the scene's theme.
			cedar::Color validColor{};
			cedar::Color invalidColor{};
			cedar::Color accentColor{};
			Callbacks		  callbacks;
		};

		explicit DrawingSystem(const Args& args);
		// foundations_ and fields_ hold on to constructionWorld_.
		DrawingSystem(const DrawingSystem&) = delete;
		DrawingSystem& operator=(const DrawingSystem&) = delete;

		/// The fields there are, and every area drawn: fields can be drawn from here on, and no foundation overlaps one. Both
		/// outlive this. Needs the ecs world of Args.
		void setFields(fields::FieldStore& store, const construction::DrawnAreas& areas);

		// --- Tool lifecycle ---

		/// Draw `area` in `mode`. Enters Drawing. `area` outlives the tool.
		void activateAreaTool(AreaTarget& area, assets::DrawingMode mode);

		/// An area's menu entry (Build > Foundation, Zones > Field): draw `area` in
		/// `mode`, dropping any other tool's shape in progress, and make it the Drawing Settings'
		/// mode for that use, what its menu entry opens. With that tool already on, nothing
		/// changes and its shape in progress stays. Paint for an area that is never painted
		/// does nothing.
		void pickAreaTool(AreaTarget& area, assets::DrawingMode mode);

		/// The config strip's tool picker: pickAreaTool for the area being drawn.
		void pickMode(assets::DrawingMode mode) { pickAreaTool(*area_, mode); }

		/// An area tool left on with nothing placed switches to the mode the Drawing Settings
		/// now hold (a preset pressed over the paused game); one with a point or a pressed
		/// corner keeps its shape and its mode until that shape ends.
		void followModeSetting();

		/// Activate the wall tool (from the Build menu). Enters Drawing in wall mode.
		void activateWallTool();

		/// Activate the opening tool (from the Build menu). `openingType` is a config
		/// name ("Door"/"Window"); enters Drawing in opening mode. The material is the
		/// type's own material (v1: no separate material selector for openings).
		void activateOpeningTool(const std::string& openingType);

		/// Activate Modify on `target` (its info panel's Modify), in Freeform whatever the
		/// foundation mode setting, with the toggle back on Add. Each commit is one change;
		/// the tool stays on the target for the next.
		void activateModifyTool(construction::FoundationId target);

		/// The Paint tool's brush, kept in the Drawing Settings: a step larger or smaller, and its shape. Nothing while
		/// another tool is on or a stroke is held, whose brush stays as it was pressed. @return whether it changed, for
		/// the caller to keep.
		bool stepBrush(bool larger);
		bool pickBrushShape(geometry::BrushShape shape);

		/// The strip's Add and Subtract toggle, a click alternative to holding Ctrl. Session
		/// state, back on Add each time Modify starts. The click lands on the strip, where the
		/// pointer moves nothing, so the verdict at the last point on the world is judged again.
		void setSubtractToggle(bool subtract);

		/// Deactivate and discard any in-progress shape.
		void deactivate();

		/// How many times a mouse move has run the snap and the point validation rather
		/// than reusing the last frame's results. Tests read it to check the memo.
		[[nodiscard]] std::uint64_t snapEvaluationCount() const { return snapEvaluationCount_; }

		[[nodiscard]] bool isActive() const { return state_ == DrawingState::Drawing; }
		/// The frame the tool's points are measured in: anchored at the pointer's chunk while no gesture is in
		/// progress, held through one.
		[[nodiscard]] const world::Frame& toolFrame() const { return frame_; }
		/// The tool on, while one is.
		[[nodiscard]] std::optional<ToolKind> activeTool() const { return isActive() ? std::optional<ToolKind>(activeTool_) : std::nullopt; }
		/// What the area tools draw; the last one's while another tool is on.
		[[nodiscard]] AreaUse areaUse() const { return area_->use(); }
		[[nodiscard]] bool isWallTool() const { return activeTool_ == ToolKind::Wall; }
		[[nodiscard]] bool isRectangleTool() const { return isActive() && activeTool_ == ToolKind::Rectangle; }

		/// The key guide (architecture D15) collapsed to its chip: session state, open when the
		/// system is made, kept across tools, never saved.
		[[nodiscard]] bool keyGuideCollapsed() const { return keyGuideCollapsed_; }
		/// `?` or H, or a click on the chip.
		void toggleKeyGuide() { keyGuideCollapsed_ = !keyGuideCollapsed_; }

		// --- What the config strip picks ---

		/// Active wall thickness preset (Light/Standard/Heavy). The config strip
		/// sets it while the wall tool is active.
		void							 setActiveThicknessPreset(const std::string& preset) { activeThicknessPreset_ = preset; }

		/// Active door and window thickness preset (Thin/Regular/Thick): the config strip's pick, kept for
		/// the game whichever type the Build menu opens, and the registry's default until there is one.
		void							 setActiveOpeningThickness(const std::string& preset);
		[[nodiscard]] const std::string& activeOpeningThickness() const;

		// --- Input ---

		/// Update the snapped cursor + live validity from a mouse move. Resumes a paused tool.
		/// `freeform` is Alt held and `ctrl` Ctrl held; Modify reads Ctrl as a cut, and reads
		/// neither when both are held (AltGr).
		void handleMouseMove(float screenX, float screenY, int viewportW, int viewportH, bool freeform, bool ctrl = false);

		/// The pointer is not with the tool (outside the window, or the window without the
		/// focus): forget everything it proposed, so nothing follows it and the status strip
		/// refuses nothing, until the next handleMouseMove. Placed points, a waiting first
		/// corner, and a pending press stay. A tool starts paused, until its first move.
		void pause();

		/// Left click, on its release: add a snapped point, or commit if it closes the shape
		/// (foundation) / extends or closes the chain (wall). Ctrl held on the wall tool over a
		/// foundation edge triggers edge fill. In the Rectangle tool it ends the press
		/// handlePress began: a release more than doubleClickDistancePx from that press, or
		/// any release once a first corner was waiting before it, commits the rectangle when
		/// the two corners make one; a release that ends no press the tool saw does nothing.
		/// In the Paint tool it is releaseStroke.
		/// @return true if the click was consumed.
		bool handleClick(float screenX, float screenY, int viewportW, int viewportH, bool freeform, bool ctrl = false);

		/// Left press on the world. Rectangle tool: places the first corner when none is
		/// waiting, and remembers where the press was for the release. Paint tool: puts the
		/// brush down. @return true if the press was consumed (either tool is active).
		bool handlePress(float screenX, float screenY, int viewportW, int viewportH, bool freeform);

		/// Paint tool: the pointer went through here on its way to where the frame finds it, so a fast curve is
		/// painted as it was drawn.
		void paintTo(float screenX, float screenY, int viewportW, int viewportH);

		/// Paint tool: the view has zoomed, so the path is followed as closely as the screen now shows it.
		void followZoom();

		/// Paint tool: works out what is painted, and whether it may be placed, when either can have changed, and a few
		/// times a second. Once a frame, wherever the pointer is.
		void refreshStroke(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

		/// Paint tool: the button is up, wherever the pointer is. Commits the outline the preview shows, or says why
		/// not, and the brush is free again.
		void releaseStroke();

		/// Rectangle tool: a press the release of which will never reach the world (released
		/// over the interface or outside the window, or lost with the window's focus). Forgets
		/// the press and commits nothing; a first corner, the press's own included, waits for
		/// a later click. Paint tool: drops the stroke.
		void cancelPress();
		[[nodiscard]] bool hasPendingPress() const { return rectangleGesture_.pending() || stroke_.has_value(); }
		/// The left button is up, so no release of a press dropped under it is still to come. Once a frame while it is.
		void leftButtonUp() { cancelledPress_ = false; }
		[[nodiscard]] bool isPainting() const { return stroke_.has_value(); }

		/// Esc: cancel the in-progress shape (foundation) or finish the chain (wall,
		/// committing the segments). When nothing is in progress, exits the tool.
		/// @return true if it consumed the action.
		bool cancel();

		/// Right-click: as cancel(), except in the wall tool, where it ends the chain as
		/// finishChain() does (the placed segments become blueprints, a lone first point is
		/// dropped) and then leaves the tool. @return true if it consumed the action.
		bool rightClick();

		/// Enter / double-click: finish a wall chain (commit its segments); with one point or
		/// none, the chain is dropped and nothing is committed or toasted. No-op for the
		/// area tools (they close on origin-click instead). @return true if it consumed
		/// the action.
		bool finishChain();

		/// Backspace: remove the last placed point. @return true if a point was removed.
		bool removeLastPoint();

		/// Q (`direction` -1) or E (+1): turn the rows of the area being drawn. Taken while an area that has rows is drawn,
		/// and does nothing before there is a shape to have them. @return true when taken.
		bool turnRows(int direction, bool freeform);

		// --- Rendering (INTERIM, see file header) ---

		/// Which fields show their rows: `selected`, or all of them while one is being drawn. `turning` is what its handle
		/// holds one at.
		struct ShownRows {
			fields::FieldId				selected = fields::kInvalidField;
			std::optional<FieldRowTurn> turning;
		};

		/// Fields, and committed construction (foundations, walls, openings). Called between
		/// the terrain and entity passes: the flat ground sub-layer, below
		/// groundcover and every Y-sorted upright. Geometry comes from the
		/// version-keyed CommittedGeometryCache and is culled to the viewport, so
		/// per-frame cost scales with what is VISIBLE, not with the whole world.
		/// `drawnFlat` (ascending) is every segment of a wall graph whose view could not be built: those graphs draw
		/// as bare lines.
		void renderCommitted(int viewportW, int viewportH, std::span<const construction::SegmentId> drawnFlat, const ShownRows& shownRows);

		/// In-progress drawing feedback (preview polygon/chain, snap guides,
		/// opening ghost). Called after the entity pass, alongside the placement
		/// ghost, below UI. Its text is sized in ui px, `uiScale` logical px each.
		void renderPreview(int viewportWidth, int viewportHeight, float uiScale);

	  private:
		void renderFields(const world::VisibleGround& visible, float marginMeters, int viewportW, int viewportH, const ShownRows& shownRows);

		/// The row lines of the shape being drawn, over its fill; nothing for a use that has none.
		void renderRowPreview(int viewportW, int viewportH, cedar::Color color, int key);

		/// `lines`, metres in `frame` and `stripWidthMm` apart, but for those off the screen, and none where they would be
		/// closer together there than the Field style's least gap.
		void drawRowLines(
			const world::Frame&			frame,
			std::span<const RowLine>	lines,
			std::int64_t				stripWidthMm,
			cedar::Color				color,
			int							key,
			const world::VisibleGround& visible,
			int							viewportW,
			int							viewportH
		) const;

		/// Draw the centrelines of the wall graphs that have no wall view. Every other wall, built or blueprint,
		/// draws in the wall views.
		void renderCommittedWalls(int viewportW, int viewportH);

		/// Draw each cached opening (on a wall of a graph with no wall view) that comes within `marginMeters` of what
		/// the screen shows (`visible`): a built one as its plan drawing, a blueprint as the outline of its footprint in
		/// the blueprint's line.
		void renderCommittedOpenings(const world::VisibleGround& visible, float marginMeters, int viewportW, int viewportH);

		/// Build progress in [0,1] for a blueprint foundation: workDone/workTotal off its ECS mirror (0 when
		/// unspawned).
		[[nodiscard]] float blueprintProgress(ecs::EntityID entity) const;

		/// Render the opening tool's ghost at the snapped position, colorized for
		/// validity. INTERIM.
		void renderOpeningGhost(int viewportW, int viewportH);

		/// Render the in-progress wall chain: centerline, thickness band preview,
		/// snap guides, and validity colorize. INTERIM.
		void renderWallChainPreview(int viewportWidth, int viewportHeight, float uiScale, const std::optional<FeedbackLabel>& refusal);

		/// Modify: the target highlighted, and while the click would commit the outline it
		/// would leave, colorized for validity. Drawn under the chain. INTERIM.
		void renderModifyPreview(int viewportWidth, int viewportHeight);

		/// Render the Freeform tool's polygon in progress, or Modify's chain over its target. INTERIM.
		void renderPolygonPreview(int viewportWidth, int viewportHeight, float uiScale, const std::optional<FeedbackLabel>& refusal);

		/// The snap feedback (drawSnapFeedback), while the tool follows the pointer.
		void drawPointerFeedback(int viewportWidth, int viewportHeight, float uiScale, const std::optional<FeedbackLabel>& refusal) const;

	  public:
		/// Why the click is refused, as renderPreview draws it beside the snapped point in every
		/// tool, its text measured with `measure`; none while the click is not refused.
		[[nodiscard]] std::optional<FeedbackLabel>
		refusalLabel(int viewportWidth, int viewportHeight, float uiScale, const MeasureTextSize& measure) const;

		/// The snap feedback's input for the current frame, its text measured with `measure`, its labels
		/// keeping off `refusal`, the frame's refusalLabel.
		[[nodiscard]] DrawingFeedbackInput feedbackInput(
			const assets::PreviewStyle&		   style,
			int								   viewportWidth,
			int								   viewportHeight,
			float							   uiScale,
			const MeasureTextSize&			   measure,
			const std::optional<FeedbackLabel>& refusal
		) const;

		// --- Status for the config strip ---

		[[nodiscard]] DrawingStatus status() const;

		/// Everything the dev state view reports, read from the state the strip and the preview read.
		/// Read-only, and built only when asked for.
		[[nodiscard]] DrawingSnapshot snapshot() const;

		/// What the preview shows this frame: whether the band and fill read valid, and
		/// whether the close halo draws. While the next click closes, both come from
		/// closeVerdict() as of the last move: a halo means the checks the click runs before
		/// committing pass (the commit itself can still be refused, with a toast, and the
		/// picture can lag a world change by a frame). Otherwise both come from the point the
		/// click would place. The snapped-point marker's red dot, Modify's trial outline
		/// color, and the reason beside the pointer follow the same verdict.
		struct PreviewVerdict {
			bool		valid = true;
			bool		closeHalo = false;
			bool		markerInvalid = false;	  // the snapped-point marker's dot takes the invalid color
			bool		trialOutlineValid = true; // the outline a Modify commit would leave
			std::string refusalReason;			  // why the click is refused, in any tool, drawn beside the pointer; empty when it isn't
		};
		[[nodiscard]] PreviewVerdict previewVerdict() const;

		/// What renderPreview draws that follows the pointer, all of it gone while the tool is
		/// paused: the rubber band (and the wall's band) to the snapped point with the snap
		/// feedback, Modify's trial outline of the foundation the click would leave, and the
		/// opening tool's ghost on the wall it snapped to.
		struct PointerPreview {
			bool snapFeedback = false;
			bool trialOutline = false;
			bool openingGhost = false;
		};
		[[nodiscard]] PointerPreview pointerPreview() const;

		// --- Topology access for consumers (selection, ConstructionSystem) ---

		[[nodiscard]] construction::ConstructionWorld&		 world() { return constructionWorld_; }
		[[nodiscard]] const construction::ConstructionWorld& world() const { return constructionWorld_; }

		/// Foundations as a thing to draw, and what makes, reshapes, and sizes one for the dev verbs and a replay too.
		[[nodiscard]] FoundationTarget&		  foundations() { return foundations_; }
		[[nodiscard]] const FoundationTarget& foundations() const { return foundations_; }

		/// Fields as a thing to draw. After setFields.
		[[nodiscard]] FieldTarget& fields() { return *fields_; }

		/// The outline of the building being drawn, its placed corners and the pointer's; empty for none, and for a field,
		/// which is no building.
		[[nodiscard]] world::PointRing previewOutline() const;

		// --- Dev/test hook ---

		/// What devCommitWalls did: the segments created, and the spans skipped because they would leave
		/// an opening without its clearance from a junction.
		struct DevWallCommit {
			int committed = 0;
			int skippedOnOpening = 0;
			int skippedOnRemoval = 0; // spans on a part being removed, or splitting a wall marked for demolition
		};

		/// Commit a wall chain straight to the topology, bypassing the draw tool and
		/// the soft validator (the wall analogue of the /api/dev/foundation path).
		/// Each consecutive (pts[i], pts[i+1]) becomes a segment on `host` (0 ==
		/// freestanding); when `built`, the created segments flip to Built so they
		/// enclose rooms immediately. Reconciles segment entities once. A thickness
		/// `material` does not have commits nothing.
		/// Precondition: callers must nav-validate the chain first (the dev verb does
		/// via wallChainGroundRefusal); this bypasses the on-mesh check.
		DevWallCommit devCommitWalls(
			const std::vector<world::WorldPoint>& pts,
			const std::string&					 material,
			const std::string&					 thicknessPreset,
			construction::FoundationId			 host,
			bool								 built
		);
		/// The same of a chain in `frame`'s millimetres.
		DevWallCommit devCommitWalls(
			const world::Frame&		   frame,
			const geometry::Ring&	   chain,
			const std::string&		   material,
			const std::string&		   thicknessPreset,
			construction::FoundationId host,
			bool					   built
		);

		/// Commit an opening straight to the topology and spawn its mirror entity,
		/// bypassing the draw tool and the soft validator (the opening analogue of the
		/// /api/dev/foundation path). Places `openingType` on `segment` at parameter t
		/// (clamped in addOpening) with the opening thickness `thicknessPreset`. When `built`, the spawned entity mirrors a complete
		/// opening (full work, manifest delivered) and the topology flips to Built.
		/// Returns the created opening id, or kInvalidOpening on failure (unknown
		/// segment / type).
		construction::OpeningId devCommitOpening(
			construction::SegmentId segment, float t, const std::string& openingType, const std::string& thicknessPreset, bool built
		);

		// --- Foundation lifecycle (shared with GameScene and the dev verbs) ---

		/// Built foundations that touch become one, an extension and its target among them
		/// (ConstructionWorld::mergeTouching): the older's entity takes over the other's manifest, work, and HP and
		/// re-centers on the whole outline, and the walls that became one the same. Called each frame outside any
		/// system's iteration, since it makes and destroys entities; it does nothing until something changed.
		void mergeTouchingFloors();

		/// Materials by defName and quantity.
		using Manifest = std::vector<std::pair<std::string, uint32_t>>;

		/// A removal order's floor work is done: the target's outline becomes the one the cut left,
		/// and the target entity keeps the manifest, work, and HP of what is left (the order took the
		/// rest) and re-centers on it. Returns the salvage for the caller to drop, the whole floor's
		/// salvage less what is left's, so the two refunds sum to the whole's; the caller then
		/// despawns the order (deferred). Nothing, with the record untouched, when the removal is
		/// unknown or a wall stands over the part again, which sends the order back to waiting with its
		/// work to do again; the caller then keeps the order.
		std::optional<Manifest> completeRemoval(construction::RemovalId removal);

		/// Cancel the removal pending on `target` outright, with its foundation left whole: every
		/// demolition order the removal put on a wall or opening that no teardown work has gone into is
		/// withdrawn (ConstructionSystem::withdrawDemolition), and one being torn down finishes; the
		/// record dropped and the order's goals with it, and the order emptied of its share and its
		/// work so nothing finishes or salvages it before it is destroyed. Not a cancelled blueprint:
		/// the order holds a share of the target's materials, not deliveries of its own, so nothing
		/// drops and the target keeps its whole manifest. Returns the order's entity for the caller to
		/// despawn (deferred), or kInvalidEntity when none is pending. The player's Cancel on the
		/// removal (cancelRemovalForPlayer) and the foundation's own demolition both come here.
		ecs::EntityID cancelRemoval(construction::FoundationId target);

		/// The player's Cancel on a removal's panel: cancelRemoval, refused once colonists have started taking the
		/// floor up (removalMayBeCancelled). Returns the order's entity to despawn, or kInvalidEntity when refused.
		ecs::EntityID cancelRemovalForPlayer(construction::RemovalId removal);

		/// What one of the player's demolition orders did: whether it was given, the order entity of a removal it
		/// cancelled for the caller to despawn (deferred), and how many walls and openings it marked or cancelled.
		struct DemolitionOrder {
			bool		  given = false;
			bool		  wallsStand = false; ///< Demolish foundation refused: walls stand on it or its extension.
			ecs::EntityID cancelledRemovalOrder = ecs::kInvalidEntity;
			std::size_t	  walls = 0;
			std::size_t	  openings = 0;
		};

		/// The player's Demolish on a wall: it and every opening on it are marked, and each is the player's own
		/// order from then on, so a removal that also ordered it down no longer withdraws it when cancelled.
		DemolitionOrder demolishWall(construction::SegmentId wall);
		/// The player's Demolish on an opening, his own order from then on, as for a wall.
		DemolitionOrder demolishOpening(construction::OpeningId opening);
		/// The player's Demolish foundation, refused while a wall stands on it or its pending extension. A removal
		/// pending on it is cancelled first, then the foundation and its extension are marked.
		DemolitionOrder demolishFoundation(construction::FoundationId foundation);
		/// The player's Demolish building: a removal pending on the foundation is cancelled first, so the marks that
		/// follow on every opening, wall, the foundation, and its extension stand as the building's own.
		DemolitionOrder demolishBuilding(construction::FoundationId foundation);

	  private:
		// --- Nav-mesh placement validity (shared by foundation + wall + opening) ---

		/// Whether `p` (frame meters) is a placeable point for the active tool, a foundation's or a wall's:
		/// its terrain is buildable (NavigationSystem::isPointBuildableOnceCleared), clearable entities
		/// included, since the foundation clears them before anything is built on it. Never nearer a pole than
		/// anything is built (construction::tooCloseToPole). The rest stays
		/// owned by a nav mesh (no world/terrain/water reads). When no nav system is wired (headless/test)
		/// validity is owned elsewhere; mirror the dev verbs' permissive fallback and treat the point as
		/// placeable.
		[[nodiscard]] bool pointOnBuildableGround(cedar::Vec2 p) const;

		[[nodiscard]] std::vector<world::WorldPoint> worldPoints(const std::vector<cedar::Vec2>& frameMeters) const;
		[[nodiscard]] cedar::Vec2			 screenOf(cedar::Vec2 frameMeters, int viewportWidth, int viewportHeight) const;
		/// Takes the pointer's world point into the tool's frame, first moving the frame to the pointer's chunk when
		/// no gesture holds it. Empty when a gesture holds a frame that does not reach the pointer.
		[[nodiscard]] std::optional<cedar::Vec2> followPointer(world::WorldPoint pointer);
		/// The millimetre point a click on `snap` places, in frame metres: built from its construction, the same
		/// whatever frame it was snapped in.
		[[nodiscard]] cedar::Vec2 placedPoint(const construction::SnapResult& snap) const;

		/// True when the WHOLE wall chain `chain` may be placed (wallGroundRefusal is empty). On
		/// failure toasts "Can't build here" and returns false so the caller commits NOTHING --
		/// no partial structure.
		[[nodiscard]] bool requireWallGround(const std::vector<cedar::Vec2>& chain);

		/// Why the WHOLE wall chain `chain` may not be placed, or empty when it may: what has been seen of it, and its
		/// centerline against isLineBuildableOnceCleared. The SAME shared predicate the /api/dev verbs use.
		[[nodiscard]] std::string wallGroundRefusal(const std::vector<cedar::Vec2>& chain) const;

		void toast(const AreaNotice& notice) const;

		/// Player visibility (player-visibility.md 3.7): the tools build only on ground the colonists have
		/// seen, and each of these is true when player visibility is off. A point; an open chain's points
		/// and the strip along each segment; the snapped opening's span.
		[[nodiscard]] bool pointSeen(cedar::Vec2 p) const;
		[[nodiscard]] bool chainSeen(const std::vector<cedar::Vec2>& pts) const;
		[[nodiscard]] bool openingSeen(float widthMeters) const;
		[[nodiscard]] const ecs::PlayerVisibilitySystem* visibilityGate() const;
		/// Why the cursor's ground takes no point: too close to a pole, unexplored, seen but with no colonist near enough yet
		/// to know what it is, or not buildable.
		[[nodiscard]] std::string cursorGroundReason() const;

		// --- Area tools ---

		/// Commit closingShape() to the area target and toast what came of it. Returns to an empty Drawing state on
		/// success.
		void commitShape();

		/// The closed shape the next closing click commits, to the millimetre: the placed points (or closeOnEdge's shape)
		/// fitted to what is beside them, or in the Rectangle tool the pending rectangle's corners (empty when the two
		/// corners make none).
		[[nodiscard]] std::vector<cedar::Vec2> closingShape() const;

		/// closingShape() as soon as there is one, whether or not the next click closes it: three placed points, or a
		/// rectangle's two corners. What is painted, while a stroke is held. Empty until then.
		[[nodiscard]] geometry::Ring shapeSoFar() const;

		/// The next shape's rows start along its own length.
		void forgetTurnedRows();

		/// Enter Drawing with `tool` and nothing placed, and show the config strip.
		void startTool(ToolKind tool);

		/// The area tool while one is on.
		[[nodiscard]] std::optional<assets::DrawingMode> activeMode() const;

		// --- Rectangle tool ---

		/// The corner snap (snapRectangleCorner) and, with a first corner placed, the rectangle the
		/// two corners span, judged as the closing click would judge it. Level corners span none.
		void handleRectangleMove(cedar::Vec2 world, bool freeform);

		/// The pending rectangle's fill and outline, the first corner, and planSnapFeedback's plan
		/// (the size label, the existing corner's or edge's ring, and the snapped-point
		/// marker). INTERIM.
		void renderRectanglePreview(int viewportWidth, int viewportHeight, float uiScale, const std::optional<FeedbackLabel>& refusal);

		/// Forget the pending rectangle and any press (the first corner is points_, cleared by the caller).
		void clearRectangle();

		/// What the next click would do, as the preview, the status strip, the click, and the
		/// dev view read it: while it closes (or in the Rectangle tool commits), the close's
		/// verdict; otherwise whether the point (the opening tool: the snapped opening) may be
		/// placed, and why not. A pointer resting on the last placement (restsOnLastPlacement),
		/// refused only for being on what that click placed, proposes nothing: valid, nothing
		/// red, and a click places nothing. A paused tool proposes nothing either.
		struct ClickVerdict {
			bool		valid = true;
			bool		proposed = true;
			std::string reason;
		};
		[[nodiscard]] ClickVerdict clickVerdict() const;

		/// The pointer has not left the click with which the active tool last placed something
		/// (pointerLeftLastPlacement), and the tool still holds what that click left. The snapped
		/// point need not be the placed one: a length that rounds to zero leaves the raw
		/// pointer a few centimeters off it.
		[[nodiscard]] bool restsOnLastPlacement() const;

		/// The pointer's world position is more than kRestTolerancePixels from where it was at the
		/// last placement, at the current zoom. True with no placement recorded.
		[[nodiscard]] bool pointerLeftLastPlacement() const;

		/// Record the click that just placed something with the active tool (restsOnLastPlacement).
		void recordPlacement(construction::OpeningId opening = construction::kInvalidOpening);

		/// Screen pixels per meter at the current zoom (mirrors the render path:
		/// kPixelsPerMeter * camera zoom). 1.0 fallback if no camera.
		[[nodiscard]] float pixelsPerWorldMeter() const;

		// --- Snap memo ---

		/// Every input the snap and the point validation read, except the placed points
		/// (compared against snapMemoPoints_ so a frame builds no vector). The config
		/// they also read is loaded once per game and never changes under the tool.
		struct SnapMemoKey {
			ToolKind							 tool = ToolKind::Freeform;
			const AreaTarget*					 area = nullptr;
			cedar::Vec2					 cursorWorld{0.0F, 0.0F};
			construction::DrawingAids			 aids;
			std::uint64_t						 areaVersion = 0; // AreaTarget::version; a wall's foundations share theirs with the walls
			bool								 freeform = false;
			float								 zoom = 0.0F; // feeds the origin-close radius
			const assets::ThicknessPreset*		 preset = nullptr; // the wall's thickness, from the material and preset name
			construction::FoundationId			 wallHost = construction::kInvalidFoundation;
			construction::FoundationId			 modifyTarget = construction::kInvalidFoundation;
			std::uint64_t						 placedItemsRevision = 0; // the wall trial's item check reads the placed items
			std::vector<ecs::EntityID>			 orderedDown; // a wall's: the sites being taken down, which no version moves with

			bool operator==(const SnapMemoKey&) const = default;
		};

		/// The placed items' revision (PlacedItemIndex::revision), 0 with no placed item system.
		[[nodiscard]] std::uint64_t placedItemsRevision() const;

		[[nodiscard]] SnapMemoKey snapMemoKey(cedar::Vec2 cursorWorld, bool freeform, const assets::ThicknessPreset* preset) const;

		/// True when the last evaluation was for `key` and the current points, so its
		/// results still hold. Otherwise records `key` and the points as the inputs about
		/// to be evaluated and returns false.
		bool reuseSnapMemo(const SnapMemoKey& key);

		/// The snapping config at the current zoom (assets::snappingAtScale): its catch distances in meters
		/// from their screen pixels, and the length increment from the rounding bands. Every snap reads it.
		[[nodiscard]] assets::SnappingConfig snappingAtZoom() const;

		/// The shapes the tool snaps to, in frame_, read again only when what draws, its version, or the frame has changed.
		[[nodiscard]] const construction::SnapShapes& snapShapes() const;

		/// Origin-close catch radius in meters at the current zoom, the same on screen at every zoom.
		/// Drives the snap and the dotted close ring, drawn at this radius so it shows the catch exactly.
		[[nodiscard]] float effectiveOriginCloseRadiusMeters() const;

		/// Whether a close of the placed points passes, or why not, as its toast reads. An area and
		/// Modify: the checks the closing click runs before it commits (commitShape, commitModify),
		/// refused here exactly when the click refuses. Wall: the chain with the closing point added,
		/// accepted only when its ground passes and every segment passes the check commitWallChain
		/// gives it, so a refusal means not all of the chain would be built. The wall click does not
		/// run this: it refuses a point that would make the commit skip a pair (wallCommitRefusal_),
		/// and builds the earlier segments that still pass. The preview, the marker, the status strip,
		/// and Modify's outline and reason read it while the next click closes. Reads the move
		/// that just ran (its snap, and for Modify modifyPreview_), so call it after one.
		struct CloseVerdict {
			bool	   accepted = true;
			AreaNotice notice;
		};
		[[nodiscard]] CloseVerdict closeVerdict();
		/// Whether the click at the cursor ends the wall chain on its first point, whatever caught the cursor there.
		[[nodiscard]] bool closesTheWallChain() const;
		[[nodiscard]] static CloseVerdict refusedClose(AreaNotice notice);

		/// The part of closeVerdict() that reads only what the snap memo's key covers (the
		/// points, the snapped point, the world's version, the wall's preset and host), kept
		/// with the snap while the memo holds. An area's shapeRefusal; the wall
		/// chain's segment checks. Modify has none: its check reads the target's blueprint.
		[[nodiscard]] const CloseVerdict& closedShapeCheck();

		/// The wall chain's segments, committed into `into` (made a copy of `from` first) the way
		/// commitWallChain commits them: each consecutive pair through validateWallSpan, then
		/// commitSegment, skipping a pair that fails either. Then the clearance and the seam rule
		/// judge the chain whole with the walls it meets, so their verdict never hangs on the order
		/// the walls were drawn in. Where either finds a gap, a pair its walls run along is skipped
		/// (the clearance's latest, the seam rule's every one, the last pair committed when they are
		/// none of the chain's) and the rest committed again from `from`, until none is left, so no
		/// chain is committed with a gap. `chainEnds` false (a move, the chain still being drawn)
		/// keeps the open end, the last point, waiting on what the next segment may do: a clearance
		/// gap that takes in the open end in every pair that has one waits while closing from
		/// there to the first point right now would build in full (closesFromTheOpenEnd), and the
		/// seam rule leaves a gap there unjudged while the wall across it comes within the
		/// clearance of that point. commitWallChain and edge fill commit into a scratch world that
		/// then becomes the construction world; the close verdict and each move commit into a scratch
		/// world, to learn whether all of it, or the chain with the point added, would build. `stop`
		/// ends the commit at the first refusal (AtAnyRefusal: the caller asks only whether all of it
		/// builds) or at the last pair's (AtTheLastPairsRefusal: a move asks only why its point is
		/// refused); the counts then cover what was found by then.
		enum class WallCommitStop { Never, AtTheLastPairsRefusal, AtAnyRefusal };
		/// A wall whose ground a verdict read (a chain's closing wall, or the one to a home's next point), and what
		/// the ground answered.
		struct CloseGround {
			cedar::Vec2 from;
			cedar::Vec2 to;
			bool		 buildable = false;
		};
		struct WallChainCommit {
			int						 committed = 0; // segments created, a split counting each part
			int						 rejected = 0;	// pairs skipped
			std::string				 firstRefusal;	// why the first skipped pair was, empty when none was
			std::vector<std::string> refusals;		// why each pair was skipped, by index, empty for one committed
			std::vector<CloseGround> closesAsked;	// the closes from the open end whose ground the verdict hangs on
		};
		[[nodiscard]] WallChainCommit commitWallSegments(
			const construction::ConstructionWorld& from,
			construction::ConstructionWorld&	   into,
			const std::vector<cedar::Vec2>&		   chain,
			const assets::ThicknessPreset&		   preset,
			construction::FoundationId			   host,
			bool								   chainEnds,
			WallCommitStop						   stop = WallCommitStop::Never
		) const;

		/// Whether the open chain `chain` on `world` could close from its last point to its first
		/// right now, legal in every respect: the closing wall's ground (wallGroundRefusal, added to
		/// `closesAsked` with its answer), the closing point's checks (validateWallPoint, so its
		/// length, the corners at both its ends, no crossing) and every pair of the closed chain
		/// built, the clearance judged with nothing waiting.
		[[nodiscard]] bool closesFromTheOpenEnd(
			const construction::ConstructionWorld& world,
			const std::vector<cedar::Vec2>&		   chain,
			const assets::ThicknessPreset&		   preset,
			construction::FoundationId			   host,
			std::vector<CloseGround>&			   closesAsked
		) const;

		/// Whether every close in `closesAsked` stands on ground that still answers as it did. The ground (player
		/// visibility, the nav mesh) can change under a still pointer, so a memo holding a verdict that read it
		/// asks it again on every move, as closeVerdict reads the ground every time.
		[[nodiscard]] bool closesStillAnswer(const std::vector<CloseGround>& closesAsked) const;

		/// commitWallSegments without the rules that judge the chain whole: each pair not named in
		/// `judgedRefusals` through validateWallSpan and commitSegment. A named pair is skipped with
		/// its refusal. Which pairs were committed, by index.
		struct WallPairsCommit {
			WallChainCommit			 chain;
			std::vector<std::size_t> committedPairs;
		};
		[[nodiscard]] WallPairsCommit commitWallPairs(
			construction::ConstructionWorld& into,
			const std::vector<cedar::Vec2>&	 chain,
			const assets::ThicknessPreset&	 preset,
			construction::FoundationId		 host,
			const std::vector<std::string>&	 judgedRefusals
		) const;

		/// Radius (meters) around the start vertex within which a click that would
		/// otherwise be rejected closes the shape instead (the "snap not block" rescue).
		/// Covers the non-adjacent edge-clearance dead-zone; never below the close radius.
		[[nodiscard]] float closeRescueRadiusMeters() const;

		/// Whether `p` (frame meters) is within `radiusMeters` of the first placed point.
		/// False when no points are placed.
		[[nodiscard]] bool nearStartVertex(cedar::Vec2 p, float radiusMeters) const;

		// --- Modify tool ---

		/// The next commit cuts: Ctrl held (and not with Alt, which together make AltGr), or the
		/// toggle on Subtract.
		[[nodiscard]] bool modifySubtracting() const { return subtractHeld_ || subtractToggle_; }

		/// Land the snapped point on `outline`, an area's in frame_ (AreaTarget::landOn), moving it there, and return the
		/// millimetre it landed on. Nothing on another ring than the one the first placed point is on, where the chain
		/// can't end.
		std::optional<geometry::Vec2i64>
		attachTo(const geometry::RegionRings& outline, construction::SnapResult& snapped, const assets::SnappingConfig& snapping) const;

		/// The outline Modify is changing, in frame_; nothing in another tool, or when the target is gone.
		[[nodiscard]] std::optional<geometry::RegionPolygon> modifiedOutline() const;

		/// Freeform: the shape a click at the snapped point finishes when the first point is on a drawn area's edge and
		/// the snapped point lands on that edge again: Modify's addition (geometry::spliceChain), the stretch of edge
		/// between the two its last side. Moves the snapped point onto the edge as Modify does. Empty, with the point left
		/// alone, when the points enclose no ground outside that area.
		geometry::Ring closeOnEdge(construction::SnapResult& snapped, const assets::SnappingConfig& snapping) const;
		/// Whether the next click finishes the shape that way.
		[[nodiscard]] bool closesOnEdge() const {
			return activeTool_ == ToolKind::Freeform && willClose_ && !snapMemoEdgeClose_.empty();
		}

		/// After the move's snap: refuse every point while the target takes no change in the
		/// current mode, and while the snapped point lands on the outline after the first,
		/// validate the chain it would finish into modifyPreview_ and mark the click a commit.
		void refreshModifyPreview();

		/// Commit the chain the click finishes (the placed points and the snapped point on the
		/// outline), toast the outcome, and clear the points (the tool stays on).
		void commitModify();

		/// Mark the structure at `entity` for demolition, or take it out of the topology now when that cancels it
		/// (orderDownCancels), so never inside a loop over the topology. False when it has no blueprint.
		bool orderDown(ecs::EntityID entity);
		/// orderDown for every opening on `walls`, counted into `order`. Returns the openings there were.
		std::vector<construction::OpeningId> orderOpeningsDown(const std::vector<construction::SegmentId>& walls, DemolitionOrder& order);
		/// `foundation` plus its pending extension, if any: what demolishing that foundation takes down.
		[[nodiscard]] std::vector<construction::FoundationId> foundationWithExtension(construction::FoundationId foundation) const;

		/// Whether the span `start`->`end` (`frame` millimetres) would split a wall of `world` marked for
		/// demolition, an end landing on its interior. The split halves would come back unmarked with
		/// full work, so such a join is refused ("the wall is being demolished").
		[[nodiscard]] bool
		spanSplitsDemolishingWall(
			const construction::ConstructionWorld& world, const world::Frame& frame, const geometry::Vec2i64& start, const geometry::Vec2i64& end
		) const;

		// --- Wall tool ---

		/// A wall chain as it lands on one foundation: the points each click put there.
		struct WallHome {
			construction::FoundationId foundation = construction::kInvalidFoundation;
			std::vector<cedar::Vec2>   points;
		};

		/// Mouse-move / click handling specialized for the wall chain (snapWall +
		/// validateWallPoint). Returns whether the click was consumed.
		void handleWallMove(cedar::Vec2 world, bool freeform);
		bool handleWallClick(cedar::Vec2 world, bool freeform, bool ctrl);

		/// The wall snap of a pointer after a chain, kept to one foundation, and what a click there would meet.
		struct WallPointCheck {
			construction::SnapResult	   snap;
			construction::FoundationId	   host = construction::kInvalidFoundation; // the foundation, when the point is on it
			construction::ValidationResult validation;								 // validateWallPoint on the host; ok without a preset
			// Why the chain with the point added skips a pair the chain without it builds, when the point is valid.
			std::string commitRefusal;
			std::vector<CloseGround> closesAsked; // the ground commitRefusal read
		};

		/// The wall snap of `pointer` after `chain`, its foundation hits and the walls it joins kept to
		/// `foundation` (any, when invalid), with the point's verdicts on that foundation.
		[[nodiscard]] WallPointCheck checkWallPoint(
			const std::vector<cedar::Vec2>& chain,
			cedar::Vec2						pointer,
			bool							freeform,
			const assets::ThicknessPreset*	preset,
			construction::FoundationId		foundation
		) const;

		/// Whether `home`'s chain takes the point `check` found for it: on its foundation, not closing,
		/// passed by the validator, on buildable ground, and a segment the end of the chain would build.
		[[nodiscard]] bool wallHomeTakes(const WallHome& home, const WallPointCheck& check, const assets::ThicknessPreset& preset) const;

		/// The placed click's chain on every foundation it may still belong to, the shown one included.
		[[nodiscard]] std::vector<WallHome>
		wallHomesAfterClick(cedar::Vec2 pointer, bool freeform, const assets::ThicknessPreset& preset) const;

		/// While the chain may still belong to more than one foundation, show it on the one the pointer
		/// names among them (construction::pointedFoundation), or when the point would be refused there,
		/// on the first of the others that takes it. When none takes it, on the first its point lands on
		/// of the named one, the one already shown, and the rest; on the named one when it lands on none.
		/// Its points and host become the chain's. Returns the shown foundation's check of the pointer,
		/// or nothing while the chain has one foundation.
		const WallPointCheck* showWallHomeForPointer(cedar::Vec2 pointer, bool freeform, const assets::ThicknessPreset* preset);

		void clearWallChain();

		/// Drop the shape in progress, committed or cancelled, and follow the mode setting.
		void endShape();

		// --- Paint tool ---

		/// A press being painted. The outline and its fill are worked out again only when the pointer has moved, and the
		/// verdict then or when what is drawn on the ground has changed.
		struct Stroke {
			geometry::PaintedArea	 painted;
			geometry::Vec2i64		 pointer;
			bool					 hasMoved = true; // since `outline` was worked out
			geometry::PaintedOutline outline;
			world::PointRing		 places; // the outline's corners in the world
			cedar::TessellatedMesh	 fill;	 // frame_ metres
			std::uint64_t			 areaVersion = 0;
			CloseVerdict			 verdict;

			std::chrono::steady_clock::time_point judgedAt{};
		};

		void handlePaintMove(cedar::Vec2 world);
		void sweepTo(cedar::Vec2 world);
		[[nodiscard]] std::int64_t pixelMillimeters() const;
		void outlineStroke();
		/// Whether releasing would place what is painted.
		[[nodiscard]] CloseVerdict strokeVerdict() const;

		/// What is painted, with its holes' edges, and the brush at the pointer; the width it was stepped from fades. INTERIM.
		void renderPaintPreview(int viewportWidth, int viewportHeight);

		/// Whether `id` is marked for demolition: no wall goes on it.
		[[nodiscard]] bool foundationIsDemolishing(construction::FoundationId id) const;

		/// Resolve the active thickness preset for the active material, or nullptr if
		/// the material has no wall presets (the wall tool can't commit then).
		[[nodiscard]] const assets::ThicknessPreset* activePreset() const;
		/// Whether the last segment of `chain`, a wall of `preset`, would meet a placed item's body or clearance, installed
		/// or pending, anywhere in its outline as the offsetter resolves it among the walls of `world` and the chain's
		/// earlier segments (construction::drawnWallOutline, rotatable-placed-items 13). False with no placed item index.
		[[nodiscard]] bool wallMeetsItems(
			const construction::ConstructionWorld& world, const std::vector<cedar::Vec2>& chain, const assets::ThicknessPreset& preset
		) const;

		/// Commit every consecutive pair of the in-progress chain as a wall segment
		/// (commitWallSegments) and spawn a blueprint entity per segment. Clears the chain.
		/// Host is wallHost_.
		void commitWallChain();

		/// Ctrl+click edge fill: instantly commit a wall blueprint along the entire
		/// foundation edge nearest `world`. Returns true if it placed a segment.
		bool tryEdgeFill(cedar::Vec2 world);

		/// Spawn the ECS mirror entity for a single wall segment, sized to THAT
		/// segment's own length (its v0/v1 positions) x its thickness preset x its
		/// material rate. Reads material / preset / state from the segment record,
		/// not the active tool settings, so split halves of a differently-materialed
		/// wall are priced correctly. A Built segment spawns Complete (full work,
		/// delivered == required); a Blueprint spawns AwaitingMaterials. Sets the
		/// segment's entity handle. No-op if the id is unknown or already has an
		/// entity.
		ecs::EntityID spawnWallSegmentEntity(construction::SegmentId segmentId);

		/// Idempotently make the ECS mirror match the wall topology: spawn an entity
		/// for every segment that lacks one (sized to itself), and destroy any wall
		/// entity whose segment id no longer exists (orphaned by a T-junction split).
		/// The pieces of a split blueprint wall take shares of its delivered materials
		/// and work done by length, so the split loses and adds nothing.
		/// Called after every wall commit / edge fill so multi-segment commits and
		/// splits leave no segment entity-less and no entity leaked.
		void reconcileSegmentEntities();

		/// `wall`'s entity where the wall stands, its Location at the middle.
		void placeWallEntity(const construction::WallSegment& wall);
		/// mergeTouchingFloors' work: what the floor or wall gone held, given to the one that stands for it.
		void takeOverFloor(const construction::FloorMerge& floors);
		void takeOverWall(const construction::WallHandover& handover);

		/// Give the pieces `pieces` of the wall whose orphaned mirror is `parent` their shares of what it needed, by
		/// length in whole units that add up to it, and of what was delivered and done; a built wall's pieces hold
		/// what they need.
		void shareSplitWallProgress(ecs::EntityID parent, const std::vector<construction::SegmentId>& pieces);

		// --- Opening tool ---

		/// Mouse-move handling for the opening tool: snapOpening onto the nearest wall
		/// (blueprint or built), store the snap, and (when the snap is valid) run
		/// validateOpening for the live validity readout.
		void handleOpeningMove(cedar::Vec2 world);

		/// Whether the wall segment's blueprint is marked for demolition (it takes no new opening).
		[[nodiscard]] bool wallIsDemolishing(construction::SegmentId segment) const;

		/// Click handling for the opening tool: commit the opening at the current snap if
		/// valid, spawn its blueprint entity, and stay in the tool. Returns whether the
		/// click was consumed (always true while the tool is active).
		bool handleOpeningClick(cedar::Vec2 world);

		/// Resolve the active opening type's config def, or nullptr if the type name is
		/// not a known opening type (the opening tool can't snap/commit then).
		[[nodiscard]] const assets::OpeningTypeDef* activeOpeningType() const;

		/// Spawn the ECS mirror entity for a single opening (Location at the centerline
		/// point at t, Structure{Opening, openingId}, StructureBlueprint with the type's
		/// constant manifest/work, Inventory, StructureHealth). A `built` opening spawns
		/// Complete (full work, delivered == required); otherwise AwaitingMaterials
		/// (openings have no clearing phase, like walls). Sets the opening's entity
		/// handle. No-op if the id is unknown or already has an entity.
		ecs::EntityID spawnOpeningBlueprintEntity(construction::OpeningId openingId, bool built);

		ecs::World*					ecsWorld_ = nullptr;
		cedar::Color			validColor_{};
		cedar::Color			invalidColor_{};
		cedar::Color			accentColor_{};
		world::WorldCamera*			camera_ = nullptr;
		ecs::NavigationSystem*		navigation_ = nullptr;
		Callbacks					callbacks_;

		construction::ConstructionWorld constructionWorld_;

		FoundationTarget		   foundations_;
		std::optional<FieldTarget> fields_;
		// What the area tool on draws. Walls and openings aren't areas: they snap to foundations.
		AreaTarget* area_ = &foundations_;

		// Committed-construction geometry, rebuilt only when constructionWorld_'s
		// version moves (see CommittedGeometryCache.h).
		CommittedGeometryCache committedCache_;

		const fields::FieldStore* fieldStore_ = nullptr;
		FieldGeometryCache		  fieldCache_;

		// The row lines the preview last drew, and what they were worked out from.
		struct RowPreview {
			geometry::Ring		 shape;
			std::int32_t		 rowMillidegrees = 0;
			std::vector<RowLine> lines;
		};
		RowPreview rowPreview_;

		DrawingState						   state_ = DrawingState::Idle;
		ToolKind							   activeTool_ = ToolKind::Freeform;
		world::Frame						   frame_;
		std::vector<cedar::Vec2>		   points_;				// placed vertices, frame_ meters
		cedar::Vec2					   cursor_{0.0F, 0.0F}; // snapped cursor, read only while followingPointer_
		construction::SnapResult			   lastSnap_;
		// A move has proposed something since the tool started or last paused. It holds over the
		// interface, where the preview stays at its last position on the world.
		bool							followingPointer_ = false;
		cedar::Vec2				pointerWorld_{0.0F, 0.0F}; // the last move's pointer before any snap, read only while followingPointer_
		construction::ValidationResult	lastValidation_;

		// snapShapes() as last read, and whose they were (null for a wall's or an opening's, which take foundations alone) and
		// the version then.
		mutable std::optional<construction::SnapShapes> snapShapes_;
		mutable const AreaTarget*						snapShapesArea_ = nullptr;
		mutable std::uint64_t							snapShapesVersion_ = 0;
		mutable double									snapShapesReachMeters_ = 0.0;
		// Before the first point, away from every structure, each pointer place has a frame of its own.
		bool frameIsPointers_ = false;

		// The last evaluated snap and point validation, and what they were evaluated
		// for. Kept apart from lastSnap_ and lastValidation_, which other paths clear.
		bool							snapMemoValid_ = false;
		SnapMemoKey						snapMemoKey_;
		std::vector<cedar::Vec2>	snapMemoPoints_;
		construction::SnapResult		snapMemoResult_;
		construction::ValidationResult	snapMemoValidation_;
		std::optional<CloseVerdict>		snapMemoClosedShape_; // closedShapeCheck(), filled when first needed
		geometry::Ring					snapMemoEdgeClose_;	  // closeOnEdge(), empty when the snapped point is refused
		std::string						snapMemoWallCommitRefusal_; // wallCommitRefusal_ as the memo's snap found it
		std::vector<CloseGround>		snapMemoClosesAsked_;		// the ground snapMemoWallCommitRefusal_ read
		construction::FoundationId		snapMemoWallPointHost_ = construction::kInvalidFoundation; // wallPointHost_ as the memo's snap found it
		std::uint64_t					snapEvaluationCount_ = 0;

		// Area tools: true when the next click will CLOSE the shape rather than place a
		// vertex -- the explicit origin-close (lastSnap_ Origin), a point back on the edge the
		// shape started on (closeOnEdge), or the near-start "snap not block" rescue (a
		// would-be-rejected vertex near the start whose closed ring is valid). Recomputed
		// every move; suppresses the invalid highlight.
		// In the Rectangle tool, true while the first corner and the snapped cursor span a
		// rectangle: the next release commits it.
		bool willClose_ = false;

		// While willClose_: closeVerdict() as of the last move. Drives previewVerdict (the
		// color and the close halo), the marker, the status strip, and Modify's reason.
		CloseVerdict pendingClose_;

		// True when the snapped cursor is at a NON-PLACEABLE point for the active tool (foundation:
		// and wall alike: water, a ford, or off-mesh; or no active mesh). Recomputed
		// every move for the foundation + wall tools; drives the red invalid preview so the player sees
		// they can't place there BEFORE committing. The commit gate re-checks every vertex regardless, so
		// this is feedback only.
		bool cursorOffBuildableGround = false;
		// The wall tool: why the segment from the last placed point to the snapped cursor may not be built
		// (wallGroundRefusal), empty when it may or with no point placed. Sets cursorOffBuildableGround.
		std::string wallSegmentRefusal_;
		// The wall tool: why the end of the chain would skip the segment to the snapped cursor, found by
		// committing the chain with the cursor added into a scratch world (commitWallSegments): a
		// crossing, an overlap, a placed item. Empty when it would build, or with no point placed.
		std::string wallCommitRefusal_;
		// The wall tool: the foundation the snapped cursor is on, kept to the chain's foundation (before the first
		// point, the one the pointer names); invalid when it is off it. The first click hosts the chain here.
		construction::FoundationId wallPointHost_ = construction::kInvalidFoundation;

		// Rectangle tool: the corners and the size label of the rectangle the first corner
		// (points_) and the snapped cursor span, refreshed every move; empty when they make
		// none. And the press handlePress saw, in screen pixels, until its release; whether it
		// placed the first corner.
		std::vector<cedar::Vec2>  rectangleCorners_;
		std::string					   rectangleLabel_;
		RectangleGesture				rectangleGesture_;
		bool							rectanglePressPlacedCorner_ = false;
		std::optional<Stroke>			stroke_;
		// The width the brush was last stepped from, and when.
		struct PreviousBrush {
			float								  widthMeters = 0.0F;
			std::chrono::steady_clock::time_point at;
		};
		std::optional<PreviousBrush> previousBrush_;
		// What placed the snapped corner (lastSnap_ holds the point), and the memo's copies of
		// it and of the rectangle, built once for each snap the memo holds.
		construction::RectangleSnapKind rectangleSnapKind_ = construction::RectangleSnapKind::None;
		construction::RectangleSnapKind snapMemoRectangleSnapKind_ = construction::RectangleSnapKind::None;
		std::vector<cedar::Vec2>	snapMemoRectangleCorners_;
		std::string						snapMemoRectangleLabel_;

		// The last click with which a tool placed something (a point, an extension, or an opening): the tool, the
		// raw pointer's place in the world, whatever frame the next move takes, and what the tool held after it.
		// Cleared when a tool starts or is put away, by Backspace, and by the first move that leaves it
		// (restsOnLastPlacement).
		struct Placement {
			ToolKind				tool = ToolKind::Freeform;
			world::WorldPoint		pointer;
			std::size_t				pointCount = 0;
			construction::OpeningId opening = construction::kInvalidOpening;
		};
		std::optional<Placement> lastPlacement_;

		bool keyGuideCollapsed_ = false;

		// A press was held when its shape was dropped, and its release is still to come. By then the tool may be another one,
		// which takes a release for a click.
		bool cancelledPress_ = false;

		// True when the opening tool's snapped opening is not all on seen ground.
		bool openingUnexplored_ = false;

		// True when the opening tool's snapped wall is marked for demolition.
		bool openingHostDemolishing_ = false;

		// Wall chain host: the foundation the chain belongs to. Every segment of the
		// chain hosts here; a later point leaving it is rejected.
		construction::FoundationId wallHost_ = construction::kInvalidFoundation;
		// After each click of the wall chain, the chain on every foundation it may still belong to, in
		// ascending foundation id: more than one while every point so far sits where foundations meet,
		// where the pointer can't say which side it means. A later point off the others names the one,
		// and points_ and wallHost_ are always one of these. Popped by Backspace.
		std::vector<std::vector<WallHome>> wallHomes_;
		// The home showWallHomeForPointer last chose and the inputs it chose for (the snap memo's, less the
		// host it picks). Reset whenever wallHomes_ changes.
		struct WallHomeChoice {
			SnapMemoKey				   key;
			construction::FoundationId foundation = construction::kInvalidFoundation;
			WallPointCheck			   check;
			std::vector<CloseGround>   closesAsked; // the ground every home's check and wallHomeTakes read on the way to the choice
		};
		std::optional<WallHomeChoice> wallHomeChoice_;

		// Opening tool: the active opening type (config name) plus the latest snap +
		// validity, refreshed on every move and read on click / by status().
		std::string							   activeOpeningType_ = "Door";
		std::optional<std::string>			   pickedOpeningThickness_; // none until the strip picks one
		construction::OpeningSnap			   openingSnap_;
		construction::ValidationResult		   openingValidation_;

		// Modify: the foundation being modified; the strip's toggle and Ctrl as the last move
		// read it; the target's own refusal of the current mode; and the commit the click would
		// make, validated on every move while the snapped point lands on the outline.
		construction::FoundationId			 modifyTarget_ = construction::kInvalidFoundation;
		bool								 subtractToggle_ = false;
		bool								 subtractHeld_ = false;
		construction::ValidationResult		 modifyTargetRefusal_;
		construction::FoundationModifyResult modifyPreview_;
		// Where the snapped point landed on the target, in millimetres, and the memo's copy for the snap it holds.
		std::optional<geometry::Vec2i64> cursorAttachMm_;
		std::optional<geometry::Vec2i64> snapMemoAttachMm_;

		// What mergeTouchingFloors last looked at: the store's version, and how many structures were ordered down.
		using MergeState = std::pair<std::uint64_t, std::size_t>;
		std::optional<MergeState> mergedAt_;

		std::string activeThicknessPreset_ = "Standard";

		static constexpr float kPixelsPerMeter = 8.0F; // match GameScene
		// A real mouse move is at least a pixel; the camera's easing settles in sub-pixel steps
		// after a pan stops, which must not end a rest.
		static constexpr float kRestTolerancePixels = 0.5F;
	};

} // namespace world_sim
