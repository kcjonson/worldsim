#pragma once

// A placed item defined as parts (<assetType>parts</assetType>; docs/technical/rendering/rotatable-placed-items.md,
// sections 4, 5, 6.1, 11.1): upright prisms with a rectangular or regular n-sided footprint, a bottom and a top
// height, colours and drawings, placed inside the item by offset and turn. Loading reads the XML (PartsAuthored),
// runs the optional parts script on it, then resolves it (PartsAsset): footprint polygons and faces in each part's
// frame, every drawing read once and mapped into metres, use areas and clearance as polygons, and the derived
// collider. Every length is in metres in the item's frame, +Y toward the item's front (down the screen at turn 0).

#include "assets/AssetDefinition.h"
#include "assets/AssetValidator.h"
#include "assets/CheckedSvg.h"

#include <cedar/graphics/Color.h>
#include <cedar/vector/SVGLoader.h>

#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pugi {
	class xml_node;
}

namespace assets {

	struct ViewConfig;

	// ─── As written: the XML, which the parts script may add to ───────────────────────────────────────────

	struct AuthoredFootprint {
		enum class Shape : uint8_t { None, Rect, Round };
		Shape	 shape = Shape::None;
		uint32_t shapeCount = 0; ///< footprint shapes written; exactly one is valid
		float	 minX = 0.0F;
		float	 minY = 0.0F;
		float	 maxX = 0.0F;
		float	 maxY = 0.0F;
		float	 x = 0.0F;
		float	 y = 0.0F;
		float	 radius = 0.0F;
		float	 sides = 0.0F; ///< as written; a whole number from 3 to 32 is valid
	};

	struct AuthoredFace {
		std::vector<std::string> sides; ///< the face names one <face side="..."> lists
		std::string				 drawing;
	};

	struct AuthoredPart {
		std::string				  name;
		AuthoredFootprint		  footprint;
		bool					  hasHeight = false;
		float					  bottom = 0.0F;
		float					  top = 0.0F;
		std::string				  topColor;
		std::string				  topDrawing;
		bool					  hasSides = false;
		std::string				  sideColor;
		std::string				  sidesDrawing;
		std::vector<AuthoredFace> faces;
		std::string				  outline; ///< <part outline>: empty (outlined) or none
	};

	struct AuthoredPlacement {
		std::string part;
		float		x = 0.0F;
		float		y = 0.0F;
		float		turnDegrees = 0.0F;
	};

	struct AuthoredAreaShape {
		/// Margin is <clearance marginMeters>, an Around written as an attribute.
		enum class Kind : uint8_t { Around, Margin, Circle, Rect, Drawing };
		Kind		kind = Kind::Rect;
		float		distanceMeters = 0.0F; ///< Around
		float		x = 0.0F;			   ///< Circle
		float		y = 0.0F;
		float		radius = 0.0F;
		float		minX = 0.0F; ///< Rect, and the rectangle a Drawing maps onto
		float		minY = 0.0F;
		float		maxX = 0.0F;
		float		maxY = 0.0F;
		std::string file; ///< Drawing
	};

	struct AuthoredArea {
		std::string					   name;
		std::vector<AuthoredAreaShape> shapes;
	};

	/// <cover> in a <usePose>, as written: its script, and every other attribute, which are the script's to read.
	struct AuthoredUseCover {
		std::string										 script;
		std::vector<std::pair<std::string, std::string>> params;
	};

	/// <usePose> as written: `on` and `hands` name parts, empty for none.
	struct AuthoredUsePose {
		std::string				 motion;
		std::optional<glm::vec2> point;
		std::optional<float>	 facingDegrees;
		std::string				 on;
		std::string				 hands;
		std::optional<AuthoredUseCover> cover;
	};

	struct PartsAuthored {
		std::vector<AuthoredPart>		 parts;
		std::vector<AuthoredPlacement>	 placements;
		std::optional<std::vector<AuthoredArea>> useAreas;	///< unset: no <useAreas>, so the default one
		/// A copy that is only drawn (AssetRegistry::scaledPartsTemplate): nothing uses it, so it has no use area, the
		/// default one neither.
		bool drawnOnly = false;
		std::optional<AuthoredArea>				 clearance; ///< unset: no <clearance>
		std::optional<AuthoredUsePose>			 usePose;	///< unset: no <usePose>, or one that can't be read
		std::string								 scriptPath; ///< <partsScript>, relative to the item's folder
	};

	// ─── Resolved: what the rest of the game reads ────────────────────────────────────────────────────────

	/// A side face: the footprint edge from `start` to `end` in the footprint's winding, in the part's frame.
	struct PartFace {
		glm::vec2				start{0.0F};
		glm::vec2				end{0.0F};
		glm::vec2				normal{0.0F}; ///< outward, unit length
		float					lengthMeters = 0.0F;
		std::optional<uint32_t> drawing;	  ///< into PartsAsset::drawings; unset is a plain face of the side colour
	};

	struct PartDefinition {
		std::string			   name;
		std::vector<glm::vec2> footprint; ///< in the part's frame, vertex angle increasing from +X toward +Y
		AuthoredFootprint	   authoredFootprint; ///< as written, or as the script set it: a rect's corners, or a round's centre, radius, and sides
		glm::vec2			   boundsMin{0.0F};
		glm::vec2			   boundsMax{0.0F};
		float				   bottomMeters = 0.0F;
		float				   topMeters = 0.0F;
		cedar::Color	   topColor;
		std::optional<uint32_t> topDrawing; ///< covers the footprint's bounding box
		cedar::Color	   sideColor;
		/// One a footprint edge, in winding order (a rect's back, right, front, left); none for a flat part.
		std::vector<PartFace> faces;
		/// <part outline="none">: the view draws no part outline round it.
		bool outlined = true;

		/// A top only: no sides and no collision.
		[[nodiscard]] bool flat() const { return topMeters == bottomMeters; }
	};

	struct PartPlacement {
		uint32_t  part = 0; ///< into PartsAsset::parts
		glm::vec2 offsetMeters{0.0F};
		float	  turnRadians = 0.0F; ///< positive from +X toward +Y, about the part's own origin
	};

	struct ItemDrawingShape {
		cedar::LoadedSVGShape shape;					///< in metres over [0, size]
		float					 minPixelsPerMeter = 0.0F; ///< its effective data-lod
	};

	/// One drawing at the size it covers: its viewBox mapped onto [0, width] x [0, height] metres, its top
	/// left at the origin. A file covering two sizes is read once and mapped once for each.
	struct ItemDrawing {
		std::string					  file;
		glm::vec2					  sizeMeters{0.0F};
		std::vector<ItemDrawingShape> shapes;
		/// Its shapes' colours averaged by drawn area and alpha, opaque: what a face too narrow for its drawing shows.
		cedar::Color averageColor;
	};

	/// One use of a drawing file as loading checked it: what it maps onto and whether its viewBox has the
	/// proportions of that (rule 7). A file named by two faces is two uses.
	struct DrawingUseCheck {
		enum class Kind : uint8_t { Top, Face, Area };
		enum class Verdict : uint8_t {
			Unread,	  ///< refused before its proportions could be read: outside the folder, missing, or no viewBox
			Matches,  ///< within aspectTolerance
			Mismatch, ///< outside it: the face, top, or area draws without the drawing
			NoFill,	  ///< an area's drawing in proportion but with no filled shape, so no area (rule 11)
			TooLarge, ///< refused by rule 13 (its scale, a point, stroke, or gradient, or its curves' points): `limitProblem` says which
		};
		std::string				file;
		Kind					kind = Kind::Face;
		std::string				covers;		 ///< what it maps onto, as validation names it: "face front of part 'carcass'"
		std::optional<uint32_t> part;		 ///< the part whose top or face it is; unset for an area's drawing
		std::optional<uint32_t> face;		 ///< for a face's drawing, which of its part's faces
		glm::vec2				coversMeters{0.0F};
		glm::vec2				viewBoxSize{0.0F}; ///< in the drawing's own units; zero when Unread
		/// |viewBox width / height over covered width / height - 1|, the number rule 7 holds within aspectTolerance.
		float	aspectDifference = 0.0F;
		Verdict verdict = Verdict::Unread;
		/// For TooLarge, what passes rule 13, as its error words it: "a viewBox unit maps to 1e+30 m, past 100 m".
		std::string limitProblem;
	};

	struct AreaPolygon {
		std::vector<glm::vec2>				outer; ///< vertex angle increasing from +X toward +Y
		std::vector<std::vector<glm::vec2>> holes; ///< wound the other way
	};

	/// An area's shapes, unioned, in the item's frame. Empty polygons: no area.
	struct ItemArea {
		std::string				 name; ///< empty for an unnamed one
		std::vector<AreaPolygon> polygons;
		/// The shapes it was made of, as written (or as the script added them), in order: where each came from.
		std::vector<AuthoredAreaShape> shapes;
		/// The use area the item has when it writes no <useAreas> (section 4.2).
		bool defaulted = false;
	};

	struct PartsAsset {
		std::vector<PartDefinition> parts;
		std::vector<PartPlacement>	placements;
		std::vector<ItemDrawing>	drawings;
		/// Every drawing use, ordered by file, as loading checked it; for the asset manager's drawings list.
		std::vector<DrawingUseCheck> drawingChecks;
		std::vector<ItemArea>		useAreas;
		ItemArea					clearance;
		/// The tallest top among the parts with height, the height sight and sorting read; 0 for a flat-only item.
		float bodyTopMeters = 0.0F;
		/// Each placement's footprint in the item's frame (turn 0), in the winding of its part's; empty for a part
		/// whose footprint rule 3 refused.
		std::vector<std::vector<glm::vec2>> placedFootprints;
		/// Placements by placements, row-major: whether two footprints overlap in plan (rule 9), and for those that
		/// do, +1 when the row's draws after the column's (it is above), -1 when before, 0 when neither is above.
		std::vector<bool>	planOverlap;
		std::vector<int8_t> planOrder;

		[[nodiscard]] bool overlapsInPlan(size_t first, size_t second) const { return planOverlap[first * placements.size() + second]; }
	};

	/// An item's height: the greatest top among its parts, flat ones included, each the height its view lifts that
	/// part's top to. 0 for an item with no parts. What the indoor height rule holds against the wall height
	/// (walls-with-height.md, section 12).
	[[nodiscard]] inline float partsHeightMeters(const PartsAsset& asset) {
		float height = 0.0F;
		for (const PartDefinition& part : asset.parts) {
			height = std::max(height, part.topMeters);
		}
		return height;
	}

	/// The tunables loading reads (rotatable-placed-items.md, section 18).
	struct PartsLoadConfig {
		const ViewConfig& view;
		/// The default use area's distance: `pathingClearanceMeters` in assets/config/construction/constraints.xml,
		/// which ConstructionRegistry reads after the definitions load, so its value is held here.
		float defaultUseDistanceMeters = 0.7F;
	};

	/// The largest colonist collider's radius: a use area has room when a disc this size fits in it.
	inline constexpr float kLargestColonistRadiusMeters = 0.3F;

	// Rule 13's bounds; the reasons are in rotatable-placed-items.md, section 5, rule 13.

	/// How far from zero a length a parts def writes may lie, and how far past what it covers a mapped drawing may reach.
	inline constexpr float kLargestPartsLengthMeters = 100.0F;
	/// The least a drawing's viewBox unit may map to; the most is kLargestPartsLengthMeters.
	inline constexpr float kSmallestDrawingUnitMeters = 1.0e-6F;
	/// The shortest a part with height may be: the collider's unit.
	inline constexpr float kShortestPartMeters = 0.001F;

	// Rule 16's caps: how much an item may hold, so that loading one always ends soon and in little memory. The shipped
	// items' largest are in rotatable-placed-items.md, section 5, rule 16.

	/// The most parts an item may have, and the most places it may put them.
	inline constexpr size_t kMostPlacements = 128;
	/// The most rule 9 may take to check the parts order: the turns where corners of two placements may line up, times the
	/// corners it goes over at each, both footprints of every pair.
	inline constexpr size_t kMostOrderSteps = 500'000'000;
	/// The most rule 12's views may take: how many there are (rule12Turns), times the corners of every placement's footprint.
	inline constexpr size_t kMostViewCorners = 100'000;
	/// The most steps every union of an item's outlines may take together: its collider's, those of each raised flat part
	/// placed (rule 4), its areas', and the one of its collider and clearance that placing it makes. A union takes kSnapSteps
	/// for each edge with each corner and crossing, to snap round them, and then, for each edge that leaves, a step for every
	/// edge in each grid cell its box may touch: counted from the edges snap rounding gave, so never less than it takes.
	inline constexpr size_t kMostUnionSteps = 2'000'000'000;
	inline constexpr size_t kSnapSteps = 128;
	/// The most shapes an item's use areas and clearance may hold together.
	inline constexpr size_t kMostAreaShapes = 256;
	/// The most points those shapes' outlines may come to, curves flattened and grown ones rounded.
	inline constexpr size_t kMostAreaPoints = 4096;
	/// The most edges rule 11 may sweep a colonist along, each use area's outline and the item's collider with it, added up:
	/// nearly every two of one area's sweeps can cross.
	inline constexpr size_t kMostSweptEdges = 768;
	/// The most points an item's drawings may hold once mapped, a drawing counted again for each size it covers.
	inline constexpr size_t kMostMappedPoints = 250'000;

	/// The most steps (kMostSweepSteps counts them) an item's drawings may take to fill together, each file counted every
	/// time it is filled: once as it is loaded for each part and area that uses it, and once in each of rule 12's views for
	/// each placement showing it. 4 drawings of the most steps.
	inline constexpr size_t kMostItemSweepSteps = 4 * kMostSweepSteps;

	/// The def elements a parts def may not have (rule 1).
	inline constexpr std::array<const char*, 6> kElementsPartsRefuses = {"svgPath", "worldHeight", "variantCount", "placement", "collision", "generator"};

	/// A rect footprint's faces by name, in the order of its edges (PartDefinition::faces). A round's faces have no names.
	inline constexpr std::array<const char*, 4> kRectFaceNames = {"back", "right", "front", "left"};

	/// A colour written `#RRGGBB`, opaque; nothing when it is written any other way.
	[[nodiscard]] std::optional<cedar::Color> parseRgbHexColor(std::string_view text);

	/// A colour as parseRgbHexColor reads it: `#RRGGBB` in capitals, its alpha left out.
	[[nodiscard]] std::string formatRgbHexColor(const cedar::Color& color);

	/// The convex hull of points, vertex angle increasing from +X toward +Y (monotone chain).
	[[nodiscard]] std::vector<glm::vec2> convexHull(std::vector<glm::vec2> points);

	/// The order hullOfSorted takes points in: by x, then by y.
	[[nodiscard]] inline bool beforeInHull(glm::vec2 left, glm::vec2 right) { return left.x != right.x ? left.x < right.x : left.y < right.y; }

	/// The hull convexHull gives, of points sorted by beforeInHull with no two alike, written to `hull`, which has room
	/// for twice as many. The answer is how many points the hull has.
	[[nodiscard]] size_t hullOfSorted(std::span<const glm::vec2> points, std::span<glm::vec2> hull);

	/// The y range a convex ring covers on the vertical line at `x`.
	[[nodiscard]] std::pair<float, float> ySpanAt(const std::vector<glm::vec2>& ring, float x);

	/// A placement's footprint turned with the item by `itemTurnRadians` (section 6.2), in the same winding.
	[[nodiscard]] std::vector<glm::vec2> turnedFootprint(const PartsAsset& asset, size_t placement, float itemTurnRadians);

	/// A parts def's reserved region (section 4.2): its collider unioned with its clearance, in the item's frame at
	/// turn 0. Empty for a def with neither.
	[[nodiscard]] std::vector<AreaPolygon> reservedRegion(const AssetDefinition& def);

	/// The pairs of the parts order (section 6.6) among placements whose footprints on the screen are
	/// `screenFootprints` (one a placement, turned with the item): entry i lists the placements that draw after
	/// placement i. Footprints that overlap in plan put the higher later; disjoint ones sharing a vertical screen line
	/// put the one further south later; the rest are unordered.
	[[nodiscard]] std::vector<std::vector<size_t>> partsDrawnAfter(const PartsAsset& asset, const std::vector<std::vector<glm::vec2>>& screenFootprints);

	/// The placements in the order they draw at a turn: a topological sort of partsDrawnAfter, ties broken by placement
	/// order. A cycle, which validation refuses (rule 9), leaves the rest in placement order.
	[[nodiscard]] std::vector<uint32_t> partsDrawOrder(const PartsAsset& asset, float itemTurnRadians);

	/// Reads a parts def's <parts>, <placements>, <useAreas>, <clearance>, <usePose>, and <partsScript>. What can't be read as
	/// written (a malformed number, an unknown element) is an error in `report`.
	[[nodiscard]] PartsAuthored readPartsXml(const pugi::xml_node& defNode, const std::string& defName, ValidationReport& report);

	/// Runs a parts def's <partsScript> on what the XML wrote: it may add parts, placements, and area shapes and
	/// change a part's footprint or heights. Returns the script's error; nothing when it ran.
	[[nodiscard]] std::optional<std::string> runPartsScript(const std::filesystem::path& script, PartsAuthored& authored);

	struct ResolvedParts {
		PartsAsset					asset;
		std::vector<CollisionShape> colliders; ///< the derived collider's rings (section 11.1), each a Polygon
		std::optional<UsePose>		usePose;   ///< the <usePose>, its parts found; unset for none or one naming no such part
	};

	/// Resolves what was written into the item, loading each drawing from `folder`, and checks it: every rule of
	/// section 5 that the def and its drawings decide, all but the view size (12), is an error (rule 8 a warning) in `report` naming the def, the part, and the face, area, or file. The collider's
	/// rings are checked by the registry's collision admission (rule 10).
	[[nodiscard]] ResolvedParts resolveParts(
		const PartsAuthored& authored, const std::filesystem::path& folder, const std::string& defName, const PartsLoadConfig& config,
		ValidationReport& report
	);

} // namespace assets
