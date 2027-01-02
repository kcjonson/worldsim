#pragma once

// Construction Registry
// Loads and exposes construction configuration: materials, shape constraints,
// and snapping parameters. A singleton, as PriorityConfig is.
//
// See /docs/technical/building-construction-architecture.md section D10 for design.
// See /docs/design/game-systems/world/building-construction.md for the Config Surface.

#include <boolean/PaintedArea.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace assets {

	// ---------------------------------------------------------------------------
	// Plain-data structs
	// ---------------------------------------------------------------------------

	/// RGBA color stored as four 0-255 bytes. Used for material palette entries.
	struct PatternColor {
		uint8_t r = 0;
		uint8_t g = 0;
		uint8_t b = 0;
		uint8_t a = 255;
	};

	/// A floor laid in boards, drawn by their joints alone (walls-with-height 17.5): the `Floorboards` emitter's keys.
	struct FloorboardsLook {
		PatternColor jointColor;
		/// How far apart the rows' joints are, and a row's end joints.
		float boardWidthMeters = 0.0F;
		float boardLengthMeters = 0.0F;
		/// The joint's width where it is over the stroke minimum.
		float jointWidthMeters = 0.0F;
		/// Fractions of a board's length: how far each row's end joints move along from the row before, and how
		/// unevenly.
		float rowStaggerFraction = 0.0F;
		float rowJitterFraction = 0.0F;
		/// The board's size in whole millimetres, for the lattice.
		int64_t boardWidthMm = 0;
		int64_t boardLengthMm = 0;
	};

	/// The emitter name of a floor laid in boards.
	inline constexpr const char* kFloorboardsEmitter = "Floorboards";

	/// A structure material's look, one block a structure kind: a floor's `<Foundation><Material><pattern>` and a
	/// wall's `<Wall><Material><pattern>` (walls-with-height 17.2).
	struct PatternDef {
		/// What the surface is laid in: empty (flat) or kFloorboardsEmitter.
		std::string emitter;
		/// Seeds the emitter with the material, never with a structure: where each row's end joints fall.
		uint32_t seed = 0;
		/// A floor's one colour; a wall's colours, the cap reading the first.
		std::vector<PatternColor> palette;
		/// Set when `emitter` is kFloorboardsEmitter.
		std::optional<FloorboardsLook> floorboards;
	};

	/// A discrete wall thickness option for a material (e.g. Light / Standard / Heavy).
	/// Wall work and cost are computed as: length × thicknessMeters × material rate × multiplier.
	/// thicknessMm and halfThicknessMm are pre-quantized at load for geometry consumers
	/// (geometry::WallSegment uses halfThicknessMm for band offsetting).
	struct ThicknessPreset {
		/// Display name, e.g. "Light", "Standard", "Heavy".
		std::string name;
		/// The wall material this preset belongs to (a key for getThicknessPreset).
		std::string material;
		/// Thickness in meters (floating-point, for UI display).
		float thicknessMeters = 0.0F;
		/// Pre-quantized thickness: round(thicknessMeters * 1000). Integer mm.
		int64_t thicknessMm = 0;
		/// Half-thickness in mm (thicknessMm / 2). Used by band offsetting.
		int64_t halfThicknessMm = 0;
		/// Multiplies the material's base costRatePerSquareMeter for wall area.
		float costMultiplier = 1.0F;
		/// Multiplies the material's base workRatePerSquareMeter for wall area.
		float workMultiplier = 1.0F;
		/// Multiplies the material's base hp for wall area.
		float hpMultiplier = 1.0F;
		/// Thermal resistance starter value; design TBD.
		float insulation = 0.0F;
	};

	/// Per-material definition for one structure kind (e.g. Foundation/Wood).
	/// All rates are in SI units: meters, square meters, work units.
	///
	/// A single MaterialDef carries both foundation rates and optional wall thickness
	/// presets. This avoids a parallel map lookup when the drawing tool needs both the
	/// palette and the preset list for the same material. wallThicknesses is empty for
	/// materials that have no wall configuration (e.g. future Stone before its item
	/// asset exists).
	struct MaterialDef {
		/// Canonical name, e.g. "Wood", "Stone".
		std::string name;
		/// Material items consumed per square meter of foundation floor.
		float costRatePerSquareMeter = 0.0F;
		/// Work units required per square meter (drives colonist build time).
		float workRatePerSquareMeter = 0.0F;
		/// Hit points per square meter of structure.
		float hp = 0.0F;
		/// Fire susceptibility: 0.0 = fireproof, 1.0 = highly flammable.
		float flammability = 0.0F;
		/// Beauty contribution per square meter.
		float beauty = 0.0F;
		/// Walking speed multiplier on the finished floor (1.0 = no change).
		float speedModifier = 1.0F;
		/// The floor's look, from the material's <Foundation> block; no palette for a material without one.
		PatternDef floorPattern;
		/// The wall's look, from the material's <Wall> block; no palette for a material without one.
		PatternDef wallPattern;
		/// Wall thickness presets for this material. Empty if the material has no
		/// wall configuration. Populated from the <Wall> section of materials.xml.
		std::vector<ThicknessPreset> wallThicknesses;
	};

	/// A door or window thickness option (e.g. Thin / Regular / Thick), shared by every opening type.
	/// A placed opening stores the preset's name; it is centred in its wall and never thicker than it.
	struct OpeningThickness {
		/// Display name, e.g. "Regular". Unique, and never a wall preset's name.
		std::string name;
		/// Thickness in meters (floating-point, for UI display).
		float thicknessMeters = 0.0F;
		/// Pre-quantized thickness: round(thicknessMeters * 1000). Integer mm.
		int64_t thicknessMm = 0;
		/// Half of thicknessMm: how far the leaf or glass stands from the wall's centreline on each side.
		int64_t halfThicknessMm = 0;
	};

	/// An opening type (e.g. Door, Window). Cost and work are CONSTANTS per type,
	/// not area-derived: the build effort of a door does not depend on the wall it
	/// sits in. widthMeters is the clear width along the wall centerline; widthMm is
	/// the pre-quantized mirror for the geometry/validator layer. material is a
	/// config NAME resolved against the materials map (ConfigValidator checks it).
	struct OpeningTypeDef {
		/// Canonical name, e.g. "Door", "Window".
		std::string name;
		/// Material consumed, by name (must reference a loaded MaterialDef).
		std::string material;
		/// Clear width in meters (floating-point, for UI display and validation).
		float widthMeters = 0.0F;
		/// Pre-quantized width: round(widthMeters * 1000). Integer mm.
		int64_t widthMm = 0;
		/// Whether colonists can walk through the finished opening (doors yes, windows no).
		bool pathable = false;
		/// Whether sight passes the finished opening while it is closed (windows yes, doors no).
		/// An open door always passes it, and an arm reaches through either.
		bool transparentToSight = false;
		/// Fixed material items consumed to build the opening (constant per type).
		float costItems = 0.0F;
		/// Fixed work units to build the opening (constant per type, drives build time).
		float workUnits = 0.0F;
		/// Where the opening starts and ends up its wall, in metres above the ground: a door's sill is the ground.
		/// The sill is 0 or more and under the head; the head is at most wallHeightMeters.
		float sillMeters = 0.0F;
		float headMeters = 0.0F;
		/// Pre-quantized: round(meters * 1000). Integer mm.
		int64_t sillMm = 0;
		int64_t headMm = 0;
	};

	/// What is wrong in rendering.xml or in materials.xml's pattern blocks, the two a running game reads again;
	/// ConfigValidator turns each into a validation error.
	struct ConfigParseError {
		std::string message;
		std::string context;
	};

	/// Shape and gameplay constraints for all foundations and walls.
	/// Float members are in meters/degrees/percent (UI-layer friendly).
	/// Int64 members are pre-quantized to millimeters (geometry/validator layer).
	/// The initializers here and in SnappingConfig are the shipped values, for a config built in code (a snap input's
	/// limits, the engine's tests). A loaded one takes every value from its file.
	struct ConstraintConfig {
		bool operator==(const ConstraintConfig&) const = default;

		// Pathing
		float	pathingClearanceMeters = 0.7F;
		int64_t pathingClearanceMm = 700;

		// Corner angles (shared by foundations and wall junctions)
		float minCornerAngleDegrees = 30.0F;

		// Vertex spacing
		float	minVertexSpacingMeters = 0.5F;
		int64_t minVertexSpacingMm = 500;

		// Edge clearance (non-adjacent segments of the same polygon)
		float	segmentClearanceMeters = 1.0F;
		int64_t segmentClearanceMm = 1000;

		// Area
		float minAreaSquareMeters = 4.0F;
		float maxAreaSquareMeters = 2500.0F;

		// Polygon complexity
		int maxPoints = 32;

		// Opening margin (distance from corner/junction to opening edge)
		float	openingMarginMeters = 0.3F;
		int64_t openingMarginMm = 300;

		// Doors (doors.md 3): how near a walker's route brings him before one opens for him, and how long one stays open
		// after it was last needed, in seconds at the speed people walk by.
		float openAheadMeters = 0.5F;
		float holdOpenSeconds = 1.0F;

		// Demolition refund
		float refundPercent = 50.0F;

		// Concurrent builder caps
		int	  builderCapBase = 1;
		float builderCapPerSquareMeter = 0.1F;
		float builderSpotMinSpacingMeters = 1.0F;

		// Wall constraints
		// minWallJunctionAngleDegrees is identical in value to minCornerAngleDegrees (both
		// 30°) and enforces the same pathfinding invariant for wall junctions. Stored
		// separately so callers can express intent clearly and the XML is self-documenting.
		// A wall's corners and junctions are held to it as drawn: what millimetre rounding
		// can turn an angle by is allowed for (construction::wallAngleRoundingDegrees, from
		// minSegmentLengthMm), so a wall drawn at 30° is never refused for its rounding.
		float	minSegmentLengthMeters = 0.5F;
		int64_t minSegmentLengthMm = 500;

		float minWallJunctionAngleDegrees = 30.0F;

		// Minimum face-to-face clearance between parallel walls (thickness included).
		// Must be >= pathingClearanceMeters so colonists can pass between walls.
		float	minParallelClearanceMeters = 0.8F;
		int64_t minParallelClearanceMm = 800;

		// Every wall's height (walls-with-height 3.1).
		float	wallHeightMeters = 2.5F;
		int64_t wallHeightMm = 2500;

		// Every built foundation's step (walls-with-height 17.2): drawn, and read by nothing in the sim.
		float foundationHeightMeters = 0.15F;

		// Which way a newly placed foundation's boards run (walls-with-height 17.3): straight runs within the
		// tolerance of the longest count as tied, and a longest run under the minimum leaves the direction to the
		// outline's smallest enclosing rectangle.
		float	floorDirectionToleranceMeters = 0.25F;
		int64_t floorDirectionToleranceMm = 250;
		float	floorDirectionMinimumRunMeters = 1.8F;
		int64_t floorDirectionMinimumRunMm = 1800;
	};

	/// What a guide through some other point than the previous one rounds when a
	/// length increment applies: its distance along the guide, or the segment length.
	enum class GuideRounding { GuideDistance, SegmentLength };

	/// How competing guides are ranked: by source first, or purely by distance.
	enum class GuidePriorityRule { SourceFirst, Closest };

	/// How an area is drawn, by its corners, with a brush, or point by point: what the Build menu's entry, the
	/// config strip's tool picker, and the Drawing Settings presets choose between. Only a field is painted.
	enum class DrawingMode { Rectangle, Paint, Freeform };

	/// Starting value of each player-facing Drawing Setting, one field per setting: what a
	/// new player meets, every helper on, Round lengths and Show key guide on,
	/// and the Rectangle tool behind Build > Foundation and Zones > Field.
	struct DrawingSettingsDefaults {
		bool operator==(const DrawingSettingsDefaults&) const = default;

		bool		   angleSteps = true;
		bool		   guidesFromShape = true;
		bool		   alignToExistingBuildings = true;
		bool		   guidesFromNorthAndSouth = true;
		bool		   guideCrossings = true;
		bool		   commonLengths = true;
		bool		   guideDistances = true;
		bool		   angleReadout = true;
		bool		   roundLengths = true;
		bool		   showKeyGuide = true;
		DrawingMode	   foundationMode = DrawingMode::Rectangle;
		DrawingMode	   fieldMode = DrawingMode::Rectangle;
		geometry::BrushShape brushShape = geometry::BrushShape::Circle;
		float				 brushWidthMeters = 4.0F;
	};

	/// The Paint tool's brush.
	struct BrushConfig {
		bool operator==(const BrushConfig&) const = default;

		float minimumWidthMeters = 1.0F;
		float maximumWidthMeters = 20.0F;
		/// How much of its width one step takes off or puts on.
		float stepFraction = 0.1F;
		/// A step ends on a multiple of this, and is never less.
		float widthRoundingMeters = 0.1F;
		/// The characters typed for a step.
		char smallerKey = '[';
		char largerKey = ']';
		/// How long the old outline takes to fade after a step.
		float previousOutlineSeconds = 0.6F;
	};

	/// The most common lengths the snap engine keeps and reports, so a snap never allocates
	/// and no length catches without its label. The validator refuses a larger
	/// commonLengthMaxCount.
	inline constexpr int kMaxCommonLengthCount = 16;

	/// The screen scale the catch distances were tuned at: the prototype's default view. A catch
	/// distance in screen pixels is its tuned metre value times this, so at this scale the snap
	/// engine receives exactly the prototype's metres.
	inline constexpr float kSnapTuningPixelsPerMeter = 40.0F;

	/// The most length rounding bands the config may list.
	inline constexpr std::size_t kMaxLengthIncrementBands = 8;

	/// One length rounding band: lengths round to incrementMeters while the screen shows at least
	/// fromPixelsPerMeter (and less than the next band's).
	struct LengthIncrementBand {
		bool operator==(const LengthIncrementBand&) const = default;

		float incrementMeters = 0.1F;
		float fromPixelsPerMeter = 0.0F;
	};

	/// Snapping parameters for the drawing tools and the placement tool.
	/// The catch distances (each "is the pointer close enough to take this") are in window logical
	/// pixels, the same on screen at every zoom; snappingAtScale turns them into the metre fields
	/// the snap engine reads, and picks the length increment from the rounding bands. Every other
	/// float member is in meters or degrees, the same at every zoom.
	struct SnappingConfig {
		bool operator==(const SnappingConfig&) const = default;

		float angleIncrementDegrees = 15.0F;

		// Catch distances, window logical pixels.
		float vertexSnapRadiusPx = 16.0F;
		float edgeSnapRadiusPx = 12.0F;
		float originCloseRadiusPx = 20.0F;
		float guideTolerancePx = 12.0F;
		float guideCrossingRadiusPx = 40.0F;
		float commonLengthCatchPx = 12.0F;

		// The same catch distances in meters at one screen scale, what the snap engine reads:
		// snappingAtScale sets them. The defaults are the pixels at kSnapTuningPixelsPerMeter, the
		// prototype's values, which the engine's own tests use.
		float vertexSnapRadiusMeters = 0.4F;
		float edgeSnapRadiusMeters = 0.3F;

		// How far from a placed item's pivot the nearest wall face or foundation edge turns it square to
		// itself (rotatable-placed-items 14.3), a world range.
		float itemAlignRangeMeters = 2.0F;

		// The reach of every guide from committed structures: a corner (a foundation
		// corner, or in the wall tool a wall vertex) within this distance of the cursor
		// gives guides, and an edge within it gives a nearby direction. The shape's own
		// points always give guides, whatever their distance.
		float guideRangeMeters = 8.0F;

		// Perpendicular tolerance for a guide lock: the cursor snaps onto a guide
		// line when it is within this distance of it. Two near-parallel guides closer than
		// this at the cursor count as one, as in the prototype.
		float guideToleranceMeters = 0.3F;

		float guideCrossingRadiusMeters = 1.0F;
		float commonLengthCatchMeters = 0.3F;
		float originCloseRadiusMeters = 0.5F;
		// The length increment at one screen scale, from the rounding bands.
		float lengthIncrementMeters = 0.1F;

		float guideDirectionToleranceDegrees = 1.0F;
		int	  nearbyGuideDirectionLimit = 4;
		int	  guideCornerLimit = 16;

		// Each tied value follows another key while its tie flag is set (window =
		// angle step / 2, crossing minimum = angle step) and is the explicit value
		// otherwise. Read the effective*() accessors, not the explicit fields.
		bool  tieAngleWindowToStep = true;
		float guideAngleWindowDegrees = 7.5F;
		bool  tieCrossingAngleToStep = true;
		float guideCrossingMinAngleDegrees = 15.0F;

		GuidePriorityRule priorityRule = GuidePriorityRule::SourceFirst;

		bool  commonLengthSourceBuildings = true;
		bool  commonLengthSourceShape = true;
		float commonLengthRangeMeters = 30.0F;
		bool  commonLengthAllBuildings = false;
		float commonLengthMergeMeters = 0.05F;
		int	  commonLengthMaxCount = 6;
		float commonLengthMinimumMeters = 0.5F;
		bool  commonLengthAfterRawCursor = true;
		bool  commonLengthBeatsCrossing = false;
		bool  commonLengthWallsReadInsetFoundation = true;

		// The length rounding bands, coarsest first: from fromPixelsPerMeter on screen up to the next
		// band's, a length rounds to incrementMeters. The first band starts at 0; the last, the closest
		// zooms', is the finest the game rounds to.
		std::array<LengthIncrementBand, kMaxLengthIncrementBands> lengthIncrementBands{{
			{.incrementMeters = 5.0F, .fromPixelsPerMeter = 0.0F},
			{.incrementMeters = 1.0F, .fromPixelsPerMeter = 6.0F},
			{.incrementMeters = 0.5F, .fromPixelsPerMeter = 16.0F},
			{.incrementMeters = 0.1F, .fromPixelsPerMeter = 48.0F},
		}};
		std::size_t												  lengthIncrementBandCount = 4;
		GuideRounding lengthRoundingOnGuides = GuideRounding::GuideDistance;

		// Two left releases on the world this close in time are a double-click: with the wall
		// tool, the second ends the chain.
		float doubleClickSeconds = 0.4F;
		// A left release this close to its press, in logical pixels, is a click: in the
		// rectangle tool it leaves the first corner waiting rather than finishing a drag. A
		// double-click's second release must also be this close to the first.
		float doubleClickDistancePx = 4.0F;

		BrushConfig brush;

		DrawingSettingsDefaults drawingSettingsDefaults;

		[[nodiscard]] float effectiveGuideAngleWindowDegrees() const {
			return tieAngleWindowToStep ? angleIncrementDegrees / 2.0F : guideAngleWindowDegrees;
		}
		[[nodiscard]] float effectiveGuideCrossingMinAngleDegrees() const {
			return tieCrossingAngleToStep ? angleIncrementDegrees : guideCrossingMinAngleDegrees;
		}
	};

	/// The length increment for a screen showing `pixelsPerMeter`: the band whose fromPixelsPerMeter is the
	/// largest at or below it. Discrete: it changes only where the scale crosses a band's start.
	[[nodiscard]] float lengthIncrementAt(const SnappingConfig& snapping, float pixelsPerMeter);

	/// `snapping` for a screen showing `pixelsPerMeter`: each catch distance's meters set from its pixels, and
	/// the length increment from the bands. The one conversion; everything else is left as it is.
	[[nodiscard]] SnappingConfig snappingAtScale(const SnappingConfig& snapping, float pixelsPerMeter);

	/// `widthMeters` one step smaller or larger, no further than the brush's limits.
	[[nodiscard]] float steppedBrushWidth(const BrushConfig& brush, float widthMeters, bool larger);

	// ---------------------------------------------------------------------------
	// Rendering style
	// ---------------------------------------------------------------------------
	// The construction draw layer (DrawingSystem) renders foundations, walls, and
	// openings with cedar::Primitives, NOT the SVG/vector asset pipeline. These
	// structs make the whole committed look data-driven: every color, alpha ramp,
	// outline weight, and door/window detail dimension comes from rendering.xml.
	// The file states every one; the initializers below are for a style built in code
	// (a test's, or the asset manager's overlays when it refuses the file). Material FILL
	// color comes from each material's palette in materials.xml; these styles
	// govern the treatment around it (blueprint tint, progress ramp, edges, detail).
	// z-order stays in code: it is structural layering, not look-and-feel.

	/// RGBA in float [0,1] (the renderer's native form), parsed from "#RRGGBBAA".
	struct StyleColor {
		float r = 0.0F;
		float g = 0.0F;
		float b = 0.0F;
		float a = 1.0F;
	};

	/// The line every blueprint is drawn in, a foundation, wall, door, or window alike
	/// (walls-with-height 7.8, 17.9).
	struct BlueprintStyle {
		StyleColor lineColor{0.6F, 0.78F, 1.0F, 1.0F}; // rgb only, alpha is lineAlpha
		float	   lineAlpha = 0.65F;
		float	   lineWidth = 1.5F; // logical pixels
	};

	/// The fill under an unbuilt foundation's blueprint lines (walls-with-height 17.9):
	/// blueprintFill is the faint base over its floor, and the floor colour over it ramps
	/// progressAlphaMin..Max with build progress. A built foundation is drawn by the floor
	/// views.
	struct FoundationStyle {
		StyleColor blueprintFill{0.5F, 0.65F, 0.9F, 0.18F};
		float	   progressAlphaMin = 0.4F;
		float	   progressAlphaMax = 0.9F;
	};

	/// A placed field: a faint fill and its outline, and while it is selected or one is being drawn, the lines of its rows.
	/// Widths and lengths are logical pixels.
	struct FieldStyle {
		StyleColor lineColor{0.91F, 0.77F, 0.48F, 1.0F}; // rgb only, each part has its own alpha
		float	   lineAlpha = 0.8F;
		float	   lineWidth = 1.5F;
		float	   fillAlpha = 0.1F;
		float	   rowLineAlpha = 0.65F;
		float	   rowLineWidth = 1.5F;
		/// The lines are left out where they would be closer together on the screen than this.
		float rowLineMinGapPx = 4.0F;
		/// The selected field's row handle, from its middle to the grip, and the grip.
		float rowHandleLengthPx = 56.0F;
		float rowHandleRadiusPx = 7.0F;
	};

	/// Ground colonists have worked, drawn by worldview::TilledGroundRenderer: one flat colour, and over it along the rows
	/// furrows that much darker and lighter than it. Worked ground has the furrows of sown ground, and on them cut straws.
	struct TilledGroundStyle {
		StyleColor soilColor{0.333F, 0.255F, 0.192F, 1.0F}; // rgb only, the ground under it never shows
		float	   furrowStrength = 0.17F;
		float	   sownFurrowStrength = 0.05F;
		StyleColor stubbleColor{0.722F, 0.627F, 0.408F, 1.0F}; // rgb only
		float	   stubbleStrength = 0.85F;
		float	   stubbleStrawsPerSquareMeter = 18.0F; // at most
		float	   stubbleRowMeters = 1.0F;				// the ground doesn't keep what stood on it, so one for every crop
	};

	/// A wall's look beside its material. Walls are drawn by the wall views; fallbackColor is
	/// a cap's colour when its material has no palette, and outlineWidthBuilt the
	/// centrelines of walls whose view cannot be built.
	struct WallStyle {
		StyleColor fallbackColor{0.5F, 0.65F, 0.9F, 1.0F};
		float	   outlineWidthBuilt = 2.0F;
	};

	/// Door/window look, read by the opening drawer (worldview::appendOpeningPlan),
	/// which draws every committed opening and the placement ghost. The leaf/frame fill is the opening material color
	/// (fallback doorFallbackColor), at fillAlpha; the outline is that color darkened
	/// by outlineDarken at outlineAlpha. Doors get darkened jamb caps (jambWidth of the
	/// clear width, jambDarken, jambAlpha) and a center seam; windows get an inset glass
	/// pane (glassColor, glassInset across the thickness) crossed by mullion bars spaced
	/// ~mullionSpacingMeters apart. The placement ghost draws at ghostAlpha. An unbuilt
	/// opening is lines in the blueprint's style (BlueprintStyle).
	struct OpeningStyle {
		StyleColor doorFallbackColor{0.55F, 0.40F, 0.25F, 1.0F};
		StyleColor glassColor{0.56F, 0.80F, 0.95F, 0.72F};
		float	   fillAlpha = 0.92F;
		float	   outlineAlpha = 0.95F;
		float	   outlineDarken = 0.7F;
		float	   outlineWidthBuilt = 2.0F;
		float	   jambWidth = 0.11F;
		float	   jambDarken = 0.5F;
		float	   jambAlpha = 0.95F;
		float	   glassInset = 0.18F;
		float	   mullionSpacingMeters = 0.7F;
		float	   mullionAlpha = 0.9F;
		float	   ghostAlpha = 0.5F;
	};

	/// The enclosed look: one flat darkening over each closed room and everything in it, drawn by
	/// worldview::RoomShadeRenderer.
	struct RoomShadeStyle {
		StyleColor color{0.0F, 0.0F, 0.0F, 1.0F}; // rgb only, alpha is fillAlpha
		float	   fillAlpha = 0.05F;
	};

	enum class GuideLineStyle { Solid, Dashed, Dotted };

	enum class GuideColorMode { One, BySource };

	/// Drawing-tool preview chrome that is construction-specific (the validity green/red
	/// still comes from the shared UI theme). guideColor is the one guide color (guide
	/// lines, right-angle markers, crossing dots, the common-length marks), opaque: its
	/// opacity comes from guideOpacity and markerOpacity. By source, guideColorLength colors
	/// the common-length marks. angleReadoutDecimals sets the angle readout's places and its
	/// square tolerance. originHaloColor is the dotted close-radius ring round the first
	/// point; snap-target rings use snapVertexColor (vertex/endpoint) and snapEdgeColor
	/// (edge/T-junction). The alphas tint the in-progress polygon fill and the wall-band
	/// preview; the *Px radii and widths are screen-space sizes that never scale with zoom.
	/// Of them, only the labels (guideLabelPx, the segment and size labels, and the plates
	/// behind them) follow the interface size.
	struct PreviewStyle {
		StyleColor guideColor{0.373F, 0.702F, 0.784F, 1.0F};
		StyleColor originHaloColor{0.7F, 0.85F, 1.0F, 0.6F};
		StyleColor snapVertexColor{1.0F, 0.85F, 0.3F, 0.9F};
		StyleColor snapEdgeColor{0.4F, 0.85F, 1.0F, 0.9F};
		StyleColor rawPointerColor{1.0F, 0.604F, 0.302F, 1.0F}; // the raw-pointer ring and the pull line to the snapped point
		StyleColor drawingColor{0.549F, 0.769F, 1.0F, 1.0F};	   // the shape being drawn while valid: points, lines, fill, wall band
		StyleColor subtractColor{0.706F, 0.549F, 1.0F, 1.0F};	   // the same for a Modify cut, and the outline it would leave
		float	   fillPreviewAlpha = 0.15F;
		float	   removalFillAlpha = 0.45F; // a part a pending removal is taking off: subtractColor at this alpha over the floor
		float	   bandPreviewAlpha = 0.2F;
		float	   lineWidth = 2.0F;
		float	   guideWidth = 1.5F;
		float	   vertexRadiusPx = 4.0F;
		float	   invalidVertexRadiusPx = 7.0F;

		GuideLineStyle guideLineStyle = GuideLineStyle::Dotted;
		float		   guideDashPx = 1.0F;
		float		   guideGapPx = 4.5F;
		float		   guideOpacity = 0.6F;
		float		   markerOpacity = 0.9F;
		GuideColorMode guideColorMode = GuideColorMode::One;
		StyleColor	   guideColorShape{0.549F, 0.769F, 1.0F, 1.0F};
		StyleColor	   guideColorNearby{1.0F, 0.678F, 0.361F, 1.0F};
		StyleColor	   guideColorNorthAndSouth{0.498F, 0.878F, 0.651F, 1.0F};
		StyleColor	   guideColorLength{0.949F, 0.604F, 0.847F, 1.0F};
		int			   guideDistanceDecimals = 2;
		float		   guideLabelPx = 11.0F;
		int			   angleReadoutDecimals = 1;
		float		   rightAngleMarkerPx = 8.0F;
		float		   guideCrossingDotPx = 3.0F;
		float		   cursorRadiusPx = 6.0F;
	};

	/// The overlays over a parts item (rotatable-placed-items.md, sections 14.4 and 16), on the placement ghost and in
	/// the asset manager: use areas filled at useAreaFillAlpha with a solid edge, the clearance hatched (lines
	/// hatchSpacingMeters apart, thinned on screen to one at least hatchMinGapPx apart) with a dashed edge, each part's
	/// footprint, the collider, and the depth strips with their anchors. refusedTint multiplies the ghost's colours, and
	/// replaces the overlays', where placement is refused. Widths and the label size are logical pixels.
	struct ItemOverlayStyle {
		StyleColor useAreaColor{0.23F, 0.53F, 1.0F, 1.0F};
		StyleColor clearanceColor{0.86F, 0.84F, 0.78F, 1.0F};
		StyleColor footprintColor{0.85F, 0.55F, 0.95F, 1.0F};
		StyleColor colliderColor{0.0F, 0.9F, 1.0F, 1.0F};
		StyleColor stripColor{0.96F, 0.90F, 0.39F, 1.0F};
		StyleColor anchorColor{0.95F, 0.35F, 0.75F, 1.0F};
		StyleColor refusedTint{1.0F, 0.3F, 0.3F, 1.0F};
		StyleColor labelBacking{0.06F, 0.07F, 0.08F, 0.75F};
		float	   useAreaFillAlpha = 0.28F;
		float	   hatchAlpha = 0.6F;
		float	   footprintAlpha = 0.85F;
		float	   hatchSpacingMeters = 0.1F;
		float	   hatchMinGapPx = 4.0F;
		float	   edgeWidth = 1.5F;
		float	   hatchWidth = 1.0F;
		float	   footprintWidth = 1.0F;
		float	   colliderWidth = 2.0F;
		float	   dashPx = 6.0F;
		float	   gapPx = 4.0F;
		float	   labelPx = 12.0F;
		/// The reason beside a refused ghost, in refusedTint on the labelBacking plate: its text scale (1 is 16 logical
		/// px) and its offset from the pivot, both times the interface size.
		float refusalTextScale = 0.8F;
		float refusalOffsetXPx = 14.0F;
		float refusalOffsetYPx = -22.0F;
	};

	/// All construction rendering style, loaded from rendering.xml.
	struct RenderingConfig {
		BlueprintStyle		blueprint;
		FoundationStyle		foundation;
		FieldStyle			field;
		TilledGroundStyle	tilledGround;
		WallStyle			wall;
		OpeningStyle		opening;
		RoomShadeStyle		roomShade;
		PreviewStyle		preview;
		ItemOverlayStyle	itemOverlays;
	};

	/// What reading rendering.xml gave: a candidate config, whole only when there are no problems, what in the file
	/// it could not use, and every key's value as read, "Wall fallbackColor" to "#80A6E6FF", for telling
	/// two reads apart.
	struct RenderingRead {
		RenderingConfig									 config;
		std::vector<ConfigParseError>					 problems;
		std::vector<std::pair<std::string, std::string>> values;
	};

	/// What loading rendering.xml did: the problems that kept the candidate out (the running config stays), or the
	/// keys whose values changed when it ran.
	struct RenderingLoad {
		std::vector<ConfigParseError> problems;
		std::vector<std::string>	  changed;

		[[nodiscard]] bool applied() const { return problems.empty(); }
	};

	/// One material's pattern blocks as materials.xml gives them: which of the two structure kinds list it, and each
	/// kind's look.
	struct MaterialPatterns {
		std::string name;
		bool		hasFloor = false;
		bool		hasWall = false;
		PatternDef	floor;
		PatternDef	wall;
	};

	/// What reading materials.xml's pattern blocks gave (walls-with-height 17.2): each material's candidate patterns
	/// in file order, what in them could not be used, and every key's value as read, "Wood floor palette" to its
	/// colours, for telling two reads apart.
	struct PatternsRead {
		std::vector<MaterialPatterns>					 materials;
		std::vector<ConfigParseError>					 problems;
		std::vector<std::pair<std::string, std::string>> values;
	};

	/// What loading the pattern blocks did, as RenderingLoad says it for rendering.xml.
	struct PatternsLoad {
		std::vector<ConfigParseError> problems;
		std::vector<std::string>	  changed;

		[[nodiscard]] bool applied() const { return problems.empty(); }
	};

	// ---------------------------------------------------------------------------
	// Registry
	// ---------------------------------------------------------------------------

	/// Singleton registry for all construction configuration.
	/// Load via load() or the individual loadXxx() methods before first use.
	class ConstructionRegistry {
	  public:
		/// Returns the singleton instance.
		static ConstructionRegistry& Get();

		// --- Loading ---

		/// Load the four construction config files from a folder: materials.xml, constraints.xml, snapping.xml,
		/// and rendering.xml. Every value must be stated, and nothing unread may stand beside them
		/// (docs/technical/config-loading.md); a file with any problem loads nothing.
		/// @return true if the first three loaded; problems() says why not. What is wrong with rendering.xml, or
		/// with the materials' patterns, is in renderingProblems() and patternProblems() either way, and is
		/// validateConstruction's to report when the load is true.
		bool load(const std::string& folderPath);

		/// Load materials.xml from path: every material's rates, presets, the opening types and their thickness
		/// presets, then its pattern blocks through loadPatterns. Replaces what an earlier load held. A refused file
		/// loads no pattern, and patternProblems() still says what is wrong with them.
		bool loadMaterials(const std::string& xmlPath);

		/// Reads the pattern blocks of materials.xml into candidates, touching nothing running. A missing or malformed
		/// value, one given twice, or an unknown element, attribute, or emitter is a problem.
		[[nodiscard]] static PatternsRead readPatterns(const std::string& xmlPath);

		/// readPatterns, then, when it found nothing, ConfigValidator::validatePatterns; the candidates run only if both pass, on the
		/// materials already loaded, moving renderingRevision() when a value changed. Otherwise the running patterns
		/// stay and patternProblems() holds each problem, which validateConstruction reports. Look only: nothing in
		/// the sim reads a pattern, so a running game takes them (walls-with-height 17.2).
		PatternsLoad loadPatterns(const std::string& xmlPath);

		/// Load constraints.xml from path.
		bool loadConstraints(const std::string& xmlPath);

		/// Load snapping.xml from path.
		bool loadSnapping(const std::string& xmlPath);

		/// Reads rendering.xml into a candidate, touching nothing running. A file that is missing or can't be read, or
		/// a value that is missing, malformed, or unknown, is a problem.
		[[nodiscard]] static RenderingRead readRendering(const std::string& xmlPath);

		/// readRendering, then ConfigValidator::validateRendering on the candidate; the candidate runs only if both
		/// pass, moving renderingRevision() when a value changed. Otherwise the running config stays and
		/// renderingProblems() holds each problem, which validateConstruction reports.
		RenderingLoad loadRendering(const std::string& xmlPath);

		/// Reset all loaded data.
		void clear();

		// --- Material queries ---

		/// Get a material by name (e.g. "Wood"). The same MaterialDef carries both
		/// foundation rates and optional wall thickness presets; callers that only
		/// need wall presets can use getWallMaterial or getThicknessPreset instead.
		/// @return pointer to MaterialDef, or nullptr if not found
		[[nodiscard]] const MaterialDef* getMaterial(const std::string& name) const;

		/// Get all loaded materials.
		[[nodiscard]] const std::unordered_map<std::string, MaterialDef>& getAllMaterials() const;

		/// Get a material that has wall thickness presets, by name.
		/// Equivalent to getMaterial but returns nullptr for materials whose
		/// wallThicknesses vector is empty.
		/// @return pointer to MaterialDef, or nullptr if not found or no wall presets
		[[nodiscard]] const MaterialDef* getWallMaterial(const std::string& name) const;

		/// Get a specific thickness preset by material name and preset name.
		/// @return pointer to ThicknessPreset, or nullptr if either is not found
		[[nodiscard]] const ThicknessPreset* getThicknessPreset(const std::string& materialName, const std::string& presetName) const;

		// --- Opening queries ---

		/// Get an opening type by name (e.g. "Door").
		/// @return pointer to OpeningTypeDef, or nullptr if not found
		[[nodiscard]] const OpeningTypeDef* getOpeningType(const std::string& name) const;

		/// Get all loaded opening types, in load order (stable for determinism).
		[[nodiscard]] const std::vector<OpeningTypeDef>& openingTypes() const;

		/// The door and window thickness presets, in file order (thinnest first).
		[[nodiscard]] const std::vector<OpeningThickness>& openingThicknesses() const;

		/// Get an opening thickness preset by name (e.g. "Regular").
		/// @return pointer to OpeningThickness, or nullptr if not found
		[[nodiscard]] const OpeningThickness* getOpeningThickness(const std::string& name) const;

		/// The name of the preset the door and window tools and the dev verb start on
		/// (<Opening defaultThickness>). ConfigValidator checks that it names a preset.
		[[nodiscard]] const std::string& defaultOpeningThickness() const;

		// --- Constraint / snapping queries ---

		[[nodiscard]] const ConstraintConfig& constraints() const;
		[[nodiscard]] const SnappingConfig&	  snapping() const;
		[[nodiscard]] const RenderingConfig&  rendering() const;

		/// What kept the last materials.xml, constraints.xml, or snapping.xml out; empty when they loaded.
		[[nodiscard]] std::vector<std::string> problems() const;
		/// What kept the last loadRendering's candidate out; empty when it ran.
		[[nodiscard]] const std::vector<ConfigParseError>& renderingProblems() const;

		/// What is wrong with the pattern blocks last read, by loadPatterns or loadMaterials; empty when nothing is.
		[[nodiscard]] const std::vector<ConfigParseError>& patternProblems() const;

		/// Moves each time the running rendering config or a material's pattern changes, clear() included.
		[[nodiscard]] std::uint64_t renderingRevision() const { return renderingRevisionNumber; }

		/// Moves when a reload changes a value of any material's floor pattern. A wall pattern's values move
		/// renderingRevision(), so a floor edit rebuilds no wall view and a wall edit no floor view.
		[[nodiscard]] std::uint64_t floorPatternRevision() const { return floorPatternRevisionNumber; }

		// --- Load state ---

		[[nodiscard]] bool materialsLoaded() const;
		[[nodiscard]] bool constraintsLoaded() const;
		[[nodiscard]] bool snappingLoaded() const;
		[[nodiscard]] bool renderingLoaded() const;

	  private:
		ConstructionRegistry() = default;

		std::unordered_map<std::string, MaterialDef> materials;
		std::vector<OpeningTypeDef>					 openingTypeList; // load order, stable for determinism
		std::vector<OpeningThickness>				 openingThicknessList; // file order
		std::string									 openingDefaultThickness;
		ConstraintConfig							 constraintConfig;
		SnappingConfig								 snappingConfig;
		RenderingConfig								 renderingConfig;
		std::vector<std::pair<std::string, std::string>> renderingValues; // the running config's, as RenderingRead's
		std::uint64_t									 renderingRevisionNumber = 0;
		std::uint64_t									 floorPatternRevisionNumber = 0;
		std::vector<std::string>						 materialProblems;
		std::vector<std::string>						 constraintProblems;
		std::vector<std::string>						 snappingProblems;
		std::vector<ConfigParseError>				 renderingErrors;
		std::vector<std::pair<std::string, std::string>> patternValues; // the running patterns', as PatternsRead's
		std::vector<ConfigParseError>				 patternErrors;

		bool hasMaterials = false;
		bool hasConstraints = false;
		bool hasSnapping = false;
		bool hasRendering = false;
	};

} // namespace assets
