#include "DrawingSystem.h"

#include "DrawingStatusHint.h"
#include "UserSettings.h"

#include <assets/ConstructionRegistry.h>
#include <assets/DetailLevels.h>
#include <assets/ViewConfig.h>
#include <construction/BuildableGround.h>
#include <construction/BuilderSpots.h>
#include <construction/ItemClearance.h>
#include <construction/LeastDistance.h>
#include <construction/OpeningGeometry.h>
#include <construction/RectangleSnap.h>
#include <construction/StructureFrame.h>
#include <construction/WallJoin.h>
#include <ecs/components/Location.h>
#include <ecs/components/Structure.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/components/StructureHealth.h>
#include <ecs/ChunkHolding.h>
#include <ecs/WorldSource.h>
#include <ecs/EntityPosition.h>
#include <ecs/components/Transform.h>
#include <ecs/systems/ConstructionSystem.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/PlacedItemSystem.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <offset/WallOffset.h>
#include <polygon/ChainSplice.h>
#include <polygon/Region.h>
#include <predicates/Predicates.h>
#include <cedar/primitives/Primitives.h>
#include <cedar/utils/Log.h>
#include <cedar/vector/Tessellator.h>
#include <world/rendering/OpeningDrawing.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <numeric>
#include <span>
#include <tuple>
#include <unordered_set>

namespace world_sim {

	namespace {

		using assets::ConstructionRegistry;
		using assets::StyleColor;
		namespace ec = construction;

		// Why nothing new is built onto a wall marked for demolition: no opening on it, no wall splitting it.
		constexpr const char* kWallBeingDemolished = "the wall is being demolished";

		// StyleColor (engine config, float rgba) -> cedar::Color (renderer rgba).
		cedar::Color toColor(StyleColor c) {
			return {c.r, c.g, c.b, c.a};
		}
		// Same, but with the alpha replaced — for colors whose alpha comes from a
		// progress ramp rather than the configured color's own alpha channel.
		cedar::Color toColor(StyleColor c, float alpha) {
			return {c.r, c.g, c.b, alpha};
		}

		// A foundation entity's Location: the build, haul, and
		// deconstruct goals all target it, so it must lie on the footprint, which the
		// area centroid of a concave outline (a U's notch) or of one with a hole does not.
		world::WorldPoint sitePosition(const world::PointRing& ring, const std::vector<world::PointRing>& holes) {
			const world::Frame		frame = ec::ringFrame(ring);
			geometry::RegionPolygon region{frame.millimeters(ring), {}};
			for (const world::PointRing& hole : holes) {
				region.holes.push_back(frame.millimeters(hole));
			}
			const geometry::Vec2d mm = geometry::interiorPoint(region);
			const double		  mmPerM = static_cast<double>(geometry::kMillimetersPerMeter);
			return frame.point(glm::dvec2{mm.x / mmPerM, mm.y / mmPerM});
		}

		// How many items a floor or a wall of an area needs: whole ones, and one at least. Its corners are rounded to places,
		// which may leave the area a little over what was drawn, and that little never costs an item.
		uint32_t itemsFor(double areaSquareMeters, double perimeterMeters, double itemsPerSquareMeter) {
			if (areaSquareMeters <= 0.0 || itemsPerSquareMeter <= 0.0) {
				return 0;
			}
			const double roundedOver = perimeterMeters * static_cast<double>(ec::kRoundingMm) / static_cast<double>(geometry::kMillimetersPerMeter);
			return static_cast<uint32_t>(std::max(1.0, std::ceil((areaSquareMeters - roundedOver) * itemsPerSquareMeter)));
		}

		uint32_t itemsForWall(double lengthMeters, const assets::ThicknessPreset& preset, const assets::MaterialDef& material) {
			const double thickness = static_cast<double>(preset.thicknessMeters);
			return itemsFor(
				lengthMeters * thickness,
				2.0 * (lengthMeters + thickness),
				static_cast<double>(material.costRatePerSquareMeter) * static_cast<double>(preset.costMultiplier)
			);
		}

		// Area-driven foundation sizing, the one formula for spawn and in-place
		// resize. Invariant: the manifest defName IS the material name; construction
		// config keys materials by name and the haul chain resolves items by that
		// same name, so the two stay aligned by design.
		struct FoundationSizing {
			uint32_t requiredQty = 0;
			float	 workTotal = 0.0F;
			float	 maxHp = 0.0F;
		};

		FoundationSizing sizeFoundation(const geometry::RegionRings& region, const std::string& materialName) {
			FoundationSizing sizing;
			const auto*		 material = ConstructionRegistry::Get().getMaterial(materialName);
			if (material == nullptr) {
				return sizing;
			}
			const double area = geometry::regionAreaSquareMeters(region);
			const auto	 areaSquareMeters = static_cast<float>(area);
			double		 perimeterMeters = 0.0;
			for (const geometry::Ring& ring : region) {
				perimeterMeters += ec::ringPerimeterMeters(ring);
			}
			sizing.requiredQty = itemsFor(area, perimeterMeters, static_cast<double>(material->costRatePerSquareMeter));
			sizing.workTotal = areaSquareMeters * material->workRatePerSquareMeter;
			sizing.maxHp = areaSquareMeters * material->hp;
			return sizing;
		}

		// Fill a screen-space polygon of any simple shape (concave included), its outer
		// loop then its holes, wound the other way, through the renderer tessellator, the
		// same triangulation the committed foundation cache and the rooms overlay use.
		void fillPolygon(std::span<const cedar::VectorPath> loops, cedar::Color color, const char* id, int zIndex) {
			// Scratch mesh reused across calls (several per visible ring per frame);
			// drawTriangles copies before returning.
			static thread_local cedar::TessellatedMesh mesh;
			cedar::Tessellator						  tessellator;
			if (!(loops.size() == 1 ? tessellator.Tessellate(loops.front(), mesh) : tessellator.Tessellate(loops, mesh)) ||
				mesh.indices.size() < 3) {
				return;
			}
			cedar::Primitives::drawTriangles({
				.vertices = mesh.vertices.data(),
				.indices = mesh.indices.data(),
				.vertexCount = mesh.vertices.size(),
				.indexCount = mesh.indices.size(),
				.color = color,
				.id = id,
				.key = zIndex,
			});
		}

		void fillPolygon(std::span<const cedar::Vec2> screen, cedar::Color color, const char* id, int zIndex) {
			const cedar::VectorPath loop{std::vector<cedar::Vec2>(screen.begin(), screen.end()), true};
			fillPolygon(std::span(&loop, 1), color, id, zIndex);
		}

		// Chains and openings are checked as a strip this wide along each segment. One shorter than
		// kChainSeenMinLengthMeters is its end points alone, as a strip's corners are whole millimetres.
		constexpr float kChainSeenHalfWidthMeters = 0.05F;
		constexpr float kChainSeenMinLengthMeters = 0.01F;

		// A closed foundation needs this many points.
		constexpr std::size_t kMinClosingShapePoints = 3;

		// Modify's target outline is drawn this much wider than a preview line, in the shape guide colour.
		constexpr float kModifyTargetWidthFactor = 1.5F;

		// How far from a placed point to look for the foundation whose edge it is on: past any rounding.
		constexpr double kOnEdgeReachMeters = 0.01;

		// Add `from`'s quantities into `into`, per defName.
		void addManifest(std::vector<std::pair<std::string, uint32_t>>& into, const std::vector<std::pair<std::string, uint32_t>>& from) {
			for (const auto& [defName, qty] : from) {
				auto it = std::find_if(into.begin(), into.end(), [&defName](const auto& entry) { return entry.first == defName; });
				if (it != into.end()) {
					it->second += qty;
				} else {
					into.emplace_back(defName, qty);
				}
			}
		}

		// What the screen shows, padded by `marginMeters`, in `frame`'s metres.
		cedar::Rect visibleIn(const world::Frame& frame, const world::VisibleGround& visible, float marginMeters) {
			const world::GroundBox box = visible.boxFrom(frame.point(glm::dvec2(0.0)));
			const glm::vec2		   low(box.low);
			return {
				low.x - marginMeters,
				low.y - marginMeters,
				static_cast<float>(box.size.x) + 2.0F * marginMeters,
				static_cast<float>(box.size.y) + 2.0F * marginMeters,
			};
		}

		// Why commitRemoval refused, in the validator's words where it has them.
		std::string removalRefusal(ec::CommitStatus status) {
			switch (status) {
				case ec::CommitStatus::ExtensionPending:
					return construction::validationReason(construction::ValidationCode::ExtensionPending);
				case ec::CommitStatus::RemovalPending:
					return construction::validationReason(construction::ValidationCode::RemovalPending);
				case ec::CommitStatus::UnknownFoundation:
					return construction::validationReason(construction::ValidationCode::FoundationNotFound);
				case ec::CommitStatus::TargetNotBuilt:
					return "the foundation is not built";
				case ec::CommitStatus::OverlapsExisting:
					return construction::validationReason(construction::ValidationCode::OverlapsExisting);
				case ec::CommitStatus::NotSimple:
					return construction::validationReason(construction::ValidationCode::SelfIntersects);
				default:
					return "not a valid shape";
			}
		}

		// `quantity` shared by `lengths` (whole millimetres, adding up to `totalLength`), whole units that add up
		// to it exactly: each share rounded down, then the units left over one each to the largest remainders,
		// compared in whole numbers, the piece earlier in `lengths` first on a tie.
		std::vector<uint32_t> shareByLength(uint32_t quantity, const std::vector<std::int64_t>& lengths, std::int64_t totalLength) {
			std::vector<uint32_t>	  shares(lengths.size(), 0U);
			std::vector<std::int64_t> remainders(lengths.size(), 0);
			uint32_t				  handed = 0;
			for (std::size_t index = 0; index < lengths.size(); ++index) {
				const std::int64_t scaled = static_cast<std::int64_t>(quantity) * lengths[index];
				shares[index] = static_cast<uint32_t>(scaled / totalLength);
				remainders[index] = scaled % totalLength;
				handed += shares[index];
			}
			std::vector<std::size_t> order(lengths.size());
			for (std::size_t index = 0; index < order.size(); ++index) {
				order[index] = index;
			}
			std::ranges::stable_sort(order, [&remainders](std::size_t left, std::size_t right) { return remainders[left] > remainders[right]; });
			for (std::size_t rank = 0; handed < quantity; ++rank) {
				++shares[order[rank]];
				++handed;
			}
			return shares;
		}

	} // namespace

	DrawingSystem::DrawingSystem(const Args& args)
		: ecsWorld_(args.world),
		  validColor_(args.validColor),
		  invalidColor_(args.invalidColor),
		  accentColor_(args.accentColor),
		  camera_(args.camera),
		  navigation_(args.navigation),
		  callbacks_(args.callbacks) {}

	const ecs::PlayerVisibilitySystem* DrawingSystem::visibilityGate() const {
		return ecsWorld_ != nullptr ? ecs::PlayerVisibilitySystem::gate(*ecsWorld_) : nullptr;
	}

	bool DrawingSystem::pointSeen(cedar::Vec2 p) const {
		const ecs::PlayerVisibilitySystem* visibility = visibilityGate();
		return visibility == nullptr || visibility->isSeen(frame_.point(p));
	}

	bool DrawingSystem::areaSeen(const world::PointRing& ring) const {
		const ecs::PlayerVisibilitySystem* visibility = visibilityGate();
		return visibility == nullptr || visibility->covers(ring);
	}

	bool DrawingSystem::chainSeen(const std::vector<cedar::Vec2>& pts) const {
		const ecs::PlayerVisibilitySystem* visibility = visibilityGate();
		if (visibility == nullptr) {
			return true;
		}
		for (const cedar::Vec2 point : pts) {
			if (!visibility->isSeen(frame_.point(point))) {
				return false;
			}
		}
		for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
			const glm::vec2 from = pts[i];
			const glm::vec2 to = pts[i + 1];
			const float		length = glm::distance(from, to);
			if (length < kChainSeenMinLengthMeters) {
				continue;
			}
			const glm::vec2 side = glm::vec2{from.y - to.y, to.x - from.x} / length * kChainSeenHalfWidthMeters;
			if (!visibility->covers(worldPoints({from + side, to + side, to - side, from - side}))) {
				return false;
			}
		}
		return true;
	}

	bool DrawingSystem::openingSeen(float widthMeters) const {
		const auto* segment = constructionWorld_.getSegment(openingSnap_.segment);
		const auto* start = segment != nullptr ? constructionWorld_.getVertex(segment->v0) : nullptr;
		const auto* end = segment != nullptr ? constructionWorld_.getVertex(segment->v1) : nullptr;
		if (start == nullptr || end == nullptr) {
			return true;
		}
		const cedar::Vec2 from = frame_.meters(start->point);
		const cedar::Vec2 to = frame_.meters(end->point);
		const float			   length = std::hypot(to.x - from.x, to.y - from.y);
		if (length < kChainSeenMinLengthMeters) {
			return pointSeen(cursor_);
		}
		const float alongX = (to.x - from.x) / length * widthMeters * 0.5F;
		const float alongY = (to.y - from.y) / length * widthMeters * 0.5F;
		return chainSeen({{cursor_.x - alongX, cursor_.y - alongY}, {cursor_.x + alongX, cursor_.y + alongY}});
	}

	std::string DrawingSystem::cursorGroundReason() const {
		if (activeTool_ == ToolKind::Wall && !wallSegmentRefusal_.empty()) {
			return wallSegmentRefusal_;
		}
		if (!pointSeen(cursor_)) {
			return "the area is unexplored";
		}
		if (construction::tooCloseToPole(frame_.point(cursor_))) {
			return ec::validationReason(ec::ValidationCode::TooCloseToPole);
		}
		return "not on buildable ground";
	}

	bool DrawingSystem::pointOnBuildableGround(cedar::Vec2 p) const {
		// A Modify point on or inside the target builds nothing new, matching the commit
		// gate, which checks only the ground an addition adds (its piece). A cut's builds
		// nothing in a courtyard either.
		const auto onTarget = [&] {
			const auto*							target = activeTool_ == ToolKind::FoundationModify ? constructionWorld_.get(modifyTarget_) : nullptr;
			const std::optional<geometry::RegionPolygon> region = target != nullptr ? ec::inFrame(frame_, constructionWorld_, *target) : std::nullopt;
			const geometry::Vec2i64						 point = ec::nearestMillimeter(p);
			if (!region) {
				return false;
			}
			const geometry::RegionRings covered =
				modifySubtracting() ? geometry::RegionRings(region->outer) : geometry::RegionRings(*region);
			return geometry::ringHolding(*region, point) || geometry::pointInRegion(point, covered) != geometry::PointInPolygon::Outside;
		};
		if (construction::tooCloseToPole(frame_.point(p)) && !onTarget()) {
			return false;
		}
		if (!pointSeen(p)) {
			return false;
		}
		// No nav system wired (headless/test): validity is owned elsewhere; mirror the dev verbs' permissive
		// fallback. A vertex may sit over a clearable entity: a foundation clears its footprint before
		// anything is built on it, a wall included, so only the terrain is read.
		if (navigation_ == nullptr) {
			return true;
		}
		return onTarget() || navigation_->isPointBuildableOnceCleared(frame_.point(p));
	}

	std::vector<world::WorldPoint> DrawingSystem::worldPoints(const std::vector<cedar::Vec2>& frameMeters) const {
		std::vector<world::WorldPoint> points;
		points.reserve(frameMeters.size());
		for (const cedar::Vec2 point : frameMeters) {
			points.push_back(frame_.point(point));
		}
		return points;
	}

	world::PointRing DrawingSystem::previewOutline() const {
		if (!rectangleCorners_.empty()) {
			return worldPoints(rectangleCorners_);
		}
		if (points_.empty() || (activeTool_ != ToolKind::Foundation && activeTool_ != ToolKind::FoundationModify)) {
			return {};
		}
		world::PointRing outline = worldPoints(points_);
		if (followingPointer_) {
			outline.push_back(frame_.point(cursor_));
		}
		return outline;
	}

	cedar::Vec2 DrawingSystem::screenOf(cedar::Vec2 frameMeters, int viewportWidth, int viewportHeight) const {
		return camera_->worldToScreen(frame_.point(frameMeters), viewportWidth, viewportHeight, kPixelsPerMeter);
	}

	cedar::Vec2 DrawingSystem::placedPoint(const construction::SnapResult& snap) const {
		return ec::metersFloatOf(construction::committedPoint(snap));
	}

	std::optional<cedar::Vec2> DrawingSystem::followPointer(world::WorldPoint pointer) {
		const bool gesture = !points_.empty() || rectangleGesture_.pending();
		if (!gesture) {
			const world::Frame at = constructionWorld_.frameAt(pointer);
			if (!(at == frame_)) {
				frame_ = at;
				snapMemoValid_ = false;
			}
		} else if (!frame_.reaches(pointer)) {
			return std::nullopt;
		}
		return frame_.meters(pointer);
	}

	bool DrawingSystem::footprintBuildable(const world::PointRing& ring) const {
		return navigation_ == nullptr || navigation_->isAreaBuildableOnceCleared(ring);
	}

	std::string DrawingSystem::placementRefusal(const std::vector<cedar::Vec2>& footprint) const {
		// Placement gate (the SAME check the /api/dev verbs use): terrain only, a foundation's area or a
		// wall chain's line, since what stands on the ground is cleared from the foundation before
		// anything is built on it. One blocked part refuses the whole placement (commit nothing).
		const bool wall = activeTool_ == ToolKind::Wall;
		if (!(wall ? chainSeen(footprint) : areaSeen(worldPoints(footprint)))) {
			return "the area is unexplored";
		}
		if (navigation_ != nullptr &&
			!(wall ? navigation_->isLineBuildableOnceCleared(worldPoints(footprint)) : footprintBuildable(worldPoints(footprint)))) {
			return "not on buildable ground";
		}
		return {};
	}

	bool DrawingSystem::requirePlaceable(const std::vector<cedar::Vec2>& footprint, const char* what) {
		const std::string refusal = placementRefusal(footprint);
		if (refusal.empty()) {
			return true;
		}
		if (callbacks_.onToast) {
			callbacks_.onToast("Can't build here", std::string(what) + ": " + refusal);
		}
		return false;
	}

	void DrawingSystem::startTool(ToolKind tool) {
		state_ = DrawingState::Drawing;
		activeTool_ = tool;
		clearWallChain();
		lastPlacement_.reset();
		cancelPress();
		pause();
		if (callbacks_.onToolActive) {
			callbacks_.onToolActive(true);
		}
	}

	void DrawingSystem::activateFoundationTool() {
		startTool(ToolKind::Foundation);
		LOG_INFO(Game, "Freeform foundation tool activated (material=%s)", activeMaterial_.c_str());
	}

	void DrawingSystem::activateRectangleTool() {
		startTool(ToolKind::FoundationRectangle);
		LOG_INFO(Game, "Rectangle foundation tool activated (material=%s)", activeMaterial_.c_str());
	}

	void DrawingSystem::pickFoundationTool(assets::FoundationTool tool) {
		// Recorded even with `tool` already on: a preset may have named the other one since.
		UserSettings::Get().drawing.foundationTool = tool;
		if (activeFoundationTool() == tool) {
			return;
		}
		if (tool == assets::FoundationTool::Rectangle) {
			activateRectangleTool();
		} else {
			activateFoundationTool();
		}
	}

	void DrawingSystem::followFoundationToolSetting() {
		const std::optional<assets::FoundationTool> active = activeFoundationTool();
		if (!active || !points_.empty() || rectangleGesture_.pending()) {
			return;
		}
		pickFoundationTool(UserSettings::Get().drawing.foundationTool);
	}

	std::optional<assets::FoundationTool> DrawingSystem::activeFoundationTool() const {
		if (!isActive()) {
			return std::nullopt;
		}
		switch (activeTool_) {
			case ToolKind::FoundationRectangle:
				return assets::FoundationTool::Rectangle;
			case ToolKind::Foundation:
				return assets::FoundationTool::Freeform;
			case ToolKind::FoundationModify:
			case ToolKind::Wall:
			case ToolKind::Opening:
				return std::nullopt;
		}
		return std::nullopt;
	}

	void DrawingSystem::activateWallTool() {
		startTool(ToolKind::Wall);
		LOG_INFO(Game, "Wall tool activated (material=%s, preset=%s)", activeMaterial_.c_str(), activeThicknessPreset_.c_str());
	}

	void DrawingSystem::activateOpeningTool(const std::string& openingType) {
		activeOpeningType_ = openingType;
		startTool(ToolKind::Opening);
		LOG_INFO(Game, "Opening tool activated (type=%s, thickness=%s)", activeOpeningType_.c_str(), activeOpeningThickness().c_str());
	}

	void DrawingSystem::setActiveOpeningThickness(const std::string& preset) {
		pickedOpeningThickness_ = preset;
		// The ghost on screen is the old pick's: judge the wall under the pointer again.
		if (activeTool_ == ToolKind::Opening && followingPointer_) {
			handleOpeningMove(pointerWorld_);
		}
	}

	const std::string& DrawingSystem::activeOpeningThickness() const {
		return pickedOpeningThickness_ ? *pickedOpeningThickness_ : ConstructionRegistry::Get().defaultOpeningThickness();
	}

	void DrawingSystem::setSubtractToggle(bool subtract) {
		subtractToggle_ = subtract;
		if (!isActive() || activeTool_ != ToolKind::FoundationModify || !followingPointer_) {
			return;
		}
		lastValidation_ = snapMemoValidation_;
		// A courtyard's ground is asked about for an addition alone.
		cursorOffBuildableGround = !pointOnBuildableGround(cursor_);
		willClose_ = false;
		refreshModifyPreview();
		pendingClose_ = willClose_ ? closeVerdict() : CloseVerdict{};
	}

	void DrawingSystem::activateModifyTool(ec::FoundationId target) {
		if (constructionWorld_.get(target) == nullptr) {
			return;
		}
		modifyTarget_ = target;
		subtractToggle_ = false;
		subtractHeld_ = false;
		startTool(ToolKind::FoundationModify);
		LOG_INFO(Game, "Modify tool activated on foundation #%llu", static_cast<unsigned long long>(target));
	}

	void DrawingSystem::deactivate() {
		state_ = DrawingState::Idle;
		clearWallChain();
		cancelPress();
		modifyTarget_ = construction::kInvalidFoundation;
		subtractHeld_ = false;
		lastPlacement_.reset();
		pause();
		if (callbacks_.onToolActive) {
			callbacks_.onToolActive(false);
		}
	}

	void DrawingSystem::pause() {
		followingPointer_ = false;
		lastSnap_ = {};
		lastValidation_ = {};
		willClose_ = false;
		pendingClose_ = {};
		cursorOffBuildableGround = false;
		wallSegmentRefusal_.clear();
		wallCommitRefusal_.clear();
		wallPointHost_ = ec::kInvalidFoundation;
		rectangleCorners_.clear();
		rectangleLabel_.clear();
		rectangleSnapKind_ = construction::RectangleSnapKind::None;
		modifyTargetRefusal_ = {};
		modifyPreview_ = {};
		cursorAttachMm_.reset();
		openingSnap_ = {};
		openingValidation_ = {};
		openingUnexplored_ = false;
		openingHostDemolishing_ = false;
	}

	void DrawingSystem::setActiveMaterial(const std::string& material) {
		activeMaterial_ = material;
	}

	void DrawingSystem::handleMouseMove(float screenX, float screenY, int viewportW, int viewportH, bool freeform, bool ctrl) {
		if (state_ != DrawingState::Drawing || camera_ == nullptr) {
			return;
		}
		const bool modifying = activeTool_ == ToolKind::FoundationModify;
		if (modifying) {
			// Ctrl and Alt together are AltGr on many keyboards: neither is read then.
			const bool altGr = ctrl && freeform;
			subtractHeld_ = ctrl && !altGr;
			freeform = freeform && !altGr;
		}
		const std::optional<cedar::Vec2> followed =
			followPointer(camera_->screenToWorld(screenX, screenY, viewportW, viewportH, kPixelsPerMeter));
		if (!followed) {
			return;
		}
		followingPointer_ = true;
		const cedar::Vec2 world = *followed;
		pointerWorld_ = world;
		// A rest, once the pointer leaves it, is over: coming back to the same spot is a move like any other.
		if (pointerLeftLastPlacement()) {
			lastPlacement_.reset();
		}

		if (activeTool_ == ToolKind::Wall) {
			handleWallMove({world.x, world.y}, freeform);
			return;
		}
		if (activeTool_ == ToolKind::Opening) {
			handleOpeningMove({world.x, world.y});
			return;
		}
		if (activeTool_ == ToolKind::FoundationRectangle) {
			handleRectangleMove({world.x, world.y}, freeform);
			return;
		}
		if (modifying && constructionWorld_.get(modifyTarget_) == nullptr) {
			deactivate(); // the target was demolished or merged away under the tool
			return;
		}

		auto&			  registry = ConstructionRegistry::Get();
		const SnapMemoKey key = snapMemoKey({world.x, world.y}, freeform, nullptr);
		if (!reuseSnapMemo(key)) {
			const assets::SnappingConfig snapping = snappingAtZoom();
			const ec::SnapEngine		 snap(snapping, constructionWorld_, frame_);
			snapMemoResult_ = snap.snap(
				points_,
				key.cursorWorld,
				ec::SnapInput{
					.aids = key.aids,
					.freeform = freeform,
					// Modify has no close on its first point: its chain ends on the outline.
					.originCloseRadiusMeters = modifying ? 0.0F : effectiveOriginCloseRadiusMeters(),
				}
			);
			snapMemoAttachMm_ =
				modifying ? attachToTarget(modifyTarget_, points_.empty() ? std::nullopt : modifyStartMm_, snapMemoResult_, snapping) : std::nullopt;
			snapMemoEdgeClose_ = modifying ? geometry::Ring{} : closeOnEdge(snapMemoResult_, snapping);
			const ec::ConstructionValidator validator(registry.constraints(), constructionWorld_, frame_);
			snapMemoValidation_ =
				modifying ? validator.validateModifyPoint(
								modifyTarget_, modifyChainMm(), snapMemoAttachMm_.value_or(construction::committedPoint(snapMemoResult_))
							)
						  : validator.validatePoint(ec::nearestMillimeters(points_), construction::committedPoint(snapMemoResult_));
			if (!snapMemoValidation_.ok()) {
				snapMemoEdgeClose_.clear();
			}
		}
		lastSnap_ = snapMemoResult_;
		cursor_ = placedPoint(lastSnap_);
		cursorAttachMm_ = snapMemoAttachMm_;
		lastValidation_ = snapMemoValidation_;

		// Live nav feedback: is the snapped cursor itself off buildable ground? Drives the
		// red preview (see render). The commit gate re-checks the whole footprint regardless.
		cursorOffBuildableGround = !pointOnBuildableGround(cursor_);

		willClose_ = false;
		if (modifying) {
			refreshModifyPreview();
		} else if (!snapMemoEdgeClose_.empty()) {
			willClose_ = true;
		} else if (points_.size() >= kMinClosingShapePoints) {
			// "Snap not block": with a closeable shape, a click near the start that would
			// otherwise be rejected closes instead of erroring -- but only when the closed
			// shape is itself valid (never rescue-close into a bad foundation). The explicit
			// origin-close is the SnapKind::Origin case and needs no validity check.
			if (lastSnap_.closesShape()) {
				willClose_ = true;
			} else if (!lastValidation_.ok() && nearStartVertex(cursor_, closeRescueRadiusMeters())) {
				willClose_ = closedShapeCheck().accepted;
			}
		}
		pendingClose_ = willClose_ ? closeVerdict() : CloseVerdict{};
	}

	bool DrawingSystem::handleClick(float screenX, float screenY, int viewportW, int viewportH, bool freeform, bool ctrl) {
		if (state_ != DrawingState::Drawing || camera_ == nullptr) {
			return false;
		}

		// Refresh snap/validity at the exact click position so a click commits the
		// same point the preview showed, and Modify reads Ctrl as it is at the click.
		handleMouseMove(screenX, screenY, viewportW, viewportH, freeform, ctrl);

		if (activeTool_ == ToolKind::Wall) {
			return handleWallClick(pointerWorld_, freeform, ctrl);
		}
		if (activeTool_ == ToolKind::Opening) {
			return handleOpeningClick(pointerWorld_);
		}
		if (activeTool_ == ToolKind::FoundationRectangle) {
			const bool pressPlacedCorner = rectanglePressPlacedCorner_;
			rectanglePressPlacedCorner_ = false;
			const std::optional<GestureRelease> released =
				rectangleGesture_.release({screenX, screenY}, ConstructionRegistry::Get().snapping().doubleClickDistancePx);
			if (!released) {
				return true; // its press landed on the interface: the release does nothing
			}
			if (pressPlacedCorner && released->end == GestureEnd::Click) {
				return true; // a click, not a drag: the first corner waits for the second click
			}
			if (!rectangleCorners_.empty()) {
				commitShape();
			}
			return true;
		}

		// Modify commits when the snapped point lands on the outline after the first point.
		if (activeTool_ == ToolKind::FoundationModify && willClose_) {
			commitModify();
			return true;
		}

		// Close the shape when the click resolves to a close: the explicit origin-close, a point
		// back on the edge the shape started on, or the near-start "snap not block" rescue. willClose_ was set by
		// handleMouseMove (called above) and already requires a valid closed ring for the
		// rescue case, so this never closes into an invalid foundation.
		if (willClose_) {
			commitShape();
			return true;
		}

		if (!clickVerdict().proposed) {
			return true;
		}

		// Reject the point if it would violate a hard per-vertex constraint.
		if (!lastValidation_.ok()) {
			if (callbacks_.onToast) {
				const char* title = activeTool_ == ToolKind::FoundationModify ? "Can't modify foundation" : "Invalid point";
				callbacks_.onToast(title, ec::validationReason(lastValidation_.code));
			}
			return true; // consumed: the click was a deliberate (rejected) action
		}

		// Nav gate: refuse a vertex that lands on genuinely unbuildable ground (water or off-mesh).
		// A vertex over a clearable entity is allowed (pointOnBuildableGround reads the terrain only).
		// The whole-footprint re-check on commit
		// (requirePlaceable) still catches an edge or interior that crosses water between two vertices.
		if (cursorOffBuildableGround) {
			if (callbacks_.onToast) {
				callbacks_.onToast("Can't build here", "foundation: " + cursorGroundReason());
			}
			return true;
		}

		// Modify's first point keeps the millimetre the tool landed it on; the float is for drawing.
		if (activeTool_ == ToolKind::FoundationModify && points_.empty()) {
			modifyStartMm_ = cursorAttachMm_;
		}
		points_.push_back(cursor_);
		recordPlacement();
		return true;
	}

	bool DrawingSystem::cancel() {
		if (state_ != DrawingState::Drawing) {
			return false;
		}

		if (activeTool_ == ToolKind::Wall) {
			// Walls are an open chain: Esc ENDS the chain, committing whatever segments
			// are in progress. With a single point (or none) there is nothing to commit,
			// so it just clears; an empty chain then exits the tool.
			if (points_.size() >= 2) {
				commitWallChain();
				return true;
			}
			if (!points_.empty()) {
				clearWallChain();
				lastValidation_ = {};
				return true;
			}
			deactivate();
			return true;
		}

		if (activeTool_ == ToolKind::Opening) {
			// The opening tool has no in-progress state to discard (each click is a
			// one-shot placement), so Esc / right-click exits the tool.
			deactivate();
			return true;
		}

		if (!points_.empty()) {
			// Esc / right-click with points in progress: discard the shape, stay in
			// the tool (matches the design: a second Esc, now empty, exits).
			endFoundationShape();
			return true;
		}
		// Nothing in progress: exit the tool.
		deactivate();
		return true;
	}

	void DrawingSystem::endFoundationShape() {
		points_.clear();
		lastValidation_ = {};
		willClose_ = false;
		pendingClose_ = {};
		modifyPreview_ = {};
		clearRectangle();
		followFoundationToolSetting();
	}

	bool DrawingSystem::rightClick() {
		if (state_ != DrawingState::Drawing) {
			return false;
		}
		if (activeTool_ != ToolKind::Wall) {
			return cancel();
		}
		finishChain();
		deactivate();
		return true;
	}

	bool DrawingSystem::finishChain() {
		if (state_ != DrawingState::Drawing || activeTool_ != ToolKind::Wall) {
			return false;
		}
		if (points_.size() >= 2) {
			commitWallChain();
			return true;
		}
		// One or zero points: nothing to commit, just reset the chain.
		clearWallChain();
		lastValidation_ = {};
		return true;
	}

	bool DrawingSystem::removeLastPoint() {
		if (state_ != DrawingState::Drawing || points_.empty()) {
			return false;
		}
		points_.pop_back();
		// wallHomes_ holds one entry per click, so the removed point's entry goes with it.
		if (!wallHomes_.empty()) {
			wallHomes_.pop_back();
			wallHomeChoice_.reset();
		}
		lastPlacement_.reset();
		lastValidation_ = {};
		willClose_ = false;		// recomputed on the next move; don't leave a stale closing halo
		cursorOffBuildableGround = false; // recomputed on the next move
		wallSegmentRefusal_.clear();
		wallCommitRefusal_.clear();
		wallPointHost_ = ec::kInvalidFoundation;
		modifyPreview_ = {};
		pendingClose_ = {};
		if (points_.empty()) {
			// Once empty, the next first click re-picks the chain's host. A rectangle's first corner was its
			// only point.
			clearWallChain();
			clearRectangle();
			followFoundationToolSetting();
		}
		return true;
	}

	void DrawingSystem::clearRectangle() {
		rectangleCorners_.clear();
		rectangleLabel_.clear();
		cancelPress();
	}

	bool DrawingSystem::handlePress(float screenX, float screenY, int viewportW, int viewportH, bool freeform) {
		if (!isRectangleTool() || camera_ == nullptr) {
			return false;
		}
		handleMouseMove(screenX, screenY, viewportW, viewportH, freeform);
		rectangleGesture_.press({screenX, screenY});
		rectanglePressPlacedCorner_ = false;
		if (!points_.empty()) {
			return true; // a corner is waiting: this press's release places the opposite one
		}
		if (cursorOffBuildableGround) {
			rectangleGesture_.cancel();
			if (callbacks_.onToast) {
				callbacks_.onToast("Can't build here", "foundation: " + cursorGroundReason());
			}
			return true;
		}
		points_.push_back(cursor_);
		rectanglePressPlacedCorner_ = true;
		handleMouseMove(screenX, screenY, viewportW, viewportH, freeform);
		return true;
	}

	void DrawingSystem::cancelPress() {
		rectangleGesture_.cancel();
		rectanglePressPlacedCorner_ = false;
	}

	void DrawingSystem::handleRectangleMove(cedar::Vec2 world, bool freeform) {
		auto&			  registry = ConstructionRegistry::Get();
		const SnapMemoKey key = snapMemoKey(world, freeform, nullptr);
		if (!reuseSnapMemo(key)) {
			const std::optional<geometry::Vec2i64> firstCorner =
				points_.empty() ? std::nullopt : std::optional(ec::nearestMillimeter(points_.front()));
			const construction::RectangleCornerSnap corner =
				construction::snapRectangleCorner(constructionWorld_, frame_, snappingAtZoom(), key.aids, world, firstCorner, freeform);
			snapMemoResult_ = construction::SnapResult{
				.point = corner.point,
				.construction = construction::SnapConstruction{.from = corner.placed, .offsetMillimeters = {}},
			};
			snapMemoRectangleSnapKind_ = corner.kind;
			snapMemoValidation_ = {};
			snapMemoRectangleCorners_.clear();
			snapMemoRectangleLabel_.clear();
			if (!points_.empty()) {
				if (const std::optional<construction::RectangleShape> rectangle = construction::rectangleFromCorners(*firstCorner, corner.placed)) {
					const construction::RectangleShape beside =
						construction::rectangleBeside(constructionWorld_, frame_, *rectangle, /*turns=*/!freeform);
					snapMemoRectangleCorners_ = ec::metersFloatOf(beside.ring);
					snapMemoRectangleLabel_ = beside.label;
				}
			}
		}
		lastSnap_ = snapMemoResult_;
		rectangleSnapKind_ = snapMemoRectangleSnapKind_;
		cursor_ = placedPoint(lastSnap_);
		lastValidation_ = snapMemoValidation_;
		cursorOffBuildableGround = !pointOnBuildableGround(cursor_);

		rectangleCorners_ = snapMemoRectangleCorners_;
		rectangleLabel_ = snapMemoRectangleLabel_;
		willClose_ = !rectangleCorners_.empty();
		pendingClose_ = willClose_ ? closeVerdict() : CloseVerdict{};
	}

	float DrawingSystem::pixelsPerWorldMeter() const {
		const float zoom = (camera_ != nullptr) ? camera_->zoom() : 1.0F;
		return kPixelsPerMeter * (zoom > 0.0F ? zoom : 1.0F);
	}

	assets::SnappingConfig DrawingSystem::snappingAtZoom() const {
		return assets::snappingAtScale(ConstructionRegistry::Get().snapping(), pixelsPerWorldMeter());
	}

	float DrawingSystem::effectiveOriginCloseRadiusMeters() const {
		return snappingAtZoom().originCloseRadiusMeters;
	}

	DrawingSystem::SnapMemoKey
	DrawingSystem::snapMemoKey(cedar::Vec2 cursorWorld, bool freeform, const assets::ThicknessPreset* preset) const {
		return SnapMemoKey{
			.tool = activeTool_,
			.cursorWorld = cursorWorld,
			.aids = UserSettings::Get().drawingAids(),
			.worldVersion = constructionWorld_.version(),
			.freeform = freeform,
			.zoom = camera_ != nullptr ? camera_->zoom() : 0.0F,
			.preset = preset,
			.wallHost = wallHost_,
			.modifyTarget = modifyTarget_,
			.placedItemsRevision = placedItemsRevision(),
		};
	}

	std::uint64_t DrawingSystem::placedItemsRevision() const {
		const ecs::PlacedItemSystem* items = ecsWorld_ != nullptr ? ecsWorld_->tryGetSystem<ecs::PlacedItemSystem>() : nullptr;
		return items != nullptr ? items->items().revision() : 0;
	}

	bool DrawingSystem::reuseSnapMemo(const SnapMemoKey& key) {
		if (snapMemoValid_ && key == snapMemoKey_ && points_ == snapMemoPoints_) {
			return true;
		}
		snapMemoValid_ = true;
		snapMemoKey_ = key;
		snapMemoPoints_ = points_;
		snapMemoClosedShape_.reset();
		++snapEvaluationCount_;
		return false;
	}

	DrawingFeedbackInput DrawingSystem::feedbackInput(
		const assets::PreviewStyle&		   style,
		int								   viewportWidth,
		int								   viewportHeight,
		float							   uiScale,
		const MeasureTextSize&			   measure,
		const std::optional<FeedbackLabel>& refusal
	) const {
		const PreviewVerdict verdict = previewVerdict();
		std::optional<FeedbackBox> keepClear;
		if (refusal) {
			keepClear = refusal->plate;
		}
		const bool modifying = activeTool_ == ToolKind::FoundationModify;
		return DrawingFeedbackInput{
			.tool = activeTool_,
			.snap = lastSnap_,
			.points = points_,
			.cursor = cursor_,
			.pointer = followingPointer_ ? std::optional<cedar::Vec2>(pointerWorld_) : std::nullopt,
			.freeform = snapMemoKey_.freeform,
			.display = UserSettings::Get().drawing,
			.style = style,
			.camera = *camera_,
			.frame = frame_,
			.viewportWidth = viewportWidth,
			.viewportHeight = viewportHeight,
			.uiScale = uiScale,
			.pixelsPerMeter = kPixelsPerMeter,
			// Modify's chain never closes on its first point.
			.closeRadiusMeters = modifying ? 0.0F : effectiveOriginCloseRadiusMeters(),
			.canClose = !modifying && points_.size() >= (activeTool_ == ToolKind::Wall ? construction::kMinClosingWallChainPoints
																					   : kMinClosingShapePoints),
			.willClose = verdict.closeHalo,
			.clickCloses = willClose_ && !modifying && !closesOnEdge(), // a chain that ends on an outline has the snapped point as its last
			.snappedPointInvalid = verdict.markerInvalid,
			.invalidColor = invalidColor_,
			.accentColor = accentColor_,
			.commonLengthMergeMeters = ConstructionRegistry::Get().snapping().commonLengthMergeMeters,
			.keepClear = keepClear,
			.rectangleSnap = activeTool_ == ToolKind::FoundationRectangle ? rectangleSnapKind_ : construction::RectangleSnapKind::None,
			.sizeLabel = rectangleLabel_,
		};
	}

	float DrawingSystem::closeRescueRadiusMeters() const {
		// Cover the non-adjacent edge-clearance dead-zone around the start (a near-start
		// closing edge within segmentClearance of the first edge is what gets rejected),
		// but never smaller than the zoom-stable origin-close radius.
		const float clearance = ConstructionRegistry::Get().constraints().segmentClearanceMeters;
		return std::max(clearance, effectiveOriginCloseRadiusMeters());
	}

	bool DrawingSystem::nearStartVertex(cedar::Vec2 p, float radiusMeters) const {
		if (points_.empty()) {
			return false;
		}
		const cedar::Vec2 o = points_.front();
		const float			   dx = p.x - o.x;
		const float			   dy = p.y - o.y;
		return (dx * dx + dy * dy) <= radiusMeters * radiusMeters;
	}

	DrawingSystem::CloseVerdict DrawingSystem::refusedClose(std::string title, std::string reason) {
		return {.accepted = false, .title = std::move(title), .reason = std::move(reason)};
	}

	bool DrawingSystem::closesTheWallChain() const {
		return ec::closesWallChain(ec::nearestMillimeters(points_), ec::nearestMillimeter(cursor_));
	}

	DrawingSystem::CloseVerdict DrawingSystem::closeVerdict() {
		// The ground checks (seen, buildable) run on every call, since they read player
		// visibility and the navigation mesh, which the snap memo's key does not cover. It is
		// the cost the placement cursor's own ground check already pays each frame.
		if (activeTool_ == ToolKind::Wall) {
			// The click adds the closing point, then commits the chain: its ground first
			// (commitWallChain's requirePlaceable), then each segment.
			std::vector<cedar::Vec2> chain = points_;
			chain.push_back(cursor_);
			if (const std::string refusal = placementRefusal(chain); !refusal.empty()) {
				return refusedClose("Can't build here", "wall: " + refusal);
			}
			return closedShapeCheck();
		}
		if (activeTool_ == ToolKind::FoundationModify) {
			// While the click commits, the move validated the chain it finishes into
			// modifyPreview_; it reads the target's blueprint, so it is not kept with the snap.
			if (const std::string refusal = modifyRefusal(modifyPreview_, frame_); !refusal.empty()) {
				return refusedClose("Can't modify foundation", refusal);
			}
			return {};
		}
		if (const std::string refusal = foundationMaterialRefusal(activeMaterial_); !refusal.empty()) {
			return refusedClose("Can't build here", "foundation: " + refusal);
		}
		if (const CloseVerdict& ring = closedShapeCheck(); !ring.accepted) {
			return ring;
		}
		// The whole footprint must sit on walkable ground (interior + edges, not just the
		// vertices). Refuse a foundation that spans water or clips an off-mesh hole.
		if (const std::string refusal = placementRefusal(closingShape()); !refusal.empty()) {
			return refusedClose("Can't build here", "foundation: " + refusal);
		}
		return {};
	}

	const DrawingSystem::CloseVerdict& DrawingSystem::closedShapeCheck() {
		if (snapMemoClosedShape_) {
			return *snapMemoClosedShape_;
		}
		if (activeTool_ == ToolKind::Wall) {
			// Commit the chain into a copy of the world, as commitWallChain commits it into
			// the real one, so later segments are checked against the earlier ones too.
			snapMemoClosedShape_ = CloseVerdict{};
			if (const assets::ThicknessPreset* preset = activePreset()) {
				std::vector<cedar::Vec2> chain = points_;
				chain.push_back(cursor_);
				construction::ConstructionWorld trial;
				const WallChainCommit			attempt = commitWallSegments(
					  constructionWorld_.partNear(frame_, ec::nearestMillimeters(chain), wallHost_), trial, chain, *preset, wallHost_, true, WallCommitStop::AtAnyRefusal
				  );
				if (attempt.rejected > 0) {
					snapMemoClosedShape_ = refusedClose("Wall rejected", "wall: " + attempt.firstRefusal);
				}
			}
			return *snapMemoClosedShape_;
		}
		const char* title = activeTool_ == ToolKind::FoundationRectangle ? "Cannot place" : "Cannot close";
		const construction::ConstructionValidator validator(ConstructionRegistry::Get().constraints(), constructionWorld_, frame_);
		const construction::ValidationResult	  ring = validator.validateRing(ec::nearestMillimeters(closingShape()), activeMaterial_);
		snapMemoClosedShape_ = ring.ok() ? CloseVerdict{} : refusedClose(title, construction::validationReason(ring.code));
		return *snapMemoClosedShape_;
	}

	DrawingSystem::ClickVerdict DrawingSystem::clickVerdict() const {
		if (!followingPointer_) {
			return {.proposed = false};
		}
		if (activeTool_ == ToolKind::Opening) {
			if (!openingSnap_.valid) {
				return {.valid = false, .reason = "no wall in range"};
			}
			if (openingUnexplored_) {
				return {.valid = false, .reason = "the area is unexplored"};
			}
			if (openingHostDemolishing_) {
				return {.valid = false, .reason = kWallBeingDemolished};
			}
			if (openingValidation_.code == construction::ValidationCode::OpeningOverlap && restsOnLastPlacement()) {
				return {.proposed = false};
			}
			if (!openingValidation_.ok()) {
				return {.valid = false, .reason = construction::validationReason(openingValidation_.code)};
			}
			return {};
		}
		if (willClose_) {
			return {.valid = pendingClose_.accepted, .reason = pendingClose_.reason};
		}
		// Off-mesh cursor (on water) reads as invalid just like a geometry violation, so the
		// band and fill turn red before the player commits.
		if (cursorOffBuildableGround) {
			return {.valid = false, .reason = cursorGroundReason()};
		}
		// A pointer still where it placed the last point, whose snapped point is refused only for
		// sitting on that point (too close to it; for a wall, a segment too short), proposes nothing:
		// no red the player did not cause by moving. A snapped point that is valid is placed, and any
		// other refusal shows as it would anywhere.
		const construction::ValidationCode restRefusal =
			activeTool_ == ToolKind::Wall ? construction::ValidationCode::SegmentTooShort : construction::ValidationCode::VerticesTooClose;
		// The same for the extension a Modify click just placed, which holds off the next change.
		if (restsOnLastPlacement() &&
			(lastValidation_.code == restRefusal || lastValidation_.code == construction::ValidationCode::ExtensionPending)) {
			return {.proposed = false};
		}
		if (!lastValidation_.ok()) {
			return {.valid = false, .reason = construction::validationReason(lastValidation_.code)};
		}
		if (activeTool_ == ToolKind::Wall && !wallCommitRefusal_.empty()) {
			return {.valid = false, .reason = wallCommitRefusal_};
		}
		// A wall chain starts on a foundation: off every one, the first click places nothing. The strip
		// keeps its neutral hint, so this is not a refusal.
		if (activeTool_ == ToolKind::Wall && points_.empty() && wallPointHost_ == ec::kInvalidFoundation) {
			return {.proposed = false};
		}
		return {};
	}

	bool DrawingSystem::restsOnLastPlacement() const {
		if (!followingPointer_ || !lastPlacement_ || lastPlacement_->tool != activeTool_) {
			return false;
		}
		if (lastPlacement_->opening != ec::kInvalidOpening && constructionWorld_.getOpening(lastPlacement_->opening) == nullptr) {
			return false;
		}
		return lastPlacement_->pointCount == points_.size() && !pointerLeftLastPlacement();
	}

	bool DrawingSystem::pointerLeftLastPlacement() const {
		if (!lastPlacement_ || !frame_.reaches(lastPlacement_->pointer)) {
			return true;
		}
		const float distanceMeters = glm::distance(pointerWorld_, frame_.meters(lastPlacement_->pointer));
		return distanceMeters * pixelsPerWorldMeter() > kRestTolerancePixels;
	}

	void DrawingSystem::recordPlacement(ec::OpeningId opening) {
		lastPlacement_ = Placement{.tool = activeTool_, .pointer = frame_.point(pointerWorld_), .pointCount = points_.size(), .opening = opening};
	}

	DrawingSystem::PreviewVerdict DrawingSystem::previewVerdict() const {
		const ClickVerdict click = clickVerdict();
		PreviewVerdict	   verdict{.valid = click.valid};
		// The opening tool with no wall in reach has nothing to refuse: the strip asks for a wall.
		if (!click.valid && (activeTool_ != ToolKind::Opening || openingSnap_.valid)) {
			verdict.refusalReason = click.reason;
		}
		if (willClose_) {
			// Modify's trial outline can be valid and its commit still refused, for the ground
			// it would build on: the outline takes the close's verdict. A
			// rectangle does not close onto a first point, and Modify ends on the outline, so
			// neither draws a halo.
			const bool closesOnFirstPoint = activeTool_ != ToolKind::FoundationRectangle && activeTool_ != ToolKind::FoundationModify;
			verdict.closeHalo = pendingClose_.accepted && closesOnFirstPoint;
			verdict.markerInvalid = !pendingClose_.accepted;
			verdict.trialOutlineValid = pendingClose_.accepted;
			return verdict;
		}
		verdict.markerInvalid = cursorOffBuildableGround;
		return verdict;
	}

	DrawingSystem::PointerPreview DrawingSystem::pointerPreview() const {
		return {
			.snapFeedback = followingPointer_,
			.trialOutline = activeTool_ == ToolKind::FoundationModify && followingPointer_ && willClose_ && !modifyPreview_.outline.outer.empty(),
			.openingGhost = activeTool_ == ToolKind::Opening && openingSnap_.valid && clickVerdict().proposed,
		};
	}

	void DrawingSystem::commitShape() {
		if (const CloseVerdict verdict = closeVerdict(); !verdict.accepted) {
			if (callbacks_.onToast) {
				callbacks_.onToast(verdict.title, verdict.reason);
			}
			return;
		}

		const auto commit = constructionWorld_.commitFoundation(frame_, ec::nearestMillimeters(closingShape()), activeMaterial_);
		if (!commit.ok()) {
			// The structural/overlap reject path: surface it plainly. The validator
			// already gates most of these, so this catches the rare race / rounding.
			if (callbacks_.onToast) {
				callbacks_.onToast("Commit failed", "foundation rejected");
			}
			return;
		}

		spawnBlueprintEntity(commit.id);

		if (callbacks_.onToast) {
			callbacks_.onToast("Foundation placed", activeMaterial_ + " blueprint");
		}

		// Ready for the next shape.
		endFoundationShape();
	}

	std::vector<cedar::Vec2> DrawingSystem::closingShape() const {
		if (activeTool_ == ToolKind::FoundationRectangle) {
			return rectangleCorners_;
		}
		return ec::metersFloatOf(constructionWorld_.fitted(frame_, closesOnEdge() ? snapMemoEdgeClose_ : ec::nearestMillimeters(points_)));
	}

	ecs::EntityID DrawingSystem::spawnBlueprintEntity(ec::FoundationId id) {
		if (ecsWorld_ == nullptr) {
			return ecs::kInvalidEntity;
		}

		const auto* foundation = constructionWorld_.get(id);
		if (foundation == nullptr) {
			return ecs::kInvalidEntity;
		}

		const float			   area = constructionWorld_.areaSquareMeters(id);
		const FoundationSizing sizing = sizeFoundation(foundation->region(), foundation->material);

		auto entity = ecsWorld_->createEntity();

		ecsWorld_->addComponent<ecs::Structure>(entity, ecs::Structure{ecs::StructureKind::Foundation, id});

		ecs::StructureBlueprint blueprint;
		blueprint.phase = ecs::StructureBlueprint::BuildPhase::Clearing;
		if (sizing.requiredQty > 0) {
			blueprint.required.emplace_back(foundation->material, sizing.requiredQty);
		}
		blueprint.workTotal = sizing.workTotal;
		ecsWorld_->addComponent<ecs::StructureBlueprint>(entity, std::move(blueprint));
		ecs::placeStructure(
			*ecsWorld_, entity, sitePosition(foundation->ring, foundation->holes), foundation->ring, ecs::siteScanReachMeters()
		);

		// HP scales with area; full HP is only meaningful once built but the
		// component exists from creation (architecture: avoid a later migration).
		ecsWorld_->addComponent<ecs::StructureHealth>(entity, ecs::StructureHealth{sizing.maxHp, sizing.maxHp});

		LOG_INFO(
			Game,
			"Foundation #%llu spawned: %.1f m^2, %s, %u materials, %.0f work, entity %u",
			static_cast<unsigned long long>(id),
			static_cast<double>(area),
			foundation->material.c_str(),
			sizing.requiredQty,
			static_cast<double>(sizing.workTotal),
			static_cast<uint32_t>(entity)
		);
		constructionWorld_.setEntity(id, entity);
		return entity;
	}

	void DrawingSystem::resizeBlueprintEntity(
		ec::FoundationId id, float areaBefore, const world::Frame& frame, const construction::FoundationModifyResult& result
	) {
		const auto* foundation = constructionWorld_.get(id);
		if (ecsWorld_ == nullptr || foundation == nullptr) {
			return;
		}
		auto* blueprint = ecsWorld_->getComponent<ecs::StructureBlueprint>(foundation->entity);
		if (blueprint == nullptr) {
			return;
		}
		auto& constructionSystem = ecsWorld_->getSystem<ecs::ConstructionSystem>();

		const float			   areaAfter = constructionWorld_.areaSquareMeters(id);
		const FoundationSizing sizing = sizeFoundation(foundation->region(), foundation->material);
		blueprint->required.clear();
		if (sizing.requiredQty > 0) {
			blueprint->required.emplace_back(foundation->material, sizing.requiredQty);
		}
		blueprint->workTotal = sizing.workTotal;
		if (result.subtract) {
			// The excess lands on the ground the cut freed, not on a floor that may be under construction.
			const geometry::Vec2d	freed = geometry::interiorPoint(result.piece);
			const double			millimetersPerMeter = static_cast<double>(geometry::kMillimetersPerMeter);
			const world::WorldPoint freedPoint = frame.point(glm::dvec2(freed.x, freed.y) / millimetersPerMeter);
			constructionSystem.dropDeliveredBeyondRequired(foundation->entity, freedPoint);
			// Work is spread over the floor, so what was done on the removed part goes with it.
			if (areaBefore > 0.0F) {
				blueprint->workDone = std::min(blueprint->workDone * (areaAfter / areaBefore), blueprint->workTotal);
			}
		} else {
			// The added ground may hold blockers the old footprint didn't.
			blueprint->phase = ecs::StructureBlueprint::BuildPhase::Clearing;
		}

		if (auto* health = ecsWorld_->getComponent<ecs::StructureHealth>(foundation->entity)) {
			*health = ecs::StructureHealth{sizing.maxHp, sizing.maxHp};
		}
		if (ecsWorld_->hasComponent<ecs::Location>(foundation->entity)) {
			ecs::placeStructure(
				*ecsWorld_,
				foundation->entity,
				sitePosition(foundation->ring, foundation->holes),
				foundation->ring,
				ecs::siteScanReachMeters()
			);
		}

		constructionSystem.followReshapedFoundation(foundation->entity);
	}

	void DrawingSystem::takeDownWalls(const construction::FoundationModifyResult& result) {
		if (ecsWorld_ == nullptr) {
			return;
		}
		auto& constructionSystem = ecsWorld_->getSystem<ecs::ConstructionSystem>();
		for (const ec::SegmentId wall : result.takenWalls) {
			const ec::WallSegment* segment = constructionWorld_.getSegment(wall);
			if (segment == nullptr) {
				continue;
			}
			if (ec::isBuilt(*segment)) {
				if (auto* blueprint = ecsWorld_->getComponent<ecs::StructureBlueprint>(segment->entity)) {
					blueprint->demolishing = true;
				}
			} else {
				constructionSystem.cancelBlueprint(segment->entity);
			}
		}
	}

	void DrawingSystem::recordRemovalOrders(ec::RemovalId removalId, const construction::FoundationModifyResult& result) {
		if (ecsWorld_ == nullptr) {
			return;
		}
		const auto notYetOrdered = [this](ecs::EntityID entity) {
			const auto* blueprint = ecsWorld_->getComponent<ecs::StructureBlueprint>(entity);
			return blueprint != nullptr && !blueprint->demolishing;
		};
		std::vector<ec::SegmentId> walls;
		for (const ec::SegmentId wall : result.takenWalls) {
			const ec::WallSegment* segment = constructionWorld_.getSegment(wall);
			if (segment != nullptr && ec::isBuilt(*segment) && notYetOrdered(segment->entity)) {
				walls.push_back(wall);
			}
		}
		std::vector<ec::OpeningId> openings;
		for (const ec::OpeningId id : result.takenOpenings) {
			const ec::Opening* opening = constructionWorld_.getOpening(id);
			if (opening != nullptr && std::find(walls.begin(), walls.end(), opening->segment) != walls.end() &&
				notYetOrdered(opening->entity)) {
				openings.push_back(id);
			}
		}
		constructionWorld_.recordRemovalOrders(removalId, std::move(walls), std::move(openings));
	}

	ecs::EntityID DrawingSystem::spawnRemovalOrder(ec::RemovalId removalId) {
		const ec::FloorRemoval* removal = constructionWorld_.getRemoval(removalId);
		const ec::Foundation*	target = removal != nullptr ? constructionWorld_.get(removal->target) : nullptr;
		const auto*				targetBlueprint =
			target != nullptr && ecsWorld_ != nullptr ? ecsWorld_->getComponent<ecs::StructureBlueprint>(target->entity) : nullptr;
		if (targetBlueprint == nullptr) {
			return ecs::kInvalidEntity;
		}

		// The remainder keeps exactly what sizeFoundation gives its outline; the order holds the rest, so the
		// target's teardown later and the order's salvage now refund each share once.
		const FoundationSizing	remainder = sizeFoundation(removal->outlineRegion(), target->material);
		ecs::StructureBlueprint order;
		order.phase = ecs::StructureBlueprint::BuildPhase::Complete;
		order.demolishing = true;
		for (const auto& [defName, quantity] : targetBlueprint->required) {
			const uint32_t kept = defName == target->material ? std::min(quantity, remainder.requiredQty) : quantity;
			if (quantity > kept) {
				order.required.emplace_back(defName, quantity - kept);
				order.delivered.emplace_back(defName, quantity - kept);
			}
		}
		order.workTotal = std::max(targetBlueprint->workTotal - remainder.workTotal, 0.0F);
		order.workDone = order.workTotal;

		const ecs::EntityID	   entity = ecsWorld_->createEntity();
		ecsWorld_->addComponent<ecs::Structure>(entity, ecs::Structure{ecs::StructureKind::FloorRemoval, removalId});
		ecsWorld_->addComponent<ecs::StructureBlueprint>(entity, std::move(order));
		ecs::placeStructure(*ecsWorld_, entity, sitePosition(removal->piece, removal->pieceHoles), removal->piece, 0.0F);
		constructionWorld_.setRemovalEntity(removalId, entity);
		return entity;
	}

	std::optional<DrawingSystem::Manifest> DrawingSystem::completeRemoval(ec::RemovalId removalId) {
		const ec::FloorRemoval* removal = constructionWorld_.getRemoval(removalId);
		if (removal == nullptr) {
			return std::nullopt;
		}
		const ec::FoundationId targetId = removal->target;
		const ecs::EntityID	   orderEntity = removal->entity;
		auto*				   order = ecsWorld_ != nullptr ? ecsWorld_->getComponent<ecs::StructureBlueprint>(orderEntity) : nullptr;
		// A wall may stand over the part again since the work opened (one only a dev verb or an older save could put
		// there): the floor stays, and the order waits for it from the start, its work to do again.
		if (!construction::wallsOutsideOutline(constructionWorld_, targetId, removal->outline, removal->outlineHoles).empty()) {
			if (order != nullptr) {
				order->workDone = order->workTotal;
			}
			LOG_WARNING(Game, "Removal #%llu not done: a wall stands over its part", static_cast<unsigned long long>(removalId));
			return std::nullopt;
		}
		const ec::CommitStatus status = constructionWorld_.completeRemoval(removalId);
		if (status != ec::CommitStatus::Ok) {
			LOG_ERROR(
				Game,
				"Removal #%llu failed to reshape foundation #%llu (status %d)",
				static_cast<unsigned long long>(removalId),
				static_cast<unsigned long long>(targetId),
				static_cast<int>(status)
			);
			return std::nullopt;
		}
		Manifest			  salvage;
		const ec::Foundation* target = constructionWorld_.get(targetId);
		if (ecsWorld_ != nullptr && target != nullptr) {
			auto* targetBlueprint = ecsWorld_->getComponent<ecs::StructureBlueprint>(target->entity);
			if (targetBlueprint != nullptr && order != nullptr) {
				// The part's salvage is the whole floor's less what is left's, so the two refunds sum to the whole's.
				salvage = targetBlueprint->salvageOfPart(*order, ConstructionRegistry::Get().constraints().refundPercent);
				ecs::subtractManifest(targetBlueprint->required, order->required);
				ecs::subtractManifest(targetBlueprint->delivered, order->required);
				targetBlueprint->workTotal = std::max(targetBlueprint->workTotal - order->workTotal, 0.0F);
				targetBlueprint->workDone = std::min(targetBlueprint->workDone, targetBlueprint->workTotal);
			}
			if (auto* health = ecsWorld_->getComponent<ecs::StructureHealth>(target->entity)) {
				const FoundationSizing sizing = sizeFoundation(target->region(), target->material);
				const float			   share = health->maxHp > 0.0F ? health->hp / health->maxHp : 1.0F;
				*health = ecs::StructureHealth{sizing.maxHp * share, sizing.maxHp};
			}
			if (ecsWorld_->hasComponent<ecs::Location>(target->entity)) {
				ecs::placeStructure(
					*ecsWorld_, target->entity, sitePosition(target->ring, target->holes), target->ring, ecs::siteScanReachMeters()
				);
			}
		}
		LOG_INFO(
			Game,
			"Removal #%llu done: foundation #%llu now %.1f m^2",
			static_cast<unsigned long long>(removalId),
			static_cast<unsigned long long>(targetId),
			static_cast<double>(constructionWorld_.areaSquareMeters(targetId))
		);
		return salvage;
	}

	ecs::EntityID DrawingSystem::cancelRemoval(ec::FoundationId target) {
		const ec::RemovalId removalId = constructionWorld_.pendingRemovalOf(target);
		if (removalId == ec::kInvalidRemoval) {
			return ecs::kInvalidEntity;
		}
		const ec::FloorRemoval* removal = constructionWorld_.getRemoval(removalId);
		const ecs::EntityID		entity = removal->entity;
		// Read only by the log line, which a Release build drops.
		[[maybe_unused]] std::size_t withdrawn = 0;
		if (ecsWorld_ != nullptr) {
			// What the order put down and nobody has started on stays as it was; what is coming down finishes.
			auto& constructionSystem = ecsWorld_->getSystem<ecs::ConstructionSystem>();
			for (const ec::OpeningId id : removal->openingsOrderedDown) {
				const ec::Opening* opening = constructionWorld_.getOpening(id);
				withdrawn += opening != nullptr && constructionSystem.withdrawDemolition(opening->entity) ? 1 : 0;
			}
			for (const ec::SegmentId id : removal->wallsOrderedDown) {
				const ec::WallSegment* segment = constructionWorld_.getSegment(id);
				withdrawn += segment != nullptr && constructionSystem.withdrawDemolition(segment->entity) ? 1 : 0;
			}
		}
		if (ecsWorld_ != nullptr && entity != ecs::kInvalidEntity) {
			ecsWorld_->getSystem<ecs::ConstructionSystem>().resetBlueprintGoals(entity);
			// Until the deferred destroy, a colonist mid-action on it must have nothing to finish and nothing to salvage.
			if (auto* order = ecsWorld_->getComponent<ecs::StructureBlueprint>(entity)) {
				order->required.clear();
				order->delivered.clear();
				order->workDone = 0.0F;
				order->workTotal = 0.0F;
			}
		}
		constructionWorld_.removeRemoval(removalId);
		LOG_INFO(
			Game,
			"Removal #%llu on foundation #%llu cancelled, %zu demolition orders withdrawn",
			static_cast<unsigned long long>(removalId),
			static_cast<unsigned long long>(target),
			withdrawn
		);
		return entity;
	}

	std::string foundationMaterialRefusal(const std::string& material) {
		const assets::MaterialDef* held = ConstructionRegistry::Get().getMaterial(material);
		if (held == nullptr) {
			return "unknown material '" + material + "'";
		}
		return held->floorPattern.palette.empty() ? material + " has no floor" : std::string();
	}

	bool removalMayBeCancelled(const ecs::World& world, const ec::ConstructionWorld& constructionWorld, ec::RemovalId removal) {
		const ec::FloorRemoval* record = constructionWorld.getRemoval(removal);
		if (record == nullptr) {
			return false;
		}
		const auto* order = world.getComponent<ecs::StructureBlueprint>(record->entity);
		return order == nullptr || !order->teardownBegun;
	}

	bool orderDownCancels(const ecs::World& world, ecs::EntityID entity) {
		const auto* blueprint = world.getComponent<ecs::StructureBlueprint>(entity);
		return blueprint != nullptr && blueprint->phase != ecs::StructureBlueprint::BuildPhase::Complete && blueprint->workDone <= 0.0F;
	}

	ecs::EntityID DrawingSystem::cancelRemovalForPlayer(ec::RemovalId removal) {
		if (ecsWorld_ == nullptr || !removalMayBeCancelled(*ecsWorld_, constructionWorld_, removal)) {
			LOG_WARNING(
				Game, "Removal #%llu not cancelled: it is gone or its floor is being taken up", static_cast<unsigned long long>(removal)
			);
			return ecs::kInvalidEntity;
		}
		return cancelRemoval(constructionWorld_.getRemoval(removal)->target);
	}

	bool DrawingSystem::orderDown(ecs::EntityID entity) {
		auto* blueprint = ecsWorld_ != nullptr && entity != ecs::kInvalidEntity ? ecsWorld_->getComponent<ecs::StructureBlueprint>(entity)
																				 : nullptr;
		if (blueprint == nullptr) {
			return false;
		}
		blueprint->demolishing = true;
		return true;
	}

	std::vector<ec::FoundationId> DrawingSystem::foundationWithExtension(ec::FoundationId foundation) const {
		std::vector<ec::FoundationId> group{foundation};
		if (const ec::FoundationId extension = constructionWorld_.pendingExtensionOf(foundation); extension != ec::kInvalidFoundation) {
			group.push_back(extension);
		}
		return group;
	}

	DrawingSystem::DemolitionOrder DrawingSystem::demolishWall(ec::SegmentId wall) {
		DemolitionOrder			order;
		const ec::WallSegment* segment = constructionWorld_.getSegment(wall);
		if (segment == nullptr) {
			return order;
		}
		// Its openings too, so the cascade can take them out first; a wall's teardown waits while one stays on it.
		std::vector<ec::OpeningId> openingsOnWall;
		for (const ec::Opening& opening : constructionWorld_.openings()) {
			if (opening.segment != wall) {
				continue;
			}
			openingsOnWall.push_back(opening.id);
			if (orderDown(opening.entity)) {
				++order.openings;
			} else {
				// A failed mark would hold the wall's teardown for ever.
				LOG_WARNING(
					Game,
					"Demolish wall #%llu: opening #%llu has no blueprint",
					static_cast<unsigned long long>(wall),
					static_cast<unsigned long long>(opening.id)
				);
			}
		}
		if (!orderDown(segment->entity)) {
			LOG_WARNING(Game, "Cannot demolish wall #%llu: no blueprint", static_cast<unsigned long long>(wall));
			return order;
		}
		order.given = true;
		order.walls = 1;
		constructionWorld_.releaseWallFromRemovalOrders(wall);
		for (const ec::OpeningId id : openingsOnWall) {
			constructionWorld_.releaseOpeningFromRemovalOrders(id);
		}
		return order;
	}

	DrawingSystem::DemolitionOrder DrawingSystem::demolishOpening(ec::OpeningId opening) {
		DemolitionOrder	   order;
		const ec::Opening* record = constructionWorld_.getOpening(opening);
		if (record == nullptr || !orderDown(record->entity)) {
			return order;
		}
		order.given = true;
		order.openings = 1;
		constructionWorld_.releaseOpeningFromRemovalOrders(opening);
		return order;
	}

	DrawingSystem::DemolitionOrder DrawingSystem::demolishFoundation(ec::FoundationId foundation) {
		DemolitionOrder		  order;
		const ec::Foundation* record = constructionWorld_.get(foundation);
		if (record == nullptr || foundationBlueprint(foundation) == nullptr) {
			return order;
		}
		// Removing the foundation alone would leave a wall on nothing; Demolish building takes those.
		const std::vector<ec::FoundationId> group = foundationWithExtension(foundation);
		for (const ec::FoundationId id : group) {
			if (constructionWorld_.foundationHasWalls(id)) {
				order.wallsStand = true;
				return order;
			}
		}
		order.cancelledRemovalOrder = cancelRemoval(foundation);
		for (const ec::FoundationId id : group) {
			if (!orderDown(constructionWorld_.get(id)->entity)) {
				LOG_WARNING(Game, "Demolish foundation: #%llu has no blueprint", static_cast<unsigned long long>(id));
			}
		}
		order.given = true;
		return order;
	}

	DrawingSystem::DemolitionOrder DrawingSystem::demolishBuilding(ec::FoundationId foundation) {
		DemolitionOrder order;
		if (constructionWorld_.get(foundation) == nullptr) {
			return order;
		}
		// The pending removal goes first: its cancel withdraws the orders it gave, which the marks below give again
		// as the building's own.
		order.cancelledRemovalOrder = cancelRemoval(foundation);

		// Marking order is immaterial: the cascade gate orders the teardown, openings, then walls, then the floor.
		const std::vector<ec::FoundationId> group = foundationWithExtension(foundation);
		std::vector<ec::SegmentId>			walls;
		for (const ec::FoundationId id : group) {
			const std::vector<ec::SegmentId> hosted = constructionWorld_.segmentsOnFoundation(id);
			walls.insert(walls.end(), hosted.begin(), hosted.end());
		}
		const std::unordered_set<ec::SegmentId> wallIds(walls.begin(), walls.end());
		for (const ec::SegmentId id : walls) {
			const ec::WallSegment* segment = constructionWorld_.getSegment(id);
			if (segment == nullptr) {
				continue;
			}
			if (orderDown(segment->entity)) {
				++order.walls;
			} else {
				// A failed mark leaves the cascade gate blocked with no feedback.
				LOG_WARNING(Game, "Demolish building: wall #%llu has no blueprint", static_cast<unsigned long long>(id));
			}
		}
		for (const ec::Opening& opening : constructionWorld_.openings()) {
			if (wallIds.count(opening.segment) == 0) {
				continue;
			}
			if (orderDown(opening.entity)) {
				++order.openings;
			} else {
				LOG_WARNING(Game, "Demolish building: opening #%llu has no blueprint", static_cast<unsigned long long>(opening.id));
			}
		}
		for (const ec::FoundationId id : group) {
			if (!orderDown(constructionWorld_.get(id)->entity)) {
				LOG_WARNING(Game, "Demolish building: foundation #%llu has no blueprint", static_cast<unsigned long long>(id));
			}
		}
		order.given = true;
		return order;
	}

	const ecs::StructureBlueprint* DrawingSystem::foundationBlueprint(ec::FoundationId id) const {
		const auto* foundation = constructionWorld_.get(id);
		if (ecsWorld_ == nullptr || foundation == nullptr) {
			return nullptr;
		}
		return ecsWorld_->getComponent<ecs::StructureBlueprint>(foundation->entity);
	}

	bool DrawingSystem::foundationIsDemolishing(ec::FoundationId id) const {
		const ecs::StructureBlueprint* blueprint = foundationBlueprint(id);
		return blueprint != nullptr && blueprint->demolishing;
	}

	DrawingSystem::FoundationModifyOutcome
	DrawingSystem::applyModify(ec::FoundationId target, const std::vector<world::WorldPoint>& chain, bool subtract) {
		// The two ends land on the target as the tool lands them, once, and the chain is judged in the target's
		// structure's millimetres.
		if (chain.empty()) {
			// No chain to read: validateModify refuses it, in any frame.
			const world::Frame frame;
			const construction::ConstructionValidator validator(ConstructionRegistry::Get().constraints(), constructionWorld_, frame, placedItems());
			return applyValidatedModify(target, frame, 0, validator.validateModify(target, {}, subtract, foundationBlueprint(target)));
		}
		const auto*		   edited = constructionWorld_.get(target);
		const world::Frame frame = edited != nullptr ? constructionWorld_.structureFrame(edited->structure) : constructionWorld_.frameAt(chain.front());
		geometry::Ring	   chainMm;
		chainMm.reserve(chain.size());
		for (const world::WorldPoint& point : chain) {
			chainMm.push_back(frame.millimeters(point));
		}
		const assets::SnappingConfig& snapping = ConstructionRegistry::Get().snapping();
		const auto					  unrounded = [&frame](world::WorldPoint point) {
			 const glm::dvec2 at = frame.metersExact(point) * static_cast<double>(geometry::kMillimetersPerMeter);
			 return geometry::Vec2d{at.x, at.y};
		};
		chainMm.front() =
			landOnTarget(target, frame, unrounded(chain.front()), snapping).value_or(geometry::RegionAttach{0, chainMm.front()}).point;
		chainMm.back() =
			landOnTarget(target, frame, unrounded(chain.back()), snapping).value_or(geometry::RegionAttach{0, chainMm.back()}).point;
		const construction::ConstructionValidator validator(ConstructionRegistry::Get().constraints(), constructionWorld_, frame, placedItems());
		return applyValidatedModify(target, frame, chain.size(), validator.validateModify(target, chainMm, subtract, foundationBlueprint(target)));
	}

	DrawingSystem::FoundationModifyOutcome DrawingSystem::applyValidatedModify(
		construction::FoundationId					target,
		const world::Frame&							frame,
		std::size_t									chainPoints,
		const construction::FoundationModifyResult& result
	) {
		FoundationModifyOutcome outcome;
		outcome.target = target;
		if (std::string refusal = modifyRefusal(result, frame); !refusal.empty()) {
			outcome.reason = std::move(refusal);
			return outcome;
		}

		const auto* foundation = constructionWorld_.get(target);
		if (foundation->state == ec::FoundationState::Built && result.subtract) {
			// The built outline stays as it is until the order's floor work is done.
			const ec::RemovalCommitResult removal = constructionWorld_.commitRemoval(target, frame, result.piece, result.outline);
			if (!removal.ok()) {
				outcome.reason = removalRefusal(removal.status);
				return outcome;
			}
			outcome.entity = spawnRemovalOrder(removal.id);
			if (outcome.entity == ecs::kInvalidEntity) {
				constructionWorld_.removeRemoval(removal.id);
				outcome.reason = "the foundation has no site to work";
				return outcome;
			}
			outcome.removal = removal.id;
			recordRemovalOrders(removal.id, result);
			takeDownWalls(result);
		} else if (foundation->state == ec::FoundationState::Built) {
			// The built outline stays as it is; the merge finds the stretch the piece shares with it.
			const ec::CommitResult extension = constructionWorld_.commitExtension(target, frame, result.piece.outer);
			if (!extension.ok()) {
				outcome.reason = "extension rejected";
				return outcome;
			}
			outcome.extension = extension.id;
			outcome.entity = spawnBlueprintEntity(extension.id);
		} else {
			const float areaBefore = constructionWorld_.areaSquareMeters(target);
			if (constructionWorld_.reshapeFoundation(target, frame, result.outline) != ec::CommitStatus::Ok) {
				outcome.reason = "modify rejected";
				return outcome;
			}
			takeDownWalls(result);
			resizeBlueprintEntity(target, areaBefore, frame, result);
			outcome.entity = constructionWorld_.get(target)->entity;
		}

		outcome.ok = true;
		outcome.areaSquareMeters = constructionWorld_.areaSquareMeters(target);
		LOG_INFO(
			Game,
			"Foundation #%llu modified (%s, %zu points): outline %.1f m^2%s, %zu walls and %zu openings taken",
			static_cast<unsigned long long>(target),
			result.subtract ? "cut" : "addition",
			chainPoints,
			static_cast<double>(outcome.areaSquareMeters),
			outcome.extension != ec::kInvalidFoundation ? " (extension blueprint)"
			: outcome.removal != ec::kInvalidRemoval	? " (removal pending)"
														: "",
			result.takenWalls.size(),
			result.takenOpenings.size()
		);
		return outcome;
	}

	void DrawingSystem::mergeTouchingFloors() {
		if (ecsWorld_ == nullptr) {
			return;
		}
		// An order withdrawn moves no version, and frees a floor to merge.
		std::size_t ordered = 0;
		for (auto [entity, structure, blueprint] : ecsWorld_->view<ecs::Structure, ecs::StructureBlueprint>()) {
			ordered += blueprint.demolishing ? 1U : 0U;
		}
		if (const MergeState now{constructionWorld_.version(), ordered}; now == mergedAt_) {
			return;
		}
		const auto orderedDown = [this](ecs::EntityID entity) {
			const auto* blueprint = ecsWorld_->getComponent<ecs::StructureBlueprint>(entity);
			return blueprint != nullptr && blueprint->demolishing;
		};
		const auto siteOf = [](const ec::WallSegment& wall) { return wall.entity != ecs::kInvalidEntity ? wall.entity : wall.splitFrom; };
		const ec::Merged merged = constructionWorld_.mergeTouching({
			.floorOrderedDown = [&orderedDown](const ec::Foundation& floor) { return orderedDown(floor.entity); },
			.wallOrderedDown = [&](const ec::WallSegment& wall) { return orderedDown(siteOf(wall)); },
			// Half for the materials brought and half for the work, which starts once they are all there.
			.wallProgress =
				[&](const ec::WallSegment& wall) {
					const auto* blueprint = ecsWorld_->getComponent<ecs::StructureBlueprint>(siteOf(wall));
					if (blueprint == nullptr) {
						return 0.0;
					}
					double brought = 0.0;
					double needed = 0.0;
					for (const auto& [defName, quantity] : blueprint->required) {
						needed += static_cast<double>(quantity);
						brought += static_cast<double>(quantity - blueprint->remaining(defName));
					}
					return ((needed > 0.0 ? brought / needed : 0.0) + static_cast<double>(blueprint->progress())) * 0.5;
				},
		});
		if (!merged.empty()) {
			for (const ec::FloorMerge& floors : merged.floors) {
				takeOverFloor(floors);
			}
			for (const ec::WallHandover& handover : merged.handovers) {
				takeOverWall(handover);
			}
			reconcileSegmentEntities();
			// A short piece the merge put in cost nobody anything, so it gives nothing back.
			for (const ec::SegmentId id : merged.links) {
				const ec::WallSegment* link = constructionWorld_.getSegment(id);
				if (link != nullptr && ec::isBuilt(*link)) {
					auto* blueprint = ecsWorld_->getComponent<ecs::StructureBlueprint>(link->entity);
					blueprint->required.clear();
					blueprint->delivered.clear();
				}
			}
			for (const ec::WallSegment& wall : constructionWorld_.segments()) {
				placeWallEntity(wall);
			}
			auto* constructionSystem = ecsWorld_->tryGetSystem<ecs::ConstructionSystem>();
			for (const ec::SegmentId id : merged.finished) {
				const ec::WallSegment* piece = constructionWorld_.getSegment(id);
				if (piece == nullptr) {
					continue;
				}
				auto* blueprint = ecsWorld_->getComponent<ecs::StructureBlueprint>(piece->entity);
				blueprint->required.clear();
				blueprint->workDone = blueprint->workTotal;
				blueprint->phase = ecs::StructureBlueprint::BuildPhase::Complete;
				if (const auto* position = ecsWorld_->getComponent<ecs::Location>(piece->entity); position != nullptr && constructionSystem != nullptr) {
					constructionSystem->dropDeliveredBeyondRequired(piece->entity, position->point);
				}
			}
			if (callbacks_.onMerged) {
				callbacks_.onMerged(merged);
			}
		}
		mergedAt_ = {constructionWorld_.version(), ordered};
	}

	void DrawingSystem::takeOverFloor(const ec::FloorMerge& floors) {
		for (ec::FoundationId* const held : {&modifyTarget_, &wallHost_, &wallPointHost_, &snapMemoWallPointHost_}) {
			if (*held == floors.from) {
				*held = floors.into;
			}
		}
		// The one foundation owns what the two cost and did, so demolishing it refunds and un-builds the whole thing.
		auto*		blueprint = ecsWorld_->getComponent<ecs::StructureBlueprint>(floors.intoEntity);
		const auto* fromBlueprint = ecsWorld_->getComponent<ecs::StructureBlueprint>(floors.fromEntity);
		if (blueprint != nullptr && fromBlueprint != nullptr) {
			addManifest(blueprint->required, fromBlueprint->required);
			addManifest(blueprint->delivered, fromBlueprint->delivered);
			blueprint->workTotal += fromBlueprint->workTotal;
			blueprint->workDone += fromBlueprint->workDone;
		}
		auto*		health = ecsWorld_->getComponent<ecs::StructureHealth>(floors.intoEntity);
		const auto* fromHealth = ecsWorld_->getComponent<ecs::StructureHealth>(floors.fromEntity);
		if (health != nullptr && fromHealth != nullptr) {
			health->hp += fromHealth->hp;
			health->maxHp += fromHealth->maxHp;
		}
		// Gone already where another took it in turn, whose own hand-over places the whole.
		const ec::Foundation* floor = constructionWorld_.get(floors.into);
		if (floor != nullptr && ecsWorld_->hasComponent<ecs::Location>(floors.intoEntity)) {
			ecs::placeStructure(*ecsWorld_, floors.intoEntity, sitePosition(floor->ring, floor->holes), floor->ring, 0.0F);
		}
		if (floors.fromEntity != ecs::kInvalidEntity) {
			ecs::destroyWorldEntity(*ecsWorld_, floors.fromEntity);
		}
		LOG_INFO(
			Game,
			"Foundation #%llu merged into #%llu",
			static_cast<unsigned long long>(floors.from),
			static_cast<unsigned long long>(floors.into)
		);
	}

	void DrawingSystem::takeOverWall(const ec::WallHandover& handover) {
		auto* from = ecsWorld_->getComponent<ecs::StructureBlueprint>(handover.from);
		auto* into = ecsWorld_->getComponent<ecs::StructureBlueprint>(handover.into);
		if (from == nullptr) {
			return;
		}
		const auto takeShare = [&handover](Manifest& manifest) {
			Manifest taken;
			for (auto& [defName, quantity] : manifest) {
				const auto share = static_cast<uint32_t>(std::lround(static_cast<double>(quantity) * handover.share));
				taken.emplace_back(defName, share);
				quantity -= share;
			}
			std::erase_if(manifest, [](const auto& entry) { return entry.second == 0; });
			std::erase_if(taken, [](const auto& entry) { return entry.second == 0; });
			return taken;
		};
		auto* constructionSystem = ecsWorld_->tryGetSystem<ecs::ConstructionSystem>();
		// A standing wall nobody ordered down still stands once it is one with a wall that was.
		if (handover.fromBuilt && into != nullptr && into->demolishing && !from->demolishing && constructionSystem != nullptr) {
			constructionSystem->withdrawDemolition(handover.into);
		}
		const Manifest required = takeShare(from->required);
		const bool	   added = into != nullptr && handover.fromBuilt == handover.intoBuilt &&
						   (handover.fromBuilt || handover.reason == ec::WallHandover::Reason::RunsOn);
		if (!added) {
			// A wall planned twice over is planned once: what was brought for the other lies where it was to stand. A wall
			// ordered down that gives way to a plan leaves what tearing it down would.
			if (handover.fromBuilt) {
				ecs::StructureBlueprint torn;
				torn.delivered = takeShare(from->delivered);
				addManifest(from->delivered, torn.salvage(ConstructionRegistry::Get().constraints().refundPercent));
			}
			if (constructionSystem != nullptr) {
				constructionSystem->dropDeliveredBeyondRequired(handover.from, handover.middle);
			}
			return;
		}
		addManifest(into->required, required);
		addManifest(into->delivered, takeShare(from->delivered));
		const auto takePart = [&handover](float& held, float& taking) {
			const float part = held * static_cast<float>(handover.share);
			held -= part;
			taking += part;
		};
		takePart(from->workTotal, into->workTotal);
		takePart(from->workDone, into->workDone);
		if (handover.intoBuilt && !into->demolishing) {
			into->workDone = into->workTotal;
		}
		auto* fromHealth = ecsWorld_->getComponent<ecs::StructureHealth>(handover.from);
		auto* intoHealth = ecsWorld_->getComponent<ecs::StructureHealth>(handover.into);
		if (fromHealth != nullptr && intoHealth != nullptr) {
			takePart(fromHealth->hp, intoHealth->hp);
			takePart(fromHealth->maxHp, intoHealth->maxHp);
		}
	}

	std::optional<geometry::RegionAttach> DrawingSystem::landOnTarget(
		construction::FoundationId	  target,
		const world::Frame&			  frame,
		geometry::Vec2d				  pointMillimeters,
		const assets::SnappingConfig& snapping
	) const {
		const auto*									 foundation = constructionWorld_.get(target);
		const std::optional<geometry::RegionPolygon> region = foundation != nullptr ? ec::inFrame(frame, constructionWorld_, *foundation) : std::nullopt;
		if (!region) {
			return std::nullopt;
		}
		const double mmPerMeter = static_cast<double>(geometry::kMillimetersPerMeter);
		// An end closer to a corner than the vertex spacing would make an outline refused as points too
		// close, so it takes the corner.
		const double cornerCatchMm = std::max(
			static_cast<double>(snapping.vertexSnapRadiusMeters) * mmPerMeter,
			static_cast<double>(ec::leastMeasuredMm(ConstructionRegistry::Get().constraints().minVertexSpacingMm))
		);
		const double edgeCatchMm = static_cast<double>(snapping.edgeSnapRadiusMeters) * mmPerMeter;
		return geometry::attachPoint(*region, pointMillimeters, cornerCatchMm, edgeCatchMm);
	}

	std::optional<geometry::Vec2i64> DrawingSystem::attachToTarget(
		construction::FoundationId				target,
		const std::optional<geometry::Vec2i64>& start,
		construction::SnapResult&				snapped,
		const assets::SnappingConfig&			snapping
	) const {
		const std::optional<geometry::RegionAttach> attach = landOnTarget(target, frame_, ec::unroundedMillimeters(snapped.point), snapping);
		if (!attach) {
			return std::nullopt;
		}
		const std::optional<geometry::RegionPolygon> region = ec::inFrame(frame_, constructionWorld_, *constructionWorld_.get(target));
		// Another ring's edge ends no chain: the point there is an ordinary one, as it was snapped.
		if (start && geometry::ringHolding(*region, *start) != attach->ringIndex) {
			return std::nullopt;
		}
		const geometry::Ring& ring = geometry::RegionRings(*region)[attach->ringIndex];
		const bool			  corner = std::ranges::find(ring, attach->point) != ring.end();
		snapped.point = ec::metersFloatOf(attach->point);
		snapped.construction = ec::SnapConstruction{.from = attach->point, .offsetMillimeters = {}};
		snapped.kind = corner ? ec::SnapKind::Vertex : ec::SnapKind::Edge;
		return attach->point;
	}

	geometry::Ring DrawingSystem::closeOnEdge(construction::SnapResult& snapped, const assets::SnappingConfig& snapping) const {
		if (points_.empty() || snapped.closesShape()) {
			return {};
		}
		std::vector<ec::FoundationId> nearStart;
		constructionWorld_.visitPiecesNear(
			frame_.point(points_.front()),
			kOnEdgeReachMeters,
			[&nearStart](const ec::Foundation* foundation, const ec::WallSegment* /*wall*/) {
				if (foundation != nullptr) {
					nearStart.push_back(foundation->id);
				}
				return false;
			}
		);
		std::ranges::sort(nearStart);
		const geometry::Ring placed = ec::nearestMillimeters(points_);
		for (const ec::FoundationId id : nearStart) {
			const std::optional<geometry::RegionPolygon> region = ec::inFrame(frame_, constructionWorld_, *constructionWorld_.get(id));
			if (!region || !geometry::ringHolding(*region, placed.front())) {
				continue;
			}
			ec::SnapResult							landed = snapped;
			const std::optional<geometry::Vec2i64> attach = attachToTarget(id, placed.front(), landed, snapping);
			if (!attach) {
				continue;
			}
			// Sides drawn along the edge from the first point enclose nothing: the chain starts where the shape leaves it.
			const geometry::RegionRings rings(*region);
			std::size_t					leaves = 0;
			while (leaves + 1 < placed.size() &&
				   geometry::spliceChain(rings, std::span(placed).subspan(leaves, 2)).status == geometry::ChainSpliceStatus::LiesOnOutline) {
				++leaves;
			}
			geometry::Ring chain(placed.begin() + static_cast<std::ptrdiff_t>(leaves), placed.end());
			chain.push_back(*attach);
			geometry::RegionSplice splice = geometry::spliceChain(rings, chain);
			if (!splice.ok() || splice.side != geometry::ChainSide::Outside) {
				continue;
			}
			const bool holdsEveryPoint = std::ranges::all_of(std::span(placed).first(leaves), [&splice](const geometry::Vec2i64& point) {
				return geometry::pointOnOutline(splice.piece.outer, point);
			});
			if (holdsEveryPoint) {
				snapped = landed;
				return std::move(splice.piece.outer);
			}
		}
		return {};
	}

	geometry::Ring DrawingSystem::modifyChainMm() const {
		geometry::Ring chain = ec::nearestMillimeters(points_);
		if (!chain.empty() && modifyStartMm_) {
			chain.front() = *modifyStartMm_;
		}
		return chain;
	}

	void DrawingSystem::refreshModifyPreview() {
		const construction::ConstructionValidator validator(ConstructionRegistry::Get().constraints(), constructionWorld_, frame_, placedItems());
		const bool								  subtract = modifySubtracting();
		modifyPreview_ = {};
		// The target's refusal of the mode outranks the point's: no point is placed while it holds.
		modifyTargetRefusal_ = validator.validateModifyTarget(modifyTarget_, subtract, foundationBlueprint(modifyTarget_));
		if (!modifyTargetRefusal_.ok()) {
			lastValidation_ = modifyTargetRefusal_;
			return;
		}
		if (points_.empty() || !lastValidation_.ok() || !cursorAttachMm_) {
			return;
		}
		geometry::Ring chain = modifyChainMm();
		chain.push_back(*cursorAttachMm_);
		modifyPreview_ = validator.validateModify(modifyTarget_, chain, subtract, foundationBlueprint(modifyTarget_));
		willClose_ = true;
	}

	std::string DrawingSystem::modifyRefusal(const construction::FoundationModifyResult& result, const world::Frame& frame) const {
		if (!result.ok()) {
			return construction::validationReason(result.validation.code);
		}
		if (!result.subtract) {
			const world::PointRing piece = frame.ring(result.piece.outer);
			if (!areaSeen(piece)) {
				return "the area is unexplored";
			}
			if (!footprintBuildable(piece)) {
				return "not on buildable ground";
			}
		}
		return {};
	}

	void DrawingSystem::commitModify() {
		if (const CloseVerdict verdict = closeVerdict(); !verdict.accepted) {
			if (callbacks_.onToast) {
				callbacks_.onToast(verdict.title, verdict.reason);
			}
			return;
		}
		// The verdict passed modifyPreview_, the chain's validation from this click's move.
		std::vector<cedar::Vec2> chain = points_;
		chain.push_back(cursor_);
		const FoundationModifyOutcome outcome = applyValidatedModify(modifyTarget_, frame_, chain.size(), modifyPreview_);
		if (!outcome.ok) {
			if (callbacks_.onToast) {
				callbacks_.onToast("Can't modify foundation", outcome.reason);
			}
			return;
		}
		if (callbacks_.onToast) {
			if (outcome.extension != ec::kInvalidFoundation) {
				callbacks_.onToast("Extension placed", "merges into the foundation once built");
			} else if (outcome.removal != ec::kInvalidRemoval) {
				callbacks_.onToast("Removal placed", "the part goes once its walls are down");
			} else {
				callbacks_.onToast("Foundation reshaped", modifyPreview_.subtract ? "area removed" : "area added");
			}
		}

		// The foundation takes no other change until its removal is done, so the tool goes and the foundation stays selected.
		if (outcome.removal != ec::kInvalidRemoval) {
			deactivate();
			modifyPreview_ = {};
			return;
		}
		// Stay on the target, ready for the next change.
		points_.clear();
		lastValidation_ = {};
		willClose_ = false;
		pendingClose_ = {};
		modifyPreview_ = {};
		if (outcome.extension != ec::kInvalidFoundation) {
			recordPlacement();
		}
	}

	// =========================================================================
	// Wall tool. Mirrors the foundation path: snapWall + validateWallPoint live,
	// commitWallSegments (each pair's span checks and commit, then the clearance and the seam rule on
	// the whole chain) on finish, one blueprint
	// entity per committed segment. The chain is hosted by one foundation, and a
	// point on its first point closes and commits it.
	// =========================================================================

	const assets::ThicknessPreset* DrawingSystem::activePreset() const {
		return ConstructionRegistry::Get().getThicknessPreset(activeMaterial_, activeThicknessPreset_);
	}

	const ecs::PlacedItemIndex* DrawingSystem::placedItems() const {
		const ecs::PlacedItemSystem* items = ecsWorld_ != nullptr ? ecsWorld_->tryGetSystem<ecs::PlacedItemSystem>() : nullptr;
		return items != nullptr ? &items->items() : nullptr;
	}

	bool DrawingSystem::wallMeetsItems(
		const construction::ConstructionWorld& world, const std::vector<cedar::Vec2>& chain, const assets::ThicknessPreset& preset
	) const {
		const ecs::PlacedItemIndex* items = placedItems();
		if (items == nullptr) {
			return false;
		}
		return construction::wallMeetsItems(
			*items, frame_, construction::drawnWallOutline(world, frame_, ec::nearestMillimeters(chain), preset.halfThicknessMm)
		);
	}

	bool DrawingSystem::spanSplitsDemolishingWall(
		const construction::ConstructionWorld& world,
		const world::Frame&					   frame,
		const geometry::Vec2i64&			   start,
		const geometry::Vec2i64&			   end
	) const {
		if (ecsWorld_ == nullptr) {
			return false;
		}
		for (const geometry::Vec2i64& point : {start, end}) {
			const ec::WallSegment* wall = world.getSegment(ec::wallUnderEnd(world, frame, point));
			if (wall == nullptr || wall->entity == ecs::kInvalidEntity) {
				continue;
			}
			const auto* blueprint = ecsWorld_->getComponent<ecs::StructureBlueprint>(wall->entity);
			if (blueprint != nullptr && blueprint->demolishing) {
				return true;
			}
		}
		return false;
	}

	DrawingSystem::WallPointCheck DrawingSystem::checkWallPoint(
		const std::vector<cedar::Vec2>& chain,
		cedar::Vec2						pointer,
		bool							freeform,
		const assets::ThicknessPreset*	preset,
		ec::FoundationId				foundation
	) const {
		const auto&					 registry = ConstructionRegistry::Get();
		const assets::SnappingConfig snapping = snappingAtZoom();
		const ec::SnapEngine		 snap(snapping, constructionWorld_, frame_);
		WallPointCheck				 check;
		check.snap = snap.snapWall(
			chain,
			pointer,
			ec::SnapInput{
				.aids = UserSettings::Get().drawingAids(),
				.freeform = freeform,
				.originCloseRadiusMeters = effectiveOriginCloseRadiusMeters(),
				.wallHalfThicknessMm = preset != nullptr ? preset->halfThicknessMm : 0,
				.wallFoundation = foundation,
				.maxPoints = registry.constraints().maxPoints,
				.minSegmentLengthMm = registry.constraints().minSegmentLengthMm,
				.minCornerAngleDegrees = registry.constraints().minCornerAngleDegrees,
				.minWallJunctionAngleDegrees = registry.constraints().minWallJunctionAngleDegrees,
				.minParallelClearanceMm = registry.constraints().minParallelClearanceMm,
			}
		);
		// The wall end is the millimetre point a click places, so everything below judges what commits.
		check.snap.point = placedPoint(check.snap);
		// With no foundation named (a first point whose pointer is off every foundation and out of their
		// catch, carried onto one by a wall end or a guide), the point's own foundation hosts it.
		const geometry::Vec2i64 snapped = ec::nearestMillimeter(check.snap.point);
		if (foundation == ec::kInvalidFoundation) {
			check.host = chain.empty() ? constructionWorld_.lowestFoundationAt(frame_.point(snapped)) : ec::kInvalidFoundation;
		} else if (constructionWorld_.isOnFoundation(foundation, frame_.point(snapped))) {
			check.host = foundation;
		}
		if (preset == nullptr) {
			return check;
		}
		// After the first point the chain's foundation hosts every point, on it or not, so the validator says
		// why a point off it is refused.
		const ec::FoundationId			host = chain.empty() ? check.host : foundation;
		std::vector<cedar::Vec2>		trialChain = chain;
		trialChain.push_back(check.snap.point);
		const ec::ConstructionWorld		around = constructionWorld_.partNear(frame_, ec::nearestMillimeters(trialChain), host);
		const ec::ConstructionValidator validator(registry.constraints(), around, frame_);
		check.validation = validator.validateWallPoint(ec::nearestMillimeters(chain), ec::nearestMillimeter(check.snap.point), *preset, host);
		// The chain with the point added goes through the chain's own commit, on a copy of the world, so a point drawn
		// valid is one that leaves every segment the chain builds without it still built, and builds its own.
		if (check.validation.ok() && !chain.empty()) {
			ec::ConstructionWorld trial;
			const WallChainCommit attempt =
				commitWallSegments(around, trial, trialChain, *preset, foundation, false, WallCommitStop::AtTheLastPairsRefusal);
			check.closesAsked = attempt.closesAsked;
			if (!attempt.refusals.back().empty()) {
				check.commitRefusal = attempt.refusals.back();
			} else if (attempt.rejected > 0) {
				// An earlier pair skipped with the point: a world changed under the chain skips it either way, while one
				// the chain only kept by closing from its open end (the clearance's allowance there) is the point's cost.
				// So the point costs the first pair skipped with it and built without it.
				std::vector<std::string> without(chain.size() - 1);
				if (chain.size() >= 2) {
					const WallChainCommit withoutThePoint = commitWallSegments(around, trial, chain, *preset, foundation, false);
					without = withoutThePoint.refusals;
					check.closesAsked.insert(check.closesAsked.end(), withoutThePoint.closesAsked.begin(), withoutThePoint.closesAsked.end());
				}
				for (std::size_t pair = 0; pair < attempt.refusals.size(); ++pair) {
					if (!attempt.refusals[pair].empty() && (pair >= without.size() || without[pair].empty())) {
						check.commitRefusal = attempt.refusals[pair];
						break;
					}
				}
			}
		}
		return check;
	}

	bool DrawingSystem::wallHomeTakes(const WallHome& home, const WallPointCheck& check, const assets::ThicknessPreset& preset) const {
		if (check.snap.closesShape() || check.host != home.foundation || !check.validation.ok() || !check.commitRefusal.empty() ||
			foundationIsDemolishing(home.foundation) || !pointOnBuildableGround(check.snap.point)) {
			return false;
		}
		if (home.points.empty()) {
			return true;
		}
		std::vector<cedar::Vec2> chain = home.points;
		chain.push_back(check.snap.point);
		return placementRefusal({home.points.back(), check.snap.point}).empty() && !wallMeetsItems(constructionWorld_, chain, preset);
	}

	std::vector<DrawingSystem::WallHome>
	DrawingSystem::wallHomesAfterClick(cedar::Vec2 pointer, bool freeform, const assets::ThicknessPreset& preset) const {
		std::vector<WallHome> homes{WallHome{.foundation = wallHost_, .points = points_}};
		const auto			  addHome = [&](const WallHome& earlier) {
			 const WallPointCheck check = checkWallPoint(earlier.points, pointer, freeform, &preset, earlier.foundation);
			 if (wallHomeTakes(earlier, check, preset)) {
				 WallHome home = earlier;
				 home.points.push_back(check.snap.point);
				 homes.push_back(std::move(home));
			 }
		};
		if (wallHomes_.empty()) {
			// The foundations in the pointer's reach, and those the placed point is on, for a point a wall end
			// or a guide carried there from outside every catch.
			std::vector<ec::FoundationId> open = ec::foundationsInReach(constructionWorld_, frame_, pointer, snappingAtZoom());
			for (const ec::FoundationId foundation : constructionWorld_.foundationsAt(frame_.point(ec::nearestMillimeter(points_.back())))) {
				if (std::ranges::find(open, foundation) == open.end()) {
					open.push_back(foundation);
				}
			}
			for (const ec::FoundationId foundation : open) {
				if (foundation != wallHost_) {
					addHome(WallHome{.foundation = foundation});
				}
			}
		} else {
			for (const WallHome& earlier : wallHomes_.back()) {
				if (earlier.foundation != wallHost_) {
					addHome(earlier);
				}
			}
		}
		std::ranges::sort(homes, {}, &WallHome::foundation);
		return homes;
	}

	const DrawingSystem::WallPointCheck*
	DrawingSystem::showWallHomeForPointer(cedar::Vec2 pointer, bool freeform, const assets::ThicknessPreset* preset) {
		if (wallHomes_.empty() || wallHomes_.back().size() < 2) {
			return nullptr;
		}
		const std::vector<WallHome>& homes = wallHomes_.back();
		SnapMemoKey					 key = snapMemoKey(pointer, freeform, preset);
		key.wallHost = ec::kInvalidFoundation;
		if (!wallHomeChoice_ || wallHomeChoice_->key != key || !closesStillAnswer(wallHomeChoice_->closesAsked)) {
			std::vector<ec::FoundationId> among;
			for (const WallHome& home : homes) {
				among.push_back(home.foundation);
			}
			ec::FoundationId named = ec::pointedFoundation(constructionWorld_, frame_, pointer, snappingAtZoom(), among);
			if (named == ec::kInvalidFoundation) {
				named = wallHost_;
			}
			const auto namedHome = std::ranges::find(homes, named, &WallHome::foundation);
			assert(namedHome != homes.end() && "the pointer names one of the open homes, or the shown one, which is open");
			// The named home first, then the rest in id order: the first that takes the point.
			std::vector<const WallHome*> order{&*namedHome};
			for (const WallHome& home : homes) {
				if (home.foundation != named) {
					order.push_back(&home);
				}
			}
			// When none takes it, the chain goes where its point lands on the foundation: the named one first, so
			// it stays on the pointer's side, then the one it shows on, then the rest. With the point on none of
			// them, the named one.
			std::vector<WallPointCheck> checks;
			std::optional<std::size_t>	taker;
			std::vector<CloseGround>	closesAsked;
			for (const WallHome* home : order) {
				checks.push_back(checkWallPoint(home->points, pointer, freeform, preset, home->foundation));
				closesAsked.insert(closesAsked.end(), checks.back().closesAsked.begin(), checks.back().closesAsked.end());
				// The ground wallHomeTakes reads: the wall to the point.
				const cedar::Vec2 last = home->points.back();
				const cedar::Vec2 point = checks.back().snap.point;
				closesAsked.push_back({.from = last, .to = point, .buildable = placementRefusal({last, point}).empty()});
				if (preset != nullptr && wallHomeTakes(*home, checks.back(), *preset)) {
					taker = checks.size() - 1;
					break;
				}
			}
			if (!taker) {
				std::vector<std::size_t> preference(order.size());
				std::iota(preference.begin(), preference.end(), std::size_t{0});
				std::ranges::stable_partition(preference.begin() + 1, preference.end(), [&](std::size_t index) {
					return order[index]->foundation == wallHost_;
				});
				const auto landed = std::ranges::find_if(preference, [&](std::size_t index) { return checks[index].host == order[index]->foundation; });
				taker = landed != preference.end() ? *landed : 0;
			}
			wallHomeChoice_ = WallHomeChoice{
				.key = key, .foundation = order[*taker]->foundation, .check = std::move(checks[*taker]), .closesAsked = std::move(closesAsked)
			};
		}
		const auto home = std::ranges::find(homes, wallHomeChoice_->foundation, &WallHome::foundation);
		wallHost_ = home->foundation;
		points_ = home->points;
		return &wallHomeChoice_->check;
	}

	void DrawingSystem::clearWallChain() {
		points_.clear();
		wallHost_ = ec::kInvalidFoundation;
		wallHomes_.clear();
		wallHomeChoice_.reset();
	}

	void DrawingSystem::handleWallMove(cedar::Vec2 world, bool freeform) {
		// The snap insets foundation-edge/corner hits by the wall's half-thickness for
		// outer-face-flush alignment, so resolve the preset first. Without a preset (a
		// material with no wall config) there is no thickness to measure: snap with no
		// inset and skip validation below.
		const auto*					 preset = activePreset();
		const WallPointCheck* const shownHomeCheck = showWallHomeForPointer(world, freeform, preset);
		const SnapMemoKey			 key = snapMemoKey(world, freeform, preset);
		if (!closesStillAnswer(snapMemoClosesAsked_)) {
			snapMemoValid_ = false;
		}
		if (!reuseSnapMemo(key)) {
			// Before the first point the pointer's side names the foundation; after it the chain's host does.
			const WallPointCheck check = shownHomeCheck != nullptr
				? *shownHomeCheck
				: checkWallPoint(
					  points_, world, freeform, preset, points_.empty() ? ec::pointedFoundation(constructionWorld_, frame_, world, snappingAtZoom(), {}) : wallHost_
				  );
			snapMemoResult_ = check.snap;
			snapMemoValidation_ = check.validation;
			snapMemoWallCommitRefusal_ = check.commitRefusal;
			snapMemoClosesAsked_ = check.closesAsked;
			snapMemoWallPointHost_ = check.host;
		}
		lastSnap_ = snapMemoResult_;
		cursor_ = placedPoint(lastSnap_);
		lastValidation_ = snapMemoValidation_;
		wallCommitRefusal_ = snapMemoWallCommitRefusal_;
		wallPointHost_ = snapMemoWallPointHost_;
		// An order to take the foundation down moves no version, so it is read on every move, outside the memo.
		if (preset != nullptr && lastValidation_.ok() && foundationIsDemolishing(points_.empty() ? wallPointHost_ : wallHost_)) {
			lastValidation_ = {.code = construction::ValidationCode::BeingDemolished};
		}
		// Placed items move without the snap's inputs moving, so this is read on every move, outside the memo.
		if (preset != nullptr && lastValidation_.ok() && !points_.empty()) {
			std::vector<cedar::Vec2> chain = points_;
			chain.push_back(cursor_);
			if (wallMeetsItems(constructionWorld_, chain, *preset)) {
				lastValidation_ = {.code = construction::ValidationCode::MeetsPlacedItem, .vertexIndex = points_.size()};
			}
		}

		// Live nav feedback for the wall rubber-band: off-mesh cursor reads red (see
		// renderWallChainPreview). The segment to the cursor is checked too, the way the commit
		// checks the chain, so a placed segment is one the end of the chain builds: a segment over
		// water is refused when it is placed, never with the whole chain when it ends.
		cursorOffBuildableGround = !pointOnBuildableGround(cursor_);
		wallSegmentRefusal_.clear();
		if (!cursorOffBuildableGround && !points_.empty()) {
			wallSegmentRefusal_ = placementRefusal({points_.back(), cursor_});
			cursorOffBuildableGround = !wallSegmentRefusal_.empty();
		}

		willClose_ = preset != nullptr && closesTheWallChain() && lastValidation_.ok() && !cursorOffBuildableGround;
		pendingClose_ = willClose_ ? closeVerdict() : CloseVerdict{};
	}

	bool DrawingSystem::handleWallClick(cedar::Vec2 world, bool freeform, bool ctrl) {
		const auto* preset = activePreset();
		if (preset == nullptr) {
			if (callbacks_.onToast) {
				callbacks_.onToast("No wall preset", activeMaterial_ + " has no wall thickness");
			}
			return true;
		}

		// Ctrl+click edge fill: place a wall along the whole foundation edge under the
		// cursor, no chain. Right-click is reserved for ending the chain, so Ctrl gets
		// edge fill (design: Edge Fill).
		if (ctrl) {
			tryEdgeFill(world);
			return true;
		}

		// Nav gate: refuse a point that lands off buildable ground (water or a ford) before it
		// enters the chain, with clear feedback. The whole-chain re-check on commit still
		// catches a segment that bridges water between two on-mesh points.
		if (cursorOffBuildableGround) {
			if (callbacks_.onToast) {
				callbacks_.onToast("Can't build here", "wall: " + cursorGroundReason());
			}
			return true;
		}

		// First point: it must land on a foundation; that foundation hosts the chain.
		if (points_.empty()) {
			const ec::FoundationId host = wallPointHost_;
			if (host == ec::kInvalidFoundation) {
				if (callbacks_.onToast) {
					callbacks_.onToast("No foundation", "walls must start on a foundation");
				}
				return true;
			}
			if (!lastValidation_.ok()) {
				if (callbacks_.onToast) {
					callbacks_.onToast("Invalid point", ec::validationReason(lastValidation_.code));
				}
				return true;
			}
			wallHost_ = host;
			points_.push_back(cursor_);
			wallHomes_.push_back(wallHomesAfterClick(world, freeform, *preset));
			wallHomeChoice_.reset();
			recordPlacement();
			return true;
		}

		if (!clickVerdict().proposed) {
			return true;
		}

		// Subsequent point: it must stay on the host foundation, and the new segment
		// must pass validation (length, junction angle, containment, clearance).
		if (wallPointHost_ != wallHost_) {
			if (callbacks_.onToast) {
				callbacks_.onToast("Off host foundation", "the chain must stay on one foundation");
			}
			return true;
		}

		if (!lastValidation_.ok()) {
			if (callbacks_.onToast) {
				callbacks_.onToast("Invalid point", ec::validationReason(lastValidation_.code));
			}
			return true;
		}
		if (!wallCommitRefusal_.empty()) {
			if (callbacks_.onToast) {
				callbacks_.onToast("Invalid point", wallCommitRefusal_);
			}
			return true;
		}

		const bool closes = closesTheWallChain();
		if (closes && !pendingClose_.accepted) {
			if (callbacks_.onToast) {
				callbacks_.onToast(pendingClose_.title, pendingClose_.reason);
			}
			return true;
		}
		points_.push_back(cursor_);
		recordPlacement();
		if (closes) {
			commitWallChain();
			return true;
		}
		wallHomes_.push_back(wallHomesAfterClick(world, freeform, *preset));
		wallHomeChoice_.reset();
		return true;
	}

	void DrawingSystem::commitWallChain() {
		const auto* preset = activePreset();
		if (preset == nullptr || points_.size() < 2) {
			clearWallChain();
			lastValidation_ = {};
			willClose_ = false;
			pendingClose_ = {};
			return;
		}

		// The order can come after the last point was judged.
		if (foundationIsDemolishing(wallHost_)) {
			if (callbacks_.onToast) {
				callbacks_.onToast("Can't build here", "wall: " + ec::validationReason(ec::ValidationCode::BeingDemolished));
			}
			clearWallChain();
			lastValidation_ = {};
			willClose_ = false;
			pendingClose_ = {};
			return;
		}

		// The whole chain centerline must sit on buildable ground. One off-mesh segment
		// (e.g. one that bridges water) refuses the WHOLE chain so nothing is stamped.
		if (!requirePlaceable(points_, "wall")) {
			clearWallChain();
			lastValidation_ = {};
			willClose_ = false;
			pendingClose_ = {};
			return;
		}

		construction::ConstructionWorld after;
		const WallChainCommit			commit = commitWallSegments(constructionWorld_, after, points_, *preset, wallHost_, true);
		constructionWorld_ = std::move(after);

		// One reconcile after the whole chain: spawns a correctly-sized entity for
		// every segment created/split above, and destroys any orphaned by a split.
		reconcileSegmentEntities();

		// Each segment was checked as it was drawn, but the world can change before the chain ends (another
		// commit, the dev walls verb), so a segment skipped here is still told, never dropped silently.
		if (callbacks_.onToast) {
			const auto segments = [](int count) { return std::to_string(count) + (count == 1 ? " segment" : " segments"); };
			if (commit.committed > 0) {
				callbacks_.onToast("Wall placed", segments(commit.committed) + " (" + activeMaterial_ + ")");
			}
			if (commit.rejected > 0) {
				callbacks_.onToast("Wall not built", segments(commit.rejected) + ": " + commit.firstRefusal);
			}
		}

		// Stay in the tool, ready for the next chain.
		clearWallChain();
		lastValidation_ = {};
		willClose_ = false;
		pendingClose_ = {};
	}

	DrawingSystem::WallChainCommit DrawingSystem::commitWallSegments(
		const construction::ConstructionWorld& from,
		construction::ConstructionWorld&	   into,
		const std::vector<cedar::Vec2>&		   chain,
		const assets::ThicknessPreset&		   preset,
		construction::FoundationId			   host,
		bool								   chainEnds,
		WallCommitStop						   stop
	) const {
		const assets::ConstraintConfig&		 constraints = ConstructionRegistry::Get().constraints();
		const std::size_t					 pairs = chain.size() < 2 ? 0 : chain.size() - 1;
		std::vector<construction::AddedWall> spans;
		for (std::size_t pair = 0; pair < pairs; ++pair) {
			spans.push_back(
				{.start = ec::nearestMillimeter(chain[pair]),
				 .end = ec::nearestMillimeter(chain[pair + 1]),
				 .halfThicknessMm = preset.halfThicknessMm,
				 .host = host}
			);
		}
		const construction::ConstructionValidator judge(constraints, from, frame_);
		const bool								  nearASeam = judge.reachesAcrossASeam(spans);
		std::vector<std::string>				  judgedRefusals(pairs);
		std::optional<bool>						  openEndMayClose;
		std::vector<CloseGround>				  closesAsked;
		const auto withTheClosesAsked = [&closesAsked](WallChainCommit commit) {
			commit.closesAsked = closesAsked;
			return commit;
		};
		// Skips `pair` for `reason` in the next attempt, or ends here with it skipped when `stop` says the caller has
		// its answer.
		const auto refuse = [&](const WallPairsCommit& attempt, std::size_t pair, const std::string& reason) -> std::optional<WallChainCommit> {
			judgedRefusals[pair] = reason;
			if (stop == WallCommitStop::Never || (stop == WallCommitStop::AtTheLastPairsRefusal && pair + 1 != pairs)) {
				return std::nullopt;
			}
			WallChainCommit ended = attempt.chain;
			++ended.rejected;
			if (ended.firstRefusal.empty()) {
				ended.firstRefusal = reason;
			}
			ended.refusals[pair] = reason;
			return ended;
		};
		for (;;) {
			into = from;
			const WallPairsCommit attempt = commitWallPairs(into, chain, preset, host, judgedRefusals);
			if ((stop == WallCommitStop::AtAnyRefusal && attempt.chain.rejected > 0) ||
				(stop == WallCommitStop::AtTheLastPairsRefusal && pairs > 0 && !attempt.chain.refusals.back().empty())) {
				return withTheClosesAsked(attempt.chain);
			}
			// The chain pair each wall of `into` runs along, if it is one of the chain's.
			const auto pairOf = [&](construction::SegmentId id) -> std::optional<std::size_t> {
				const construction::WallSegment* wall = into.getSegment(id);
				const construction::Vertex*		 start = wall != nullptr ? into.getVertex(wall->v0) : nullptr;
				const construction::Vertex*		 end = wall != nullptr ? into.getVertex(wall->v1) : nullptr;
				for (const std::size_t pair : attempt.committedPairs) {
					if (start != nullptr && end != nullptr &&
						geometry::withinDistanceOfSegment(frame_.millimeters(start->point), spans[pair].start, spans[pair].end, ec::kWallJoinToleranceMm) &&
						geometry::withinDistanceOfSegment(frame_.millimeters(end->point), spans[pair].start, spans[pair].end, ec::kWallJoinToleranceMm)) {
						return pair;
					}
				}
				return std::nullopt;
			};
			std::vector<construction::AddedWall> added;
			for (const std::size_t pair : attempt.committedPairs) {
				added.push_back(spans[pair]);
			}
			const bool open = !chainEnds && !attempt.committedPairs.empty() && attempt.committedPairs.back() + 1 == pairs;

			// The clearance judges the chain whole with the walls it meets, so its verdict never hangs on the order the
			// walls were drawn in. Each gap skips the latest pair it names, one at a time, until none is left. A gap
			// every one of whose pairs takes in the open end waits, but only while the chain could close from there to
			// its first point right now.
			const construction::ClearanceVerdict clearance = judge.checkWallClearance(into, added);
			if (!clearance.ok()) {
				std::optional<std::size_t> latest;
				bool					   atTheOpenEnd = open;
				for (const auto& [one, other] : clearance.gaps) {
					const std::optional<std::size_t> first = pairOf(one);
					const std::optional<std::size_t> second = pairOf(other);
					for (const std::optional<std::size_t>& pair : {first, second}) {
						if (pair) {
							latest = std::max(latest.value_or(0), *pair);
						}
					}
					atTheOpenEnd = atTheOpenEnd && (first == pairs - 1 || second == pairs - 1);
				}
				if (atTheOpenEnd && !openEndMayClose) {
					openEndMayClose = closesFromTheOpenEnd(from, chain, preset, host, closesAsked);
				}
				if (!atTheOpenEnd || !*openEndMayClose) {
					const std::size_t pair = latest.value_or(attempt.committedPairs.back());
					if (const auto ended =
							refuse(attempt, pair, construction::validationReason(construction::ValidationCode::WallClearanceTooSmall))) {
						return withTheClosesAsked(*ended);
					}
					continue;
				}
			}
			if (!nearASeam) {
				return withTheClosesAsked(attempt.chain);
			}
			std::optional<construction::AddedWall> openEnd;
			if (open) {
				openEnd = spans.back();
			}
			const construction::SeamVerdict verdict = judge.checkSeamClosures(into, added, openEnd);
			if (verdict.ok()) {
				return withTheClosesAsked(attempt.chain);
			}
			// What the chain has yet to close may be what its foundations need to join whole.
			if (open && verdict.walls.empty()) {
				if (!openEndMayClose) {
					openEndMayClose = closesFromTheOpenEnd(from, chain, preset, host, closesAsked);
				}
				if (*openEndMayClose) {
					return withTheClosesAsked(attempt.chain);
				}
			}
			// The pairs a wall the verdict names runs along; when it names none of the chain's own, the last pair
			// committed. The tool refuses the point that would make either (checkWallPoint), so only the chain's end
			// (its last pair no longer open) or a world changed under the chain gets here.
			std::vector<std::size_t> refused;
			for (const construction::SegmentId id : verdict.walls) {
				if (const std::optional<std::size_t> pair = pairOf(id); pair && std::ranges::find(refused, *pair) == refused.end()) {
					refused.push_back(*pair);
				}
			}
			if (refused.empty()) {
				refused.push_back(attempt.committedPairs.back());
			}
			for (const std::size_t pair : refused) {
				if (const auto ended = refuse(attempt, pair, construction::validationReason(verdict.result.code))) {
					return withTheClosesAsked(*ended);
				}
			}
		}
	}

	bool DrawingSystem::closesFromTheOpenEnd(
		const construction::ConstructionWorld& world,
		const std::vector<cedar::Vec2>&		   chain,
		const assets::ThicknessPreset&		   preset,
		construction::FoundationId			   host,
		std::vector<CloseGround>&			   closesAsked
	) const {
		// The close's own ground first, as closeVerdict reads it: the wall back over water, a ford, or unexplored
		// ground is refused at the close, so it can't be what lets the open end wait.
		const bool buildable = placementRefusal({chain.back(), chain.front()}).empty();
		closesAsked.push_back({.from = chain.back(), .to = chain.front(), .buildable = buildable});
		if (!buildable) {
			return false;
		}
		const construction::ConstructionValidator validator(ConstructionRegistry::Get().constraints(), world, frame_);
		if (!validator.validateWallPoint(ec::nearestMillimeters(chain), ec::nearestMillimeter(chain.front()), preset, host).ok()) {
			return false;
		}
		std::vector<cedar::Vec2> closed = chain;
		closed.push_back(chain.front());
		construction::ConstructionWorld trial;
		return commitWallSegments(world, trial, closed, preset, host, true, WallCommitStop::AtAnyRefusal).rejected == 0;
	}

	bool DrawingSystem::closesStillAnswer(const std::vector<CloseGround>& closesAsked) const {
		return std::ranges::all_of(closesAsked, [this](const CloseGround& close) {
			return placementRefusal({close.from, close.to}).empty() == close.buildable;
		});
	}

	DrawingSystem::WallPairsCommit DrawingSystem::commitWallPairs(
		construction::ConstructionWorld& into,
		const std::vector<cedar::Vec2>&	 chain,
		const assets::ThicknessPreset&	 preset,
		construction::FoundationId		 host,
		const std::vector<std::string>&	 judgedRefusals
	) const {
		// The validator reads `into`, so each pair is checked against the ones committed before it.
		const construction::ConstructionValidator validator(ConstructionRegistry::Get().constraints(), into, frame_);
		WallPairsCommit							  pairsCommit;
		WallChainCommit&						  commit = pairsCommit.chain;
		std::size_t								  pair = 0;
		commit.refusals.resize(chain.size() < 2 ? 0 : chain.size() - 1);
		const auto skip = [&commit, &pair](const std::string& reason) {
			++commit.rejected;
			if (commit.firstRefusal.empty()) {
				commit.firstRefusal = reason;
			}
			commit.refusals[pair] = reason;
		};
		// Read once, from the world committed into: every segment of the chain shares it, so the
		// chain is one owner (D12). A trial on a copy reads the same value the real commit will.
		const std::uint64_t placementOrder = into.version();
		for (; pair + 1 < chain.size(); ++pair) {
			const cedar::Vec2 start = chain[pair];
			const cedar::Vec2 end = chain[pair + 1];

			// Reject-don't-repair: skip the bad segment, keep the rest.
			if (!judgedRefusals[pair].empty()) {
				skip(judgedRefusals[pair]);
				continue;
			}
			if (const construction::ValidationResult check = validator.validateWallSpan(ec::nearestMillimeter(start), ec::nearestMillimeter(end), preset, host); !check.ok()) {
				skip(construction::validationReason(check.code));
				continue;
			}
			if (spanSplitsDemolishingWall(into, frame_, ec::nearestMillimeter(start), ec::nearestMillimeter(end))) {
				skip(kWallBeingDemolished);
				continue;
			}
			// The earlier segments are in `into` by now, so the segment is resolved among them.
			if (wallMeetsItems(into, {start, end}, preset)) {
				skip(construction::validationReason(construction::ValidationCode::MeetsPlacedItem));
				continue;
			}
			const construction::SegmentCommitResult result = into.commitSegment(
				frame_, ec::nearestMillimeter(start), ec::nearestMillimeter(end), activeMaterial_, activeThicknessPreset_, host, placementOrder
			);
			if (!result.ok()) {
				skip("segment rejected");
				continue;
			}
			// A single pair can create several segments (drawn through a junction,
			// or a T-split of an existing wall); count them all as committed.
			commit.committed += static_cast<int>(result.createdSegments.size());
			pairsCommit.committedPairs.push_back(pair);
		}
		return pairsCommit;
	}

	DrawingSystem::DevWallCommit DrawingSystem::devCommitWalls(
		const std::vector<world::WorldPoint>& pts,
		const std::string&					 material,
		const std::string&					 thicknessPreset,
		ec::FoundationId					 host,
		bool								 built
	) {
		// Dev/test bypass (mirrors the /api/dev/foundation path): commit each
		// consecutive pair straight to the topology with no soft-validator pass, so a
		// caller can stamp a wall loop in one shot. commitSegment still enforces the
		// hard topology invariants (zero-length, X-crossing, duplicate, T-split). The one soft
		// check it keeps is the opening clearance: a span that would leave an opening too near a
		// junction is skipped and counted.
		const std::uint64_t placementOrder = constructionWorld_.version();
		DevWallCommit		outcome;
		const assets::ThicknessPreset* preset = ConstructionRegistry::Get().getThicknessPreset(material, thicknessPreset);
		if (preset == nullptr) {
			LOG_ERROR(Game, "No walls committed: material '%s' has no wall thickness '%s'", material.c_str(), thicknessPreset.c_str());
			return outcome;
		}
		if (pts.empty()) {
			return outcome;
		}
		const auto*		   floor = constructionWorld_.get(host);
		const world::Frame frame = floor != nullptr ? constructionWorld_.structureFrame(floor->structure) : constructionWorld_.frameAt(pts.front());
		for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
			const geometry::Vec2i64 qa = frame.millimeters(pts[i]);
			const geometry::Vec2i64 qb = frame.millimeters(pts[i + 1]);
			const construction::ConstructionValidator devValidator(ConstructionRegistry::Get().constraints(), constructionWorld_, frame);
			if (!devValidator.checkSpanClearOfOpenings(qa, qb, *preset, host).ok()) {
				++outcome.skippedOnOpening;
				continue;
			}
			if (devValidator.bandMeetsRemoval(qa, qb, preset->halfThicknessMm) ||
				spanSplitsDemolishingWall(constructionWorld_, frame, qa, qb)) {
				++outcome.skippedOnRemoval;
				continue;
			}
			const auto				result = constructionWorld_.commitSegment(frame, qa, qb, material, thicknessPreset, host, placementOrder);
			if (!result.ok()) {
				continue;
			}
			if (built) {
				// Flip only the segments lying on the requested chain edge to Built (so
				// the spawned entity mirrors a complete wall and the version bump makes
				// them enclose a room now). A pre-existing wall this edge T-splits yields
				// halves that lie OFF [qa,qb]; they must keep their own (e.g. Blueprint)
				// state rather than be force-completed by the dev call. The edge's own
				// pieces end at qa, qb, or a wall end it joins on its way.
				const auto onEdge = [&qa, &qb](const geometry::Vec2i64& point) {
					return point == qa || point == qb || ec::restsOnWallInterior(point, qa, qb);
				};
				for (const ec::SegmentId id : result.createdSegments) {
					const ec::WallSegment* seg = constructionWorld_.getSegment(id);
					if (seg == nullptr) {
						continue;
					}
					const ec::Vertex* v0 = constructionWorld_.getVertex(seg->v0);
					const ec::Vertex* v1 = constructionWorld_.getVertex(seg->v1);
					if (v0 == nullptr || v1 == nullptr) {
						continue;
					}
					if (onEdge(*ec::inFrame(frame, constructionWorld_, *v0)) && onEdge(*ec::inFrame(frame, constructionWorld_, *v1))) {
						constructionWorld_.setSegmentState(id, ec::FoundationState::Built);
					}
				}
			}
			outcome.committed += static_cast<int>(result.createdSegments.size());
		}
		reconcileSegmentEntities();
		return outcome;
	}

	bool DrawingSystem::tryEdgeFill(cedar::Vec2 world) {
		const auto* preset = activePreset();
		if (preset == nullptr) {
			return false;
		}

		const ec::FoundationId host = constructionWorld_.lowestFoundationAt(frame_.point(ec::nearestMillimeter(world)));
		if (host == ec::kInvalidFoundation) {
			if (callbacks_.onToast) {
				callbacks_.onToast("No foundation", "Ctrl+click an edge inside a foundation");
			}
			return false;
		}
		if (foundationIsDemolishing(host)) {
			if (callbacks_.onToast) {
				callbacks_.onToast("Edge fill rejected", ec::validationReason(ec::ValidationCode::BeingDemolished));
			}
			return false;
		}

		const auto*									 foundation = constructionWorld_.get(host);
		const std::optional<geometry::RegionPolygon> footprint = foundation != nullptr ? ec::inFrame(frame_, constructionWorld_, *foundation) : std::nullopt;
		if (!footprint) {
			return false;
		}

		// Nearest foundation edge to the click: place a segment along its full span.
		// (v1 edge fill: the whole edge; gap-aware partial fill against existing walls
		// is a follow-up. It commits as a chain of one segment, whose span check
		// rejects an edge already walled as WallsOverlap, so this never double-stacks.)
		const geometry::RegionRings rings(*footprint);
		double						nearestSquared = std::numeric_limits<double>::max();
		std::size_t					nearestRing = 0;
		std::size_t					nearestEdge = 0;
		for (std::size_t ringIndex = 0; ringIndex < rings.size(); ++ringIndex) {
			const geometry::Ring& ring = rings[ringIndex];
			for (std::size_t edge = 0; edge < ring.size(); ++edge) {
				const glm::dvec2 start = glm::vec2(ec::metersFloatOf(ring[edge]));
				const glm::dvec2 along = glm::dvec2(glm::vec2(ec::metersFloatOf(ring[(edge + 1) % ring.size()]))) - start;
				const glm::dvec2 toPoint = glm::dvec2(glm::vec2(world)) - start;
				const double	 share = std::clamp(glm::dot(toPoint, along) / glm::dot(along, along), 0.0, 1.0);
				const glm::dvec2 off = toPoint - along * share;
				if (glm::dot(off, off) < nearestSquared) {
					nearestSquared = glm::dot(off, off);
					nearestRing = ringIndex;
					nearestEdge = edge;
				}
			}
		}

		// Outer-face-flush: the wall spans the two mitered inset corners, not the raw
		// foundation corners, so its full thickness sits on the foundation (design
		// "Alignment"). Adjacent edge fills share each corner exactly, joining cleanly.
		const cedar::Vec2 wallStart = ec::metersFloatOf(ec::outerFaceFlushCorner(rings, nearestRing, nearestEdge, preset->halfThicknessMm));
		const cedar::Vec2 wallEnd = ec::metersFloatOf(
			ec::outerFaceFlushCorner(rings, nearestRing, (nearestEdge + 1) % rings[nearestRing].size(), preset->halfThicknessMm)
		);

		// Edge fill bypasses the chain-commit gate, so apply the same whole-centerline nav
		// check here: the inset corners must lie on buildable ground (one shared predicate).
		if (!requirePlaceable({wallStart, wallEnd}, "wall")) {
			return false;
		}

		construction::ConstructionWorld after;
		if (const WallChainCommit commit = commitWallSegments(constructionWorld_, after, {wallStart, wallEnd}, *preset, host, true);
			commit.rejected > 0) {
			if (callbacks_.onToast) {
				callbacks_.onToast("Edge fill rejected", commit.firstRefusal);
			}
			return false;
		}
		constructionWorld_ = std::move(after);

		// Reconcile rather than spawn one entity: an edge that crosses an existing
		// wall splits it, so this commit can touch more than result.id.
		reconcileSegmentEntities();
		if (callbacks_.onToast) {
			callbacks_.onToast("Wall placed", "edge fill (" + activeMaterial_ + ")");
		}
		return true;
	}

	ecs::EntityID DrawingSystem::spawnWallSegmentEntity(ec::SegmentId segmentId) {
		if (ecsWorld_ == nullptr) {
			return ecs::EntityID{0};
		}

		const ec::WallSegment* segment = constructionWorld_.getSegment(segmentId);
		if (segment == nullptr || segment->entity != ecs::kInvalidEntity) {
			return segment != nullptr ? segment->entity : ecs::EntityID{0};
		}
		const ec::Vertex* vert0 = constructionWorld_.getVertex(segment->v0);
		const ec::Vertex* vert1 = constructionWorld_.getVertex(segment->v1);
		if (vert0 == nullptr || vert1 == nullptr) {
			return ecs::EntityID{0};
		}

		// Geometry from THIS segment's own endpoints, so a sub-segment of a split
		// span is priced by its real length, not the whole drawn span.
		const geometry::Vec2i64 span = vert1->millimeters - vert0->millimeters;
		const double			dx = static_cast<double>(span.x) * 1.0e-3;
		const double			dy = static_cast<double>(span.y) * 1.0e-3;
		const float				lengthMeters = static_cast<float>(std::sqrt(dx * dx + dy * dy));

		// Resolve material + preset from the SEGMENT, not the active tool: split
		// halves inherit the old wall's material/thickness, which may differ.
		const auto& registry = ConstructionRegistry::Get();
		const auto* preset = registry.getThicknessPreset(segment->material, segment->thicknessPreset);
		const auto* material = registry.getMaterial(segment->material);
		const float thicknessMeters = preset != nullptr ? preset->thicknessMeters : 0.0F;

		// Wall cost/work/HP scale with the area of the band (length x thickness),
		// times the material's per-m^2 rate, times the preset multiplier
		// (materials.xml: "length x thicknessMeters x rate x multiplier").
		const float areaEquivalent = lengthMeters * thicknessMeters;
		float		workRate = 0.0F;
		float		hpRate = 0.0F;
		if (material != nullptr && preset != nullptr) {
			workRate = material->workRatePerSquareMeter * preset->workMultiplier;
			hpRate = material->hp * preset->hpMultiplier;
		}

		auto entity = ecsWorld_->createEntity();

		ecsWorld_->addComponent<ecs::Structure>(entity, ecs::Structure{ecs::StructureKind::Wall, segmentId});

		const bool				built = segment->state == ec::FoundationState::Built;
		ecs::StructureBlueprint blueprint;
		const uint32_t			requiredQty =
			material != nullptr && preset != nullptr ? itemsForWall(static_cast<double>(lengthMeters), *preset, *material) : 0U;
		blueprint.workTotal = areaEquivalent * workRate;
		if (built) {
			// A Built segment's halves come from splitting an already-finished wall:
			// their entity mirrors a complete structure (full work done, manifest
			// already delivered) so the construction loop does not re-haul/re-build.
			blueprint.phase = ecs::StructureBlueprint::BuildPhase::Complete;
			blueprint.workDone = blueprint.workTotal;
			if (requiredQty > 0) {
				blueprint.required.emplace_back(segment->material, requiredQty);
				blueprint.delivered.emplace_back(segment->material, requiredQty);
			}
		} else {
			// Walls sit on a cleared, built foundation: no clear phase. They start
			// AwaitingMaterials; ConstructionSystem holds them there (umbrella
			// Blocked) until the host foundation is Built, then haul + build proceed.
			blueprint.phase = ecs::StructureBlueprint::BuildPhase::AwaitingMaterials;
			if (requiredQty > 0) {
				blueprint.required.emplace_back(segment->material, requiredQty);
			}
		}
		ecsWorld_->addComponent<ecs::StructureBlueprint>(entity, std::move(blueprint));

		const float maxHp = areaEquivalent * hpRate;
		ecsWorld_->addComponent<ecs::StructureHealth>(entity, ecs::StructureHealth{maxHp, maxHp});
		constructionWorld_.setSegmentEntity(segmentId, entity);
		placeWallEntity(*segment);

		LOG_INFO(
			Game,
			"Wall segment #%llu spawned: %.2f m x %.2f m (%s/%s), %u materials, %.0f work, host #%llu, entity %u, %s",
			static_cast<unsigned long long>(segmentId),
			static_cast<double>(lengthMeters),
			static_cast<double>(thicknessMeters),
			segment->material.c_str(),
			segment->thicknessPreset.c_str(),
			requiredQty,
			static_cast<double>(areaEquivalent * workRate),
			static_cast<unsigned long long>(segment->hostFoundation),
			static_cast<uint32_t>(entity),
			built ? "built" : "blueprint"
		);
		return entity;
	}

	void DrawingSystem::placeWallEntity(const ec::WallSegment& wall) {
		const ec::Vertex* start = constructionWorld_.getVertex(wall.v0);
		const ec::Vertex* end = constructionWorld_.getVertex(wall.v1);
		if (wall.entity == ecs::kInvalidEntity || start == nullptr || end == nullptr) {
			return;
		}
		const auto*							   preset = ConstructionRegistry::Get().getThicknessPreset(wall.material, wall.thicknessPreset);
		const world::Frame&					   frame = constructionWorld_.structureFrame(wall.structure);
		const world::WorldPoint				   midpoint = frame.point((frame.metersExact(start->point) + frame.metersExact(end->point)) * 0.5);
		const std::array<world::WorldPoint, 2> ends{start->point, end->point};
		ecs::placeStructure(*ecsWorld_, wall.entity, midpoint, ends, preset != nullptr ? preset->thicknessMeters * 0.5F : 0.0F);
	}

	void DrawingSystem::reconcileSegmentEntities() {
		if (ecsWorld_ == nullptr) {
			return;
		}

		// Destroy wall entities whose segment is gone (orphaned by a T-junction
		// split: splitSegmentAt clears the old segment's entity handle but the
		// entity itself outlives the topology record). Collect first, destroy
		// after, so we never mutate the registry mid-view-iteration.
		std::vector<ecs::EntityID> orphans;
		for (auto [entity, structure] : ecsWorld_->view<ecs::Structure>()) {
			if (structure.kind != ecs::StructureKind::Wall) {
				continue;
			}
			if (constructionWorld_.getSegment(structure.graphId) == nullptr) {
				orphans.push_back(entity);
			}
		}

		// Spawn an entity for every segment that lacks one (newly created chain
		// segments and the two halves of any split). spawnWallSegmentEntity no-ops
		// on a segment that already has one, so this is idempotent. The pieces of a
		// split are grouped by the wall they came from first, since spawning clears it.
		std::vector<std::pair<ecs::EntityID, std::vector<ec::SegmentId>>> splits;
		std::vector<ec::SegmentId>										  unspawned;
		for (const ec::WallSegment& segment : constructionWorld_.segments()) {
			if (segment.entity != ecs::kInvalidEntity) {
				continue;
			}
			unspawned.push_back(segment.id);
			if (segment.splitFrom == ecs::kInvalidEntity) {
				continue;
			}
			const auto group = std::ranges::find_if(splits, [&segment](const auto& split) { return split.first == segment.splitFrom; });
			if (group != splits.end()) {
				group->second.push_back(segment.id);
			} else {
				splits.push_back({segment.splitFrom, {segment.id}});
			}
		}
		for (const ec::SegmentId id : unspawned) {
			spawnWallSegmentEntity(id);
		}
		for (const auto& [parent, pieces] : splits) {
			if (std::ranges::find(orphans, parent) != orphans.end()) {
				shareSplitWallProgress(parent, pieces);
			}
		}

		for (const ecs::EntityID orphan : orphans) {
			ecsWorld_->destroyEntity(orphan);
		}
	}

	void DrawingSystem::shareSplitWallProgress(ecs::EntityID parent, const std::vector<ec::SegmentId>& pieces) {
		const auto* parentBlueprint = ecsWorld_->getComponent<ecs::StructureBlueprint>(parent);
		if (parentBlueprint == nullptr || pieces.empty()) {
			return;
		}
		// Each piece's length is measured in whole millimetres along the axis its drawn line runs most along, so
		// the pieces' lengths add up to the line's exactly and no float decides a share. The pieces are taken in
		// order of their lower corner then their upper one, a key no two pieces share, so a tie goes the same way
		// whichever end the wall was drawn from.
		struct Piece {
			ec::SegmentId			 id;
			geometry::Vec2i64		 lowerCorner;
			geometry::Vec2i64		 upperCorner;
			std::int64_t			 length;
			ecs::StructureBlueprint* blueprint;
		};
		std::vector<Piece> ordered;
		for (const ec::SegmentId id : pieces) {
			const ec::WallSegment*	segment = constructionWorld_.getSegment(id);
			const geometry::Vec2i64 from = constructionWorld_.getVertex(segment->v0)->millimeters;
			const geometry::Vec2i64 to = constructionWorld_.getVertex(segment->v1)->millimeters;
			const geometry::Vec2i64 line = segment->lineEnd - segment->lineStart;
			const bool				 alongX = std::abs(line.x) >= std::abs(line.y);
			const bool				 fromLower = std::tie(from.x, from.y) < std::tie(to.x, to.y);
			ordered.push_back(
				{.id = id,
				 .lowerCorner = fromLower ? from : to,
				 .upperCorner = fromLower ? to : from,
				 .length = alongX ? std::abs(to.x - from.x) : std::abs(to.y - from.y),
				 .blueprint = ecsWorld_->getComponent<ecs::StructureBlueprint>(segment->entity)}
			);
			if (ordered.back().blueprint == nullptr) {
				return;
			}
		}
		std::ranges::sort(ordered, [](const Piece& left, const Piece& right) {
			return std::tie(left.lowerCorner.x, left.lowerCorner.y, left.upperCorner.x, left.upperCorner.y) <
				   std::tie(right.lowerCorner.x, right.lowerCorner.y, right.upperCorner.x, right.upperCorner.y);
		});
		std::vector<std::int64_t>			  lengths;
		std::vector<ecs::StructureBlueprint*> blueprints;
		std::int64_t						  totalLength = 0;
		for (const Piece& piece : ordered) {
			lengths.push_back(piece.length);
			blueprints.push_back(piece.blueprint);
			totalLength += piece.length;
		}
		if (totalLength <= 0) {
			return;
		}

		// The pieces need what the wall needed, shared by length in whole units that add up to it, rather than
		// each priced on its own: rounding each piece up would make the wall cost more for being split.
		for (ecs::StructureBlueprint* blueprint : blueprints) {
			blueprint->required.clear();
		}
		for (const auto& [defName, quantity] : parentBlueprint->required) {
			const std::vector<uint32_t> shares = shareByLength(quantity, lengths, totalLength);
			for (std::size_t index = 0; index < pieces.size(); ++index) {
				if (shares[index] > 0) {
					blueprints[index]->required.emplace_back(defName, shares[index]);
				}
			}
		}

		// An order to take the wall down, and what of that is done, is each piece's, and so is its damage.
		const auto* parentHealth = ecsWorld_->getComponent<ecs::StructureHealth>(parent);
		for (const Piece& piece : ordered) {
			piece.blueprint->demolishing = parentBlueprint->demolishing;
			piece.blueprint->teardownBegun = parentBlueprint->teardownBegun;
			auto* health = ecsWorld_->getComponent<ecs::StructureHealth>(constructionWorld_.getSegment(piece.id)->entity);
			if (health != nullptr && parentHealth != nullptr && parentHealth->maxHp > 0.0F) {
				health->hp = health->maxHp * (parentHealth->hp / parentHealth->maxHp);
			}
		}

		// A built wall's pieces are built, holding what they need.
		if (parentBlueprint->phase == ecs::StructureBlueprint::BuildPhase::Complete) {
			for (ecs::StructureBlueprint* blueprint : blueprints) {
				blueprint->delivered = blueprint->required;
				blueprint->workDone = parentBlueprint->demolishing ? blueprint->workTotal * parentBlueprint->progress() : blueprint->workTotal;
			}
			return;
		}

		// Work by length. Delivered materials by length too, each piece's share rounded down and capped at what it
		// needs, the remainder handed to the pieces with room, in order; the pieces need what the wall needed, so
		// all of it fits.
		const auto requiredOf = [](const ecs::StructureBlueprint& blueprint, const std::string& defName) {
			const auto entry = std::ranges::find_if(blueprint.required, [&defName](const auto& item) { return item.first == defName; });
			return entry != blueprint.required.end() ? entry->second : 0U;
		};
		for (std::size_t index = 0; index < pieces.size(); ++index) {
			blueprints[index]->delivered.clear();
			blueprints[index]->workDone = std::min(
				static_cast<float>(static_cast<double>(parentBlueprint->workDone) * static_cast<double>(lengths[index]) / static_cast<double>(totalLength)),
				blueprints[index]->workTotal
			);
		}
		for (const auto& [defName, quantity] : parentBlueprint->delivered) {
			std::vector<uint32_t> shares(pieces.size(), 0U);
			uint32_t			  handed = 0;
			for (std::size_t index = 0; index < pieces.size(); ++index) {
				shares[index] = std::min(
					requiredOf(*blueprints[index], defName), static_cast<uint32_t>(static_cast<std::int64_t>(quantity) * lengths[index] / totalLength)
				);
				handed += shares[index];
			}
			for (std::size_t index = 0; index < pieces.size() && handed < quantity; ++index) {
				const uint32_t extra = std::min(requiredOf(*blueprints[index], defName) - shares[index], quantity - handed);
				shares[index] += extra;
				handed += extra;
			}
			// More delivered than the wall needed (none should be) goes to the last piece, which drops it below.
			shares.back() += quantity - handed;
			for (std::size_t index = 0; index < pieces.size(); ++index) {
				if (shares[index] > 0) {
					blueprints[index]->delivered.emplace_back(defName, shares[index]);
				}
			}
		}
		auto* constructionSystem = ecsWorld_->tryGetSystem<ecs::ConstructionSystem>();
		for (std::size_t index = 0; index < ordered.size() && constructionSystem != nullptr; ++index) {
			const ecs::EntityID entity = constructionWorld_.getSegment(ordered[index].id)->entity;
			if (const auto* position = ecsWorld_->getComponent<ecs::Location>(entity); position != nullptr) {
				constructionSystem->dropDeliveredBeyondRequired(entity, position->point);
			}
		}
	}

	// =========================================================================
	// Opening tool. Unlike foundation/wall there is no multi-click chain: each
	// click is a one-shot placement of a door/window onto the nearest wall, blueprint or built.
	// snapOpening picks the segment + centerline t; validateOpening gates the
	// commit (margins, overlap, segment length); spawnOpeningBlueprintEntity
	// mirrors spawnWallSegmentEntity with the type's CONSTANT manifest/work.
	// =========================================================================

	const assets::OpeningTypeDef* DrawingSystem::activeOpeningType() const {
		return ConstructionRegistry::Get().getOpeningType(activeOpeningType_);
	}

	bool DrawingSystem::wallIsDemolishing(ec::SegmentId segment) const {
		const ec::WallSegment* host = constructionWorld_.getSegment(segment);
		if (ecsWorld_ == nullptr || host == nullptr || host->entity == ecs::kInvalidEntity) {
			return false;
		}
		const auto* blueprint = ecsWorld_->getComponent<ecs::StructureBlueprint>(host->entity);
		return blueprint != nullptr && blueprint->demolishing;
	}

	void DrawingSystem::handleOpeningMove(cedar::Vec2 world) {
		const auto* type = activeOpeningType();
		if (type == nullptr) {
			openingSnap_ = {};
			openingValidation_ = {};
			return;
		}

		const assets::SnappingConfig snapping = snappingAtZoom();
		ec::SnapEngine				 snap(snapping, constructionWorld_, frame_);
		openingSnap_ = snap.snapOpening(world, type->widthMeters);
		cursor_ = openingSnap_.point;
		openingUnexplored_ = openingSnap_.valid && !openingSeen(type->widthMeters);
		openingHostDemolishing_ = openingSnap_.valid && wallIsDemolishing(openingSnap_.segment);

		if (openingSnap_.valid) {
			ec::ConstructionValidator validator(ConstructionRegistry::Get().constraints(), constructionWorld_, frame_);
			openingValidation_ =
				validator.validateNewOpening(openingSnap_.segment, openingSnap_.t, type->name, type->material, activeOpeningThickness());
		} else {
			openingValidation_ = {};
		}
	}

	bool DrawingSystem::handleOpeningClick(cedar::Vec2 world) {
		const auto* type = activeOpeningType();
		if (type == nullptr) {
			if (callbacks_.onToast) {
				callbacks_.onToast("Unknown opening", activeOpeningType_ + " is not a known type");
			}
			return true;
		}

		// Refresh the snap/validity at the exact click position so a click commits the
		// same placement the preview showed.
		handleOpeningMove(world);

		if (!openingSnap_.valid) {
			if (callbacks_.onToast) {
				callbacks_.onToast("No wall", "an opening must sit on a wall");
			}
			return true;
		}
		if (openingUnexplored_) {
			if (callbacks_.onToast) {
				callbacks_.onToast("Can't build here", "opening: the area is unexplored");
			}
			return true;
		}
		if (openingHostDemolishing_) {
			if (callbacks_.onToast) {
				callbacks_.onToast("Can't build here", std::string("opening: ") + kWallBeingDemolished);
			}
			return true;
		}
		if (!clickVerdict().proposed) {
			return true;
		}
		if (!openingValidation_.ok()) {
			if (callbacks_.onToast) {
				callbacks_.onToast("Invalid opening", ec::validationReason(openingValidation_.code));
			}
			return true;
		}

		const ec::OpeningId id =
			constructionWorld_.addOpening(openingSnap_.segment, openingSnap_.t, type->name, type->material, activeOpeningThickness());
		if (id == ec::kInvalidOpening) {
			if (callbacks_.onToast) {
				callbacks_.onToast("Commit failed", "opening rejected");
			}
			return true;
		}

		spawnOpeningBlueprintEntity(id, /*built=*/false);
		recordPlacement(id);

		if (callbacks_.onToast) {
			callbacks_.onToast("Opening placed", type->name + " blueprint");
		}

		// Stay in the tool, ready for the next placement.
		return true;
	}

	ec::OpeningId DrawingSystem::devCommitOpening(
		ec::SegmentId segment, float t, const std::string& openingType, const std::string& thicknessPreset, bool built
	) {
		const auto* type = ConstructionRegistry::Get().getOpeningType(openingType);
		// As the opening tool refuses it: no new opening on a wall marked for demolition.
		if (type == nullptr || constructionWorld_.getSegment(segment) == nullptr || wallIsDemolishing(segment)) {
			return ec::kInvalidOpening;
		}

		const ec::OpeningId id = constructionWorld_.addOpening(segment, t, type->name, type->material, thicknessPreset);
		if (id == ec::kInvalidOpening) {
			return ec::kInvalidOpening;
		}
		if (built) {
			constructionWorld_.setOpeningState(id, ec::FoundationState::Built);
		}
		spawnOpeningBlueprintEntity(id, built);
		return id;
	}

	ecs::EntityID DrawingSystem::spawnOpeningBlueprintEntity(ec::OpeningId openingId, bool built) {
		if (ecsWorld_ == nullptr) {
			return ecs::EntityID{0};
		}

		const ec::Opening* opening = constructionWorld_.getOpening(openingId);
		if (opening == nullptr || opening->entity != ecs::kInvalidEntity) {
			return opening != nullptr ? opening->entity : ecs::EntityID{0};
		}
		const ec::WallSegment* segment = constructionWorld_.getSegment(opening->segment);
		if (segment == nullptr) {
			return ecs::EntityID{0};
		}
		const ec::Vertex* vert0 = constructionWorld_.getVertex(segment->v0);
		const ec::Vertex* vert1 = constructionWorld_.getVertex(segment->v1);
		if (vert0 == nullptr || vert1 == nullptr) {
			return ecs::EntityID{0};
		}

		const auto* type = ConstructionRegistry::Get().getOpeningType(opening->type);
		if (type == nullptr) {
			return ecs::EntityID{0};
		}

		// Centerline world point at parameter t (lerp v0 -> v1, dequantized). This is
		// the opening's gameplay position (haul destination / build site).
		const world::Frame&		at = constructionWorld_.structureFrame(segment->structure);
		const geometry::Vec2i64 span = vert1->millimeters - vert0->millimeters;
		const double			t = static_cast<double>(opening->t);
		const glm::dvec2		center =
			at.metersExact(vert0->point) + glm::dvec2{static_cast<double>(span.x), static_cast<double>(span.y)} * (t * 1.0e-3);

		auto entity = ecsWorld_->createEntity();
		ecsWorld_->addComponent<ecs::Structure>(entity, ecs::Structure{ecs::StructureKind::Opening, openingId});

		// Opening cost/work are CONSTANTS per type (not area-derived): costItems and
		// workUnits straight from the type def. Manifest defName is the type's material.
		const auto requiredQty = static_cast<uint32_t>(std::ceil(static_cast<double>(type->costItems)));

		ecs::StructureBlueprint blueprint;
		blueprint.workTotal = type->workUnits;
		if (built) {
			// Mirror spawnWallSegmentEntity's built branch: a complete opening (full
			// work, manifest already delivered) so the construction loop does not
			// re-haul / re-build it.
			blueprint.phase = ecs::StructureBlueprint::BuildPhase::Complete;
			blueprint.workDone = blueprint.workTotal;
			if (requiredQty > 0) {
				blueprint.required.emplace_back(type->material, requiredQty);
				blueprint.delivered.emplace_back(type->material, requiredQty);
			}
		} else {
			// Openings have no clearing phase (like walls). Start AwaitingMaterials;
			// ConstructionSystem gates them until the host wall is Built, then haul + build proceed.
			blueprint.phase = ecs::StructureBlueprint::BuildPhase::AwaitingMaterials;
			if (requiredQty > 0) {
				blueprint.required.emplace_back(type->material, requiredQty);
			}
		}
		ecsWorld_->addComponent<ecs::StructureBlueprint>(entity, std::move(blueprint));

		// Openings are not area-derived, so HP is a small fixed value scaled by the
		// material's per-m^2 hp (a door/window is roughly a square meter of structure).
		const auto* material = ConstructionRegistry::Get().getMaterial(type->material);
		const float maxHp = material != nullptr ? material->hp : 1.0F;
		ecsWorld_->addComponent<ecs::StructureHealth>(entity, ecs::StructureHealth{maxHp, maxHp});
		const std::array<world::WorldPoint, 1> centerPoint{at.point(center)};
		ecs::placeStructure(*ecsWorld_, entity, centerPoint.front(), centerPoint, type->widthMeters * 0.5F);

		constructionWorld_.setOpeningEntity(openingId, entity);

		LOG_INFO(
			Game,
			"Opening #%llu spawned: %s (%s) on segment #%llu at t=%.2f, %u materials, %.0f work, entity %u, %s",
			static_cast<unsigned long long>(openingId),
			type->name.c_str(),
			type->material.c_str(),
			static_cast<unsigned long long>(opening->segment),
			static_cast<double>(t),
			requiredQty,
			static_cast<double>(type->workUnits),
			static_cast<uint32_t>(entity),
			built ? "built" : "blueprint"
		);
		return entity;
	}

	DrawingStatus DrawingSystem::status() const {
		DrawingStatus s;
		s.active = (state_ == DrawingState::Drawing);
		s.wall = (activeTool_ == ToolKind::Wall);
		s.opening = (activeTool_ == ToolKind::Opening);
		s.pointCount = static_cast<int>(points_.size());
		s.material = activeMaterial_;

		// The strip reads the verdict the preview reads, so the two cannot disagree.
		const ClickVerdict click = clickVerdict();
		s.valid = click.valid;
		s.message = click.reason;

		if (activeTool_ == ToolKind::Opening) {
			s.openingType = activeOpeningType_;
			s.openingThickness = activeOpeningThickness();
			if (const auto* type = activeOpeningType()) {
				s.openingWidthMeters = type->widthMeters;
				s.material = type->material;
			}
			const ec::WallSegment* wall =
				followingPointer_ && openingSnap_.valid ? constructionWorld_.getSegment(openingSnap_.segment) : nullptr;
			if (wall != nullptr) {
				for (const assets::OpeningThickness& thickness : ConstructionRegistry::Get().openingThicknesses()) {
					if (!ec::openingFitsWall(thickness, *wall)) {
						s.openingThicknessesRefused.push_back(thickness.name);
					}
				}
			}
			// Paused, the strip asks for a wall (statusHint's pending hint, no reason).
			if (!followingPointer_) {
				s.valid = false;
			}
			return s;
		}

		if (activeTool_ == ToolKind::Wall) {
			s.thicknessPreset = activeThicknessPreset_;

			// Length of the committed chain so far, plus the live rubber-band segment.
			auto dist = [](cedar::Vec2 a, cedar::Vec2 b) -> float {
				const double dx = static_cast<double>(b.x) - a.x;
				const double dy = static_cast<double>(b.y) - a.y;
				return static_cast<float>(std::sqrt(dx * dx + dy * dy));
			};
			float total = 0.0F;
			for (std::size_t i = 0; i + 1 < points_.size(); ++i) {
				total += dist(points_[i], points_[i + 1]);
			}
			if (!points_.empty() && followingPointer_) {
				s.segmentLengthMeters = dist(points_.back(), cursor_);
			}
			s.totalLengthMeters = total + s.segmentLengthMeters;

			// Each wall of the chain needs whole items of its own, as it will once placed.
			const auto* preset = activePreset();
			const auto* material = ConstructionRegistry::Get().getMaterial(activeMaterial_);
			if (preset != nullptr && material != nullptr) {
				const float areaEq = s.totalLengthMeters * preset->thicknessMeters;
				for (std::size_t i = 0; i + 1 < points_.size(); ++i) {
					s.wallCost += itemsForWall(static_cast<double>(dist(points_[i], points_[i + 1])), *preset, *material);
				}
				s.wallCost += itemsForWall(static_cast<double>(s.segmentLengthMeters), *preset, *material);
				s.wallWork = areaEq * material->workRatePerSquareMeter * preset->workMultiplier;
			}
			return s;
		}

		if (activeTool_ == ToolKind::FoundationModify) {
			// The material is the target's. The area is the outline the commit would leave
			// while the click would commit, and the target's own otherwise.
			s.modify = true;
			s.modifySubtract = modifySubtracting();
			s.subtractToggle = subtractToggle_;
			if (const auto* target = constructionWorld_.get(modifyTarget_)) {
				s.material = target->material;
			}
			const float current = constructionWorld_.areaSquareMeters(modifyTarget_);
			s.areaSquareMeters = current;
			if (pointerPreview().trialOutline) {
				s.areaSquareMeters = static_cast<float>(geometry::regionAreaSquareMeters(modifyPreview_.outline));
				s.areaDeltaSquareMeters = s.areaSquareMeters - current;
				s.modifyTakes = cutTakesText(modifyPreview_, constructionWorld_);
			}
			return s;
		}

		// The foundation tools: the area tracks the shape whatever its validity, once there is
		// a closed one (three placed points, or a rectangle's two corners).
		s.foundationTool = activeFoundationTool();
		s.finishesOnEdge = closesOnEdge();
		if (rectangleCorners_.size() >= kMinClosingShapePoints || points_.size() >= kMinClosingShapePoints || s.finishesOnEdge) {
			s.areaSquareMeters = static_cast<float>(std::abs(geometry::signedAreaSquareMeters(ec::nearestMillimeters(closingShape()))));
		}
		return s;
	}

	DrawingSnapshot DrawingSystem::snapshot() const {
		DrawingSnapshot shot;
		shot.frame = frame_;
		shot.tool = activeTool();
		shot.lengthIncrementMeters = snappingAtZoom().lengthIncrementMeters;
		if (!shot.tool) {
			// The tool kind outlives the tool, so status() would still carry the last tool's extras.
			shot.verdict = {.valid = true, .proposed = false};
			shot.status = DrawingStatus{.active = false, .material = activeMaterial_};
			return shot;
		}

		shot.followingPointer = followingPointer_;
		if (followingPointer_) {
			shot.pointer = pointerWorld_;
		}
		shot.pressPending = hasPendingPress();
		shot.points = points_;
		shot.rectangleCorners = rectangleCorners_;
		shot.rectangleLabel = rectangleLabel_;
		shot.status = status();
		switch (activeTool_) {
			case ToolKind::FoundationModify:
				shot.modifyTarget = modifyTarget_;
				shot.modifySubtract = modifySubtracting();
				break;
			case ToolKind::Wall: shot.wallHost = wallHost_; break;
			case ToolKind::Opening: shot.openingType = activeOpeningType_; break;
			case ToolKind::Foundation:
			case ToolKind::FoundationRectangle: break;
		}

		const ClickVerdict click = clickVerdict();
		shot.verdict = {.valid = click.valid, .proposed = click.proposed, .reason = click.reason};
		if (activeTool_ == ToolKind::Opening) {
			if (followingPointer_) {
				shot.openingSnap = openingSnap_;
			}
			return shot;
		}
		if (followingPointer_) {
			std::optional<float> segmentLength;
			if (!points_.empty()) {
				segmentLength = std::hypot(lastSnap_.point.x - points_.back().x, lastSnap_.point.y - points_.back().y);
			}
			std::vector<construction::SnapGuide> guides(lastSnap_.guides.begin(), lastSnap_.guides.begin() + static_cast<std::ptrdiff_t>(lastSnap_.guideCount));
			shot.snap = DrawingSnapshot::Snap{
				.point = lastSnap_.point,
				.kind = lastSnap_.kind,
				.rectangleKind = rectangleSnapKind_,
				.guides = std::move(guides),
				.lengthSnap = lastSnap_.lengthSnap,
				.lengthMeters = lastSnap_.lengthMeters,
				.segmentLengthMeters = segmentLength,
				.matchedEdgeCount = lastSnap_.matchedEdgeCount,
				.commonLengths = std::vector<float>(lastSnap_.commonLengths.begin(), lastSnap_.commonLengths.begin() + static_cast<std::ptrdiff_t>(lastSnap_.commonLengthCount)),
				.closesShape = willClose_,
			};
		}
		return shot;
	}

	float DrawingSystem::blueprintProgress(ecs::EntityID entity) const {
		if (ecsWorld_ != nullptr) {
			if (const auto* bp = ecsWorld_->getComponent<ecs::StructureBlueprint>(entity)) {
				return bp->progress();
			}
		}
		return 0.0F;
	}

	void DrawingSystem::renderCommitted(int viewportW, int viewportH, std::span<const construction::SegmentId> drawnFlat) {
		if (camera_ == nullptr) {
			return;
		}

		// Geometry + state-derived styling come from the version-keyed cache;
		// only build progress (ECS blueprint workDone/workTotal) is read per frame.
		// A blueprint foundation's step lines follow the detail level the camera's
		// density picks, as a built floor's faces do.
		const assets::GameViewConfig& viewConfig = assets::GameViewConfig::Get();
		committedCache_.refresh(
			constructionWorld_,
			drawnFlat,
			{
				.detailLevel = assets::detailLevelFor(viewConfig.config().walls.detailLevels, kPixelsPerMeter * camera_->zoom()),
				.viewRevision = viewConfig.revision(),
				.foundationHeightMeters = ConstructionRegistry::Get().constraints().foundationHeightMeters,
			}
		);

		// Cull to the viewport, in each piece's own frame. The margin covers outline widths and the band
		// half-thickness so edge geometry doesn't pop at the screen border.
		constexpr float			 kCullMarginMeters = 2.0F;
		const world::VisibleGround visible = camera_->visibleGround(viewportW, viewportH, kPixelsPerMeter);

		const auto&				fs = ConstructionRegistry::Get().rendering().foundation;
		const auto&				blueprintStyle = ConstructionRegistry::Get().rendering().blueprint;
		const cedar::Color blueprintLine = toColor(blueprintStyle.lineColor, blueprintStyle.lineAlpha);

		// --- Unbuilt foundations: the wireframe of the slab, with a fill (D8) ----------
		// Each renders in three layers over its floor: a faint translucent "blueprint"
		// base fill always, then a fill in the floor's colour whose alpha ramps with
		// build progress (workDone/workTotal from the blueprint entity), then its outline
		// and the lines of the step it will have when built, in the line every blueprint
		// wears. A built foundation is drawn by the floor views.
		std::vector<cedar::Vec2> fill;
		const auto drawLoop = [](const std::vector<cedar::Vec2>& loop, const auto& toScreen, const cedar::LineStyle& style, const char* id, int key) {
			for (std::size_t corner = 0; corner < loop.size(); ++corner) {
				cedar::Primitives::drawLine({
					.start = toScreen(loop[corner]),
					.end = toScreen(loop[(corner + 1) % loop.size()]),
					.style = style,
					.id = id,
					.key = key,
				});
			}
		};
		for (const auto& g : committedCache_.foundations()) {
			if (!g.aabb.intersects(visibleIn(g.frame, visible, kCullMarginMeters))) {
				continue;
			}
			const float progress = blueprintProgress(g.entity);
			const auto	toScreen = [&](cedar::Vec2 meters) {
				 return camera_->worldToScreen(g.frame.point(meters), viewportW, viewportH, kPixelsPerMeter);
			};

			fill.clear();
			fill.reserve(g.fillVertices.size());
			for (const auto& v : g.fillVertices) {
				fill.push_back(toScreen(v));
			}

			// Layer 1: faint blueprint base (always present, reads as the planned footprint).
			cedar::Primitives::drawTriangles({
				.vertices = fill.data(),
				.indices = g.fillIndices.data(),
				.vertexCount = fill.size(),
				.indexCount = g.fillIndices.size(),
				.color = toColor(fs.blueprintFill),
				.id = "committed_foundation_base",
				.key = 50,
			});

			// Layer 2: progress fill, alpha proportional to workDone/workTotal. Ramps from a
			// barely-there tint at 0% to nearly the floor's own colour at 100%.
			if (progress > 0.0F) {
				const float fillAlpha = fs.progressAlphaMin + (fs.progressAlphaMax - fs.progressAlphaMin) * progress;
				cedar::Primitives::drawTriangles({
					.vertices = fill.data(),
					.indices = g.fillIndices.data(),
					.vertexCount = fill.size(),
					.indexCount = g.fillIndices.size(),
					.color = {g.matColor.r, g.matColor.g, g.matColor.b, fillAlpha},
					.id = "committed_foundation_progress",
					.key = 51,
				});
			}

			// Layer 3: the outline and the step's lines. The fills cover the floor and never
			// the step's face.
			const cedar::LineStyle outlineStyle{.color = blueprintLine, .width = blueprintStyle.lineWidth};
			drawLoop(g.ring, toScreen, outlineStyle, "committed_foundation_edge", 52);
			for (const std::vector<cedar::Vec2>& hole : g.holes) {
				drawLoop(hole, toScreen, outlineStyle, "committed_foundation_edge", 52);
			}
			for (const auto& line : g.stepLines) {
				cedar::Primitives::drawLine({
					.start = toScreen(line[0]),
					.end = toScreen(line[1]),
					.style = {.color = blueprintLine, .width = blueprintStyle.lineWidth},
					.id = "committed_foundation_step",
					.key = 52,
				});
			}
		}

		// A part a pending removal is taking off: the cut's look over the floor it still is.
		const auto&				removalStyle = ConstructionRegistry::Get().rendering().preview;
		const cedar::Color removalFill = toColor(removalStyle.subtractColor, removalStyle.removalFillAlpha);
		const cedar::Color removalEdge = toColor(removalStyle.subtractColor);
		for (const auto& part : committedCache_.removals()) {
			if (!part.aabb.intersects(visibleIn(part.frame, visible, kCullMarginMeters))) {
				continue;
			}
			const auto toScreen = [&](cedar::Vec2 meters) {
				return camera_->worldToScreen(part.frame.point(meters), viewportW, viewportH, kPixelsPerMeter);
			};
			fill.clear();
			for (const auto& vertex : part.fillVertices) {
				fill.push_back(toScreen(vertex));
			}
			cedar::Primitives::drawTriangles({
				.vertices = fill.data(),
				.indices = part.fillIndices.data(),
				.vertexCount = fill.size(),
				.indexCount = part.fillIndices.size(),
				.color = removalFill,
				.id = "committed_removal_fill",
				.key = 53,
			});
			const cedar::LineStyle edgeStyle{.color = removalEdge, .width = removalStyle.lineWidth};
			drawLoop(part.ring, toScreen, edgeStyle, "committed_removal_edge", 54);
			for (const std::vector<cedar::Vec2>& hole : part.holes) {
				drawLoop(hole, toScreen, edgeStyle, "committed_removal_edge", 54);
			}
		}

		// The centrelines of the wall graphs with no wall view and the openings on them, from the same cache. The
		// z values (50-64) only order committed construction against itself: the caller flushes this pass before
		// the entity pass, so they never compete with entity, preview, or UI order.
		renderCommittedWalls(viewportW, viewportH);
		renderCommittedOpenings(visible, kCullMarginMeters, viewportW, viewportH);
	}

	void DrawingSystem::renderPreview(int viewportWidth, int viewportHeight, float uiScale) {
		if (camera_ == nullptr || state_ != DrawingState::Drawing) {
			return;
		}

		const std::optional<FeedbackLabel> refusal = refusalLabel(viewportWidth, viewportHeight, uiScale, measureFeedbackText);
		switch (activeTool_) {
			case ToolKind::Foundation:
			case ToolKind::FoundationModify:
				renderPolygonPreview(viewportWidth, viewportHeight, uiScale, refusal);
				break;
			case ToolKind::FoundationRectangle:
				renderRectanglePreview(viewportWidth, viewportHeight, uiScale, refusal);
				break;
			case ToolKind::Wall:
				renderWallChainPreview(viewportWidth, viewportHeight, uiScale, refusal);
				break;
			case ToolKind::Opening:
				renderOpeningGhost(viewportWidth, viewportHeight);
				break;
		}

		if (refusal) {
			drawRefusalLabel(activeTool_, *refusal);
		}
	}

	void DrawingSystem::renderPolygonPreview(
		int viewportWidth, int viewportHeight, float uiScale, const std::optional<FeedbackLabel>& refusal
	) {
		const auto& previewStyle = ConstructionRegistry::Get().rendering().preview;

		auto toScreen = [&](cedar::Vec2 world) -> cedar::Vec2 {
			return camera_->worldToScreen(frame_.point(world), viewportWidth, viewportHeight, kPixelsPerMeter);
		};

		// Modify: the target and the outline the commit would leave, under the chain.
		const bool modifying = activeTool_ == ToolKind::FoundationModify;
		if (modifying) {
			renderModifyPreview(viewportWidth, viewportHeight);
		}

		// The band and fill read what the click would do: while it closes, whether the close
		// commits (the halo draws only then); otherwise whether the point may be placed. A cut
		// draws in the subtract colour.
		const bool				valid = previewVerdict().valid;
		const cedar::Color badColor = invalidColor_; // red
		const cedar::Color drawnColor =
			toColor(modifying && modifySubtracting() ? previewStyle.subtractColor : previewStyle.drawingColor);
		const cedar::Color lineColor = valid ? drawnColor : badColor;

		// A click that closes the shape places it fitted to its neighbours, so it is drawn so.
		const bool				 closing = !modifying && willClose_;
		std::vector<cedar::Vec2> screen;
		for (const cedar::Vec2 point : closing ? closingShape() : points_) {
			screen.push_back(toScreen(point));
		}

		// Faint fill once >= 3 points (the implied closed polygon). Modify's chain is open.
		if (!modifying && screen.size() >= 3) {
			const cedar::Color fillColor{lineColor.r, lineColor.g, lineColor.b, previewStyle.fillPreviewAlpha};
			fillPolygon(screen, fillColor, "drawing_fill_preview", 900);
		}

		// Committed edges between placed points. A shape finishing on a foundation's edge has sides not
		// placed yet among them, so all of it reads the close's verdict.
		for (std::size_t i = 0; i + 1 < screen.size(); ++i) {
			cedar::Primitives::drawLine({
				.start = screen[i],
				.end = screen[i + 1],
				.style = {.color = closesOnEdge() ? lineColor : drawnColor, .width = previewStyle.lineWidth},
				.id = "drawing_edge",
				.key = 901,
			});
		}

		// While the tool follows the pointer: the rubber band from the last placed point to the snapped
		// point, then the snap feedback, whose keys (904 up) put it over the edges, the band, and the
		// vertex dots.
		if (pointerPreview().snapFeedback && !points_.empty()) {
			cedar::Primitives::drawLine({
				.start = screen.back(),
				.end = closing ? screen.front() : toScreen(cursor_),
				.style = {.color = lineColor, .width = previewStyle.lineWidth},
				.id = "drawing_rubberband",
				.key = 902,
			});
		}
		drawPointerFeedback(viewportWidth, viewportHeight, uiScale, refusal);

		// Vertex dots.
		for (const auto& vertex : screen) {
			cedar::Primitives::drawCircle({
				.center = vertex,
				.radius = previewStyle.vertexRadiusPx,
				.style = {.fill = drawnColor},
				.id = "drawing_vertex",
				.key = 903,
			});
		}

		// Red highlight on the offending PLACED vertex/edge when a geometry constraint is
		// violated -- but not when the click will close (willClose_: the explicit origin
		// snap, or the near-start rescue): the point's verdict doesn't apply to a close.
		// Gated on the geometry result (not `valid`) because lastValidation_.vertexIndex
		// only indexes a placed vertex; off buildable ground, the snapped-point marker
		// turns red instead (drawSnapFeedback). A pointer resting on the point just placed, its
		// snapped point refused as too close, proposes nothing, so nothing is offending.
		if (!lastValidation_.ok() && !willClose_ && clickVerdict().proposed && !screen.empty()) {
			const std::size_t offending = std::min(lastValidation_.vertexIndex, screen.size() - 1);
			cedar::Primitives::drawCircle({
				.center = screen[offending],
				.radius = previewStyle.invalidVertexRadiusPx,
				.style = {.fill = {badColor.r, badColor.g, badColor.b, 0.5F}},
				.id = "drawing_invalid_vertex",
				.key = 905,
			});
		}
	}

	void DrawingSystem::renderRectanglePreview(
		int viewportWidth, int viewportHeight, float uiScale, const std::optional<FeedbackLabel>& refusal
	) {
		const auto& previewStyle = ConstructionRegistry::Get().rendering().preview;
		const auto	toScreen = [&](cedar::Vec2 world) -> cedar::Vec2 {
			 return camera_->worldToScreen(frame_.point(world), viewportWidth, viewportHeight, kPixelsPerMeter);
		};

		// The prototype's order: the first corner, the fill, and the outline, then the rings, the size label, and the marker over
		// them. The rectangle draws at the rings' key before the feedback, so the rings, drawn
		// later at the same key, go over it.
		const std::int32_t rectangleKey = feedbackLayerKey(ToolKind::FoundationRectangle, FeedbackLayer::Marker);
		const cedar::Color drawnColor = toColor(previewStyle.drawingColor);
		if (!points_.empty()) {
			cedar::Primitives::drawCircle({
				.center = toScreen(points_.front()),
				.radius = previewStyle.vertexRadiusPx,
				.style = {.fill = drawnColor},
				.id = "drawing_vertex",
				.key = rectangleKey,
			});
		}
		// The fill and outline read what the release would do, as the freeform band does.
		const cedar::Color lineColor = previewVerdict().valid ? drawnColor : invalidColor_;
		if (!rectangleCorners_.empty()) {
			std::vector<cedar::Vec2> screen;
			screen.reserve(rectangleCorners_.size());
			for (const cedar::Vec2 corner : rectangleCorners_) {
				screen.push_back(toScreen(corner));
			}
			fillPolygon(screen, {lineColor.r, lineColor.g, lineColor.b, previewStyle.fillPreviewAlpha}, "drawing_fill_preview", rectangleKey);
			for (std::size_t index = 0; index < screen.size(); ++index) {
				cedar::Primitives::drawLine({
					.start = screen[index],
					.end = screen[(index + 1) % screen.size()],
					.style = {.color = lineColor, .width = previewStyle.lineWidth},
					.id = "drawing_rubberband",
					.key = rectangleKey,
				});
			}
		}
		drawPointerFeedback(viewportWidth, viewportHeight, uiScale, refusal);
	}

	void DrawingSystem::drawPointerFeedback(
		int viewportWidth, int viewportHeight, float uiScale, const std::optional<FeedbackLabel>& refusal
	) const {
		if (pointerPreview().snapFeedback) {
			const auto& previewStyle = ConstructionRegistry::Get().rendering().preview;
			drawSnapFeedback(feedbackInput(previewStyle, viewportWidth, viewportHeight, uiScale, measureFeedbackText, refusal));
		}
	}

	namespace {

		// Filled polygon plus an outline via Primitives. Screen-space points.
		void fillRing(
			std::span<const cedar::Vec2> screen,
			cedar::Color				  fill,
			cedar::Color				  outline,
			float							  outlineWidth,
			const char*						  fillId,
			const char*						  edgeId,
			int								  zFill,
			int								  zEdge
		) {
			const std::size_t n = screen.size();
			if (n < 3) {
				return;
			}
			fillPolygon(screen, fill, fillId, zFill);
			for (std::size_t i = 0; i < n; ++i) {
				cedar::Primitives::drawLine({
					.start = screen[i],
					.end = screen[(i + 1) % n],
					.style = {.color = outline, .width = outlineWidth},
					.id = edgeId,
					.key = zEdge,
				});
			}
		}

	} // namespace

	void DrawingSystem::renderCommittedWalls(int viewportW, int viewportH) {
		const auto& ws = ConstructionRegistry::Get().rendering().wall;
		const auto& blueprintStyle = ConstructionRegistry::Get().rendering().blueprint;

		// No wall view could be built for these; bare centerlines still show the walls exist.
		for (const CenterlineGeom& line : committedCache_.fallbackCenterlines()) {
			cedar::Primitives::drawLine({
				.start = camera_->worldToScreen(line.frame.point(line.start), viewportW, viewportH, kPixelsPerMeter),
				.end = camera_->worldToScreen(line.frame.point(line.end), viewportW, viewportH, kPixelsPerMeter),
				.style = {.color = toColor(blueprintStyle.lineColor, 0.8F), .width = ws.outlineWidthBuilt},
				.id = "committed_wall_fallback",
				.key = 60,
			});
		}
	}

	namespace {

		// An opening's plan drawing, built in world metres and projected to the screen as foundations' are.
		template <typename ToScreen>
		void drawOpeningPlan(const worldview::OpeningPlanArgs& args, const ToScreen& toScreen, const char* id) {
			static thread_local cedar::TessellatedMesh mesh;
			mesh.clear();
			worldview::appendOpeningPlan(args, mesh);
			if (mesh.indices.empty()) {
				return;
			}
			for (cedar::Vec2& vertex : mesh.vertices) {
				vertex = toScreen(vertex);
			}
			cedar::Primitives::drawTriangles({
				.vertices = mesh.vertices.data(),
				.indices = mesh.indices.data(),
				.vertexCount = mesh.vertices.size(),
				.indexCount = mesh.indices.size(),
				.colors = mesh.colors.data(),
				.id = id,
				.key = 63,
			});
		}

	} // namespace

	void DrawingSystem::renderCommittedOpenings(const world::VisibleGround& visible, float marginMeters, int viewportW, int viewportH) {
		const auto& os = ConstructionRegistry::Get().rendering().opening;
		const auto& blueprintStyle = ConstructionRegistry::Get().rendering().blueprint;

		const float pixelsPerMeter = camera_->worldDistanceToScreen(1.0F, kPixelsPerMeter);

		for (const auto& g : committedCache_.openings()) {
			if (!g.aabb.intersects(visibleIn(g.frame, visible, marginMeters))) {
				continue;
			}
			const auto toScreen = [&](cedar::Vec2 meters) {
				return camera_->worldToScreen(g.frame.point(meters), viewportW, viewportH, kPixelsPerMeter);
			};
			if (!g.built) {
				// A blueprint is lines and no fill here as in a wall view (walls-with-height 7.8).
				for (std::size_t corner = 0; corner < g.footprint.size(); ++corner) {
					cedar::Primitives::drawLine({
						.start = toScreen(g.footprint[corner]),
						.end = toScreen(g.footprint[(corner + 1) % g.footprint.size()]),
						.style = {.color = toColor(blueprintStyle.lineColor, blueprintStyle.lineAlpha), .width = blueprintStyle.lineWidth},
						.id = "committed_opening_blueprint",
						.key = 63,
					});
				}
				continue;
			}
			drawOpeningPlan(
				{
					.footprint = g.footprint,
					.look =
						{
							.kind = g.window ? worldview::OpeningKind::Window : worldview::OpeningKind::Door,
							.color = g.matColor,
							.alpha = 1.0F,
							.outlineWidthPixels = os.outlineWidthBuilt,
						},
					.style = os,
					.pixelsPerMeter = pixelsPerMeter,
				},
				toScreen,
				"committed_opening"
			);
		}
	}

	void DrawingSystem::renderOpeningGhost(int viewportW, int viewportH) {
		const auto* type = activeOpeningType();
		if (type == nullptr || !pointerPreview().openingGhost) {
			return; // no wall in range: show nothing
		}

		auto toScreen = [&](cedar::Vec2 w) -> cedar::Vec2 {
			return camera_->worldToScreen(frame_.point(w), viewportW, viewportH, kPixelsPerMeter);
		};

		// Build a transient Opening at the snapped segment/t to reuse the shared
		// footprint geometry; it is never committed.
		ec::Opening ghost;
		ghost.segment = openingSnap_.segment;
		ghost.t = openingSnap_.t;
		ghost.type = type->name;
		ghost.material = type->material;
		ghost.thicknessPreset = activeOpeningThickness();
		const std::vector<cedar::Vec2> footprint = ec::metersFloatOf(openingFootprint(constructionWorld_, frame_, ghost));

		// The committed opening's shape in the green or red validity tint in place of the
		// material colour, translucent so it reads as a preview over the wall and ground.
		const auto& os = ConstructionRegistry::Get().rendering().opening;
		drawOpeningPlan(
			{
				.footprint = footprint,
				.look =
					{
						.kind = type->pathable ? worldview::OpeningKind::Door : worldview::OpeningKind::Window,
						.color = clickVerdict().valid ? validColor_ : invalidColor_,
						.alpha = os.ghostAlpha,
						.outlineWidthPixels = os.outlineWidthBuilt,
					},
				.style = os,
				.pixelsPerMeter = camera_->worldDistanceToScreen(1.0F, kPixelsPerMeter),
			},
			toScreen,
			"opening_ghost"
		);
	}

	std::optional<FeedbackLabel>
	DrawingSystem::refusalLabel(int viewportWidth, int viewportHeight, float uiScale, const MeasureTextSize& measure) const {
		if (camera_ == nullptr) {
			return std::nullopt;
		}
		std::string reason = previewVerdict().refusalReason;
		if (reason.empty()) {
			return std::nullopt;
		}
		return planRefusalLabel(
			{
				.reason = std::move(reason),
				.point = camera_->worldToScreen(frame_.point(cursor_), viewportWidth, viewportHeight, kPixelsPerMeter),
				.color = invalidColor_,
				.style = ConstructionRegistry::Get().rendering().preview,
				.viewportWidth = viewportWidth,
				.viewportHeight = viewportHeight,
				.uiScale = uiScale,
			},
			measure
		);
	}

	void DrawingSystem::renderModifyPreview(int viewportWidth, int viewportHeight) {
		const auto& previewStyle = ConstructionRegistry::Get().rendering().preview;
		auto		toScreen = [&](cedar::Vec2 world) -> cedar::Vec2 {
			   return camera_->worldToScreen(frame_.point(world), viewportWidth, viewportHeight, kPixelsPerMeter);
		};
		const auto drawRing = [&](const geometry::Ring& ring, cedar::Color color, float width, const char* id, int key) {
			for (std::size_t i = 0; i < ring.size(); ++i) {
				cedar::Primitives::drawLine({
					.start = toScreen(ec::metersFloatOf(ring[i])),
					.end = toScreen(ec::metersFloatOf(ring[(i + 1) % ring.size()])),
					.style = {.color = color, .width = width},
					.id = id,
					.key = key,
				});
			}
		};

		// The target, highlighted in the shape guide colour.
		if (const auto* target = constructionWorld_.get(modifyTarget_)) {
			const StyleColor highlight =
				previewStyle.guideColorMode == assets::GuideColorMode::BySource ? previewStyle.guideColorShape : previewStyle.guideColor;
			const geometry::RegionPolygon region = ec::inFrame(frame_, constructionWorld_, *target).value_or(geometry::RegionPolygon{});
			for (const geometry::Ring& ring : geometry::RegionRings(region)) {
				drawRing(
					ring,
					toColor(highlight, previewStyle.markerOpacity),
					previewStyle.lineWidth * kModifyTargetWidthFactor,
					"drawing_modify_target",
					897
				);
			}
		}

		// Outline only: the committed foundation already shows under it. An addition reads in
		// blueprint blue, a cut in the subtract colour, a refused commit red.
		if (pointerPreview().trialOutline) {
			const StyleColor		mode = modifyPreview_.subtract ? previewStyle.subtractColor : previewStyle.drawingColor;
			const cedar::Color color = previewVerdict().trialOutlineValid ? toColor(mode) : invalidColor_;
			// The piece added or cut is the closed polygon the chain makes with the outline, and takes
			// Freeform's faint fill.
			std::vector<cedar::VectorPath> piece;
			for (const geometry::Ring& ring : geometry::RegionRings(modifyPreview_.piece)) {
				cedar::VectorPath& loop = piece.emplace_back();
				for (const geometry::Vec2i64& corner : ring) {
					loop.vertices.push_back(toScreen(ec::metersFloatOf(corner)));
				}
			}
			fillPolygon(piece, {color.r, color.g, color.b, previewStyle.fillPreviewAlpha}, "drawing_modify_piece", 896);
			for (const geometry::Ring& ring : geometry::RegionRings(modifyPreview_.outline)) {
				drawRing(ring, color, previewStyle.lineWidth * kModifyTargetWidthFactor, "drawing_modify_outline", 898);
			}
		}
	}

	void DrawingSystem::renderWallChainPreview(
		int viewportWidth, int viewportHeight, float uiScale, const std::optional<FeedbackLabel>& refusal
	) {
		const auto& previewStyle = ConstructionRegistry::Get().rendering().preview;

		auto toScreen = [&](cedar::Vec2 world) -> cedar::Vec2 {
			return camera_->worldToScreen(frame_.point(world), viewportWidth, viewportHeight, kPixelsPerMeter);
		};

		// The band and centerline read what the click would do: while it closes the chain,
		// whether the close commits (the halo draws only then); otherwise whether the point
		// may be placed (off buildable ground reads red like a geometry violation).
		const bool				valid = previewVerdict().valid;
		const cedar::Color drawnColor = toColor(previewStyle.drawingColor);
		const cedar::Color lineColor = valid ? drawnColor : invalidColor_;

		std::vector<cedar::Vec2> screen;
		screen.reserve(points_.size());
		for (const auto& point : points_) {
			screen.push_back(toScreen(point));
		}

		// Thickness band preview for the committed chain + the rubber-band segment,
		// so the player sees the real footprint, not just a centerline.
		const auto* preset = activePreset();
		if (preset != nullptr) {
			const std::int64_t halfThick = preset->halfThicknessMm;

			auto drawBand = [&](cedar::Vec2 start, cedar::Vec2 end, cedar::Color line) {
				const cedar::Color color{line.r, line.g, line.b, previewStyle.bandPreviewAlpha};
				const geometry::Ring band = geometry::band(ec::nearestMillimeter(start), ec::nearestMillimeter(end), halfThick);
				if (band.size() < 3) {
					return;
				}
				std::vector<cedar::Vec2> bandScreen;
				bandScreen.reserve(band.size());
				for (const auto& corner : band) {
					bandScreen.push_back(toScreen(ec::metersFloatOf(corner)));
				}
				fillRing(bandScreen, color, {color.r, color.g, color.b, 0.0F}, 0.0F, "wall_preview_band", "", 906, 906);
			};

			for (std::size_t i = 0; i + 1 < points_.size(); ++i) {
				drawBand(points_[i], points_[i + 1], drawnColor);
			}
			if (!points_.empty() && pointerPreview().snapFeedback) {
				drawBand(points_.back(), cursor_, lineColor);
			}
		}

		// Centerlines between committed points.
		for (std::size_t i = 0; i + 1 < screen.size(); ++i) {
			cedar::Primitives::drawLine({
				.start = screen[i],
				.end = screen[i + 1],
				.style = {.color = drawnColor, .width = previewStyle.lineWidth},
				.id = "wall_centerline",
				.key = 907,
			});
		}

		// While the tool follows the pointer: the rubber band's centerline from the last point to the
		// snapped point, then the snap feedback, whose keys (912 up) put it over the bands, the
		// centerlines, and the vertex dots.
		if (pointerPreview().snapFeedback && !points_.empty()) {
			cedar::Primitives::drawLine({
				.start = screen.back(),
				.end = toScreen(cursor_),
				.style = {.color = lineColor, .width = previewStyle.lineWidth},
				.id = "wall_rubberband",
				.key = 908,
			});
		}
		drawPointerFeedback(viewportWidth, viewportHeight, uiScale, refusal);

		// Vertex dots. The snap-target ring (endpoint / T-junction / foundation-vertex snaps)
		// is drawSnapFeedback's, over the snapped-point marker.
		for (const auto& vertex : screen) {
			cedar::Primitives::drawCircle({
				.center = vertex,
				.radius = previewStyle.vertexRadiusPx,
				.style = {.fill = drawnColor},
				.id = "wall_vertex",
				.key = 909,
			});
		}
	}

} // namespace world_sim
