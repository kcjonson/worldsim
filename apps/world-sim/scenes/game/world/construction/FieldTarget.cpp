#include "FieldTarget.h"

#include "DrawingSystem.h"
#include "RowDirection.h"

#include <assets/ConstructionRegistry.h>
#include <construction/BuildableGround.h>
#include <construction/ConstructionWorld.h>
#include <construction/DrawnAreas.h>
#include <construction/OutlineRules.h>
#include <construction/StructureFrame.h>
#include <ecs/World.h>
#include <ecs/systems/ConstructionSystem.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <fields/FieldEntity.h>
#include <fields/FieldStore.h>

#include <cedar/utils/Log.h>

#include <utility>

namespace world_sim {

	FieldTarget::FieldTarget(
		const construction::ConstructionWorld& constructionWorld,
		ecs::World&							   ecsWorld,
		const ecs::NavigationSystem*		   navigation,
		fields::FieldStore&					   store,
		const construction::DrawnAreas&		   areas
	)
		: constructionWorld(constructionWorld),
		  ecsWorld(ecsWorld),
		  navigation(navigation),
		  store(store),
		  areas(areas) {}

	world::Frame FieldTarget::frameAt(const world::WorldPoint& first) const {
		return constructionWorld.frameAt(first);
	}

	construction::SnapShapes FieldTarget::snapShapes(const world::Frame& frame, double reachMeters) const {
		return construction::areaSnapShapes(constructionWorld, areas, frame, reachMeters);
	}

	std::uint64_t FieldTarget::version() const {
		return areas.version();
	}

	geometry::Ring FieldTarget::fitted(const world::Frame& frame, geometry::Ring ring) const {
		return constructionWorld.fitted(frame, std::move(ring));
	}

	construction::RectangleShape
	FieldTarget::fittedRectangle(const world::Frame& frame, const construction::RectangleShape& drawn, bool turns) const {
		return construction::rectangleBeside(constructionWorld, frame, drawn, turns);
	}

	std::int64_t FieldTarget::leastPointDistanceMm() const {
		return store.config().outline.leastPointDistanceMm;
	}

	std::optional<std::size_t> FieldTarget::paintPointLimit() const {
		return static_cast<std::size_t>(store.config().outline.maxPoints);
	}

	construction::ValidationResult
	FieldTarget::judgePoint(const world::Frame& frame, const geometry::Ring& placed, geometry::Vec2i64 candidate) const {
		using construction::ValidationCode;
		const construction::OutlineLimits& limits = store.config().outline;
		if (construction::pointNearPole(frame, {candidate})) {
			return {.code = ValidationCode::TooCloseToPole, .vertexIndex = placed.size()};
		}
		if (!construction::withinStructureReach({candidate})) {
			return {.code = ValidationCode::AreaTooLarge, .vertexIndex = placed.size()};
		}
		geometry::Ring chain = placed;
		chain.push_back(candidate);
		if (construction::hasTooManyPoints(chain, limits)) {
			return {.code = ValidationCode::TooManyPoints, .vertexIndex = placed.size()};
		}
		if (const auto pair = construction::pointsTooClose(chain, /*closed=*/false, limits)) {
			return {.code = ValidationCode::VerticesTooClose, .vertexIndex = pair->first, .otherIndex = pair->second};
		}
		if (const auto pair = construction::edgesMeeting(chain, /*closed=*/false)) {
			return {.code = ValidationCode::SelfIntersects, .vertexIndex = pair->first, .otherIndex = pair->second};
		}
		return {};
	}

	std::string FieldTarget::handPlacedRefusal(const geometry::Ring& ring) const {
		const bool tooClose = construction::pointsTooClose(ring, /*closed=*/true, store.config().outline).has_value();
		return tooClose ? construction::validationReason(construction::ValidationCode::VerticesTooClose) : std::string();
	}

	std::string FieldTarget::shapeRefusal(const world::Frame& frame, const geometry::Ring& ring) const {
		if (std::string refusal = store.shapeRefusal(ring); !refusal.empty()) {
			return refusal;
		}
		if (construction::ringNearPole(frame, ring)) {
			return construction::validationReason(construction::ValidationCode::TooCloseToPole);
		}
		return areas.overlapRefusal(frame, ring);
	}

	// Nothing snaps in Paint, so an edge that lies along another area's is there by chance.
	std::string FieldTarget::paintedRefusal(const world::Frame& frame, const geometry::Ring& ring) const {
		return areas.touchRefusal(frame, ring);
	}

	std::string FieldTarget::groundRefusal(const world::PointRing& outline) const {
		return construction::groundRefusal(ecs::PlayerVisibilitySystem::gate(ecsWorld), navigation, outline);
	}

	AreaNotice FieldTarget::refusedNotice(const std::string& reason) const {
		return {.title = "Can't put a field here", .message = reason};
	}

	AreaCommit FieldTarget::commit(const world::Frame& frame, const geometry::Ring& ring) {
		const fields::FieldStore::Added added = fields::makeField(ecsWorld, store, areas, frame, ring, directionOver(ring));
		if (!added.refusal.empty()) {
			return {.ok = false, .notice = refusedNotice(added.refusal)};
		}
		const fields::Field& field = *store.get(added.id);
		LOG_INFO(
			Game, "%s drawn: %.1f m^2, rows at %.3f degrees", field.name.c_str(), geometry::signedAreaSquareMeters(field.ring),
			static_cast<double>(field.rowMillidegrees) / fields::kMillidegreesPerDegree
		);
		return {.ok = true, .notice = {.title = "Field placed", .message = field.name}};
	}

	void FieldTarget::describe(const world::Frame& frame, const DrawnShape& shape, DrawingStatus& status) const {
		auto* construction = ecsWorld.tryGetSystem<ecs::ConstructionSystem>();
		if (shape.ring.empty() || shape.refused.value_or(false) || construction == nullptr) {
			return;
		}
		const world::PointRing outline = frame.ring(shape.ring);
		const ecs::FieldLeft&  left = lookedOver.over(outline, shape.held, std::chrono::steady_clock::now(), [&] {
			 const bool isRefused = !shape.refused && (!handPlacedRefusal(shape.ring).empty() || !shapeRefusal(frame, shape.ring).empty() ||
													   !groundRefusal(outline).empty());
			 return isRefused ? ecs::FieldLeft{} : construction->wouldClear(outline);
		 });
		if (left.isKnown) {
			status.clears = leftText(left);
		}
	}

	std::int32_t FieldTarget::directionOver(const geometry::Ring& ring) const {
		return turnedMillidegrees ? *turnedMillidegrees : rowsAlongLength(ring);
	}

	void FieldTarget::turn(const geometry::Ring& ring, int direction, bool freeform) {
		turnedMillidegrees = steppedRows(directionOver(ring), direction, assets::ConstructionRegistry::Get().snapping(), freeform);
	}

	double FieldTarget::lineSpacingMeters() const {
		return store.config().rowLineSpacingMeters;
	}

} // namespace world_sim
