#include "FoundationTarget.h"

#include "DrawingStatusHint.h"
#include "DrawingSystem.h"
#include "FoundationSizing.h"

#include <assets/ConstructionRegistry.h>
#include <cedar/utils/Log.h>
#include <construction/BuildableGround.h>
#include <construction/DrawnAreas.h>
#include <construction/StructureFrame.h>
#include <ecs/ChunkHolding.h>
#include <ecs/World.h>
#include <ecs/components/Location.h>
#include <ecs/components/Structure.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/components/StructureHealth.h>
#include <ecs/systems/ConstructionSystem.h>
#include <ecs/systems/PlacedItemSystem.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <polygon/ChainSplice.h>
#include <polygon/Region.h>

#include <glm/vec2.hpp>

#include <algorithm>
#include <cstdint>
#include <utility>

namespace world_sim {

	namespace {

		// Why commitRemoval refused, in the validator's words where it has them.
		std::string removalRefusal(construction::CommitStatus status) {
			switch (status) {
				case construction::CommitStatus::ExtensionPending:
					return construction::validationReason(construction::ValidationCode::ExtensionPending);
				case construction::CommitStatus::RemovalPending:
					return construction::validationReason(construction::ValidationCode::RemovalPending);
				case construction::CommitStatus::UnknownFoundation:
					return construction::validationReason(construction::ValidationCode::FoundationNotFound);
				case construction::CommitStatus::TargetNotBuilt:
					return "the foundation is not built";
				case construction::CommitStatus::OverlapsExisting:
					return construction::validationReason(construction::ValidationCode::OverlapsExisting);
				case construction::CommitStatus::NotSimple:
					return construction::validationReason(construction::ValidationCode::SelfIntersects);
				default:
					return "not a valid shape";
			}
		}

	} // namespace

	std::string foundationMaterialRefusal(const std::string& material) {
		const assets::MaterialDef* held = assets::ConstructionRegistry::Get().getMaterial(material);
		if (held == nullptr) {
			return "unknown material '" + material + "'";
		}
		return held->floorPattern.palette.empty() ? material + " has no floor" : std::string();
	}

	FoundationTarget::FoundationTarget(
		construction::ConstructionWorld& constructionWorld,
		ecs::World*						 ecsWorld,
		const ecs::NavigationSystem*	 navigation
	)
		: constructionWorld(constructionWorld),
		  ecsWorld(ecsWorld),
		  navigation(navigation) {}

	const ecs::StructureBlueprint* FoundationTarget::blueprintOf(construction::FoundationId id) const {
		const auto* foundation = constructionWorld.get(id);
		if (ecsWorld == nullptr || foundation == nullptr) {
			return nullptr;
		}
		return ecsWorld->getComponent<ecs::StructureBlueprint>(foundation->entity);
	}

	const ecs::PlacedItemIndex* FoundationTarget::placedItems() const {
		const ecs::PlacedItemSystem* items = ecsWorld != nullptr ? ecsWorld->tryGetSystem<ecs::PlacedItemSystem>() : nullptr;
		return items != nullptr ? &items->items() : nullptr;
	}

	world::Frame FoundationTarget::frameAt(const world::WorldPoint& first) const {
		return constructionWorld.frameAt(first);
	}

	construction::SnapShapes FoundationTarget::snapShapes(const world::Frame& frame, double reachMeters) const {
		return drawnAreas != nullptr ? construction::areaSnapShapes(constructionWorld, *drawnAreas, frame, reachMeters)
									 : construction::foundationSnapShapes(constructionWorld, frame);
	}

	geometry::Ring FoundationTarget::fitted(const world::Frame& frame, geometry::Ring ring) const {
		return constructionWorld.fitted(frame, std::move(ring));
	}

	construction::RectangleShape
	FoundationTarget::fittedRectangle(const world::Frame& frame, const construction::RectangleShape& drawn, bool turns) const {
		return construction::rectangleBeside(constructionWorld, frame, drawn, turns);
	}

	std::int64_t FoundationTarget::leastPointDistanceMm() const {
		return assets::ConstructionRegistry::Get().constraints().minVertexSpacingMm;
	}

	float FoundationTarget::sideClearanceMeters() const {
		return assets::ConstructionRegistry::Get().constraints().segmentClearanceMeters;
	}

	construction::ValidationResult
	FoundationTarget::judgePoint(const world::Frame& frame, const geometry::Ring& placed, geometry::Vec2i64 candidate) const {
		const construction::ConstructionValidator validator(assets::ConstructionRegistry::Get().constraints(), constructionWorld, frame);
		return validator.validatePoint(placed, candidate);
	}

	std::string FoundationTarget::shapeRefusal(const world::Frame& frame, const geometry::Ring& ring) const {
		const construction::ConstructionValidator validator(assets::ConstructionRegistry::Get().constraints(), constructionWorld, frame);
		std::string refusal = construction::validationReason(validator.validateRing(ring, chosenMaterial).code);
		return refusal.empty() ? overlapRefusal(frame, ring) : refusal;
	}

	std::uint64_t FoundationTarget::version() const {
		return drawnAreas != nullptr ? drawnAreas->version() : constructionWorld.version();
	}

	std::string FoundationTarget::overlapRefusal(const world::Frame& frame, const geometry::Ring& outline) const {
		return drawnAreas != nullptr ? drawnAreas->overlapRefusal(frame, outline, construction::AreaKind::Foundation) : std::string();
	}

	std::string FoundationTarget::groundRefusal(const world::PointRing& outline) const {
		const ecs::PlayerVisibilitySystem* visibility = ecsWorld != nullptr ? ecs::PlayerVisibilitySystem::gate(*ecsWorld) : nullptr;
		return construction::groundRefusal(visibility, navigation, outline);
	}

	AreaNotice FoundationTarget::refusedNotice(const std::string& reason) const {
		return {.title = "Can't build here", .message = "foundation: " + reason};
	}

	AreaCommit FoundationTarget::commit(const world::Frame& frame, const geometry::Ring& ring) {
		const construction::CommitResult committed = constructionWorld.commitFoundation(frame, ring, chosenMaterial);
		if (!committed.ok()) {
			// The validator already gates most of these, so this catches the rare race / rounding.
			return {.ok = false, .notice = {.title = "Commit failed", .message = "foundation rejected"}};
		}
		spawnBlueprintEntity(committed.id);
		return {.ok = true, .notice = {.title = "Foundation placed", .message = chosenMaterial + " blueprint"}};
	}

	void FoundationTarget::describe(const world::Frame& /*frame*/, const geometry::Ring& /*shape*/, DrawingStatus& status) const {
		status.material = chosenMaterial;
	}

	ecs::EntityID FoundationTarget::spawnBlueprintEntity(construction::FoundationId id) {
		if (ecsWorld == nullptr) {
			return ecs::kInvalidEntity;
		}

		const auto* foundation = constructionWorld.get(id);
		if (foundation == nullptr) {
			return ecs::kInvalidEntity;
		}

		const float			   area = constructionWorld.areaSquareMeters(id);
		const FoundationSizing sizing = sizeFoundation(foundation->region(), foundation->material);

		auto entity = ecsWorld->createEntity();

		ecsWorld->addComponent<ecs::Structure>(entity, ecs::Structure{ecs::StructureKind::Foundation, id});

		ecs::StructureBlueprint blueprint;
		blueprint.phase = ecs::StructureBlueprint::BuildPhase::Clearing;
		if (sizing.requiredQty > 0) {
			blueprint.required.emplace_back(foundation->material, sizing.requiredQty);
		}
		blueprint.workTotal = sizing.workTotal;
		ecsWorld->addComponent<ecs::StructureBlueprint>(entity, std::move(blueprint));
		ecs::placeStructure(
			*ecsWorld, entity, sitePosition(foundation->ring, foundation->holes), foundation->ring, ecs::siteScanReachMeters()
		);

		// HP scales with area; full HP is only meaningful once built but the
		// component exists from creation (architecture: avoid a later migration).
		ecsWorld->addComponent<ecs::StructureHealth>(entity, ecs::StructureHealth{sizing.maxHp, sizing.maxHp});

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
		constructionWorld.setEntity(id, entity);
		return entity;
	}

	void FoundationTarget::resizeBlueprintEntity(
		construction::FoundationId					id,
		float										areaBefore,
		const world::Frame&							frame,
		const construction::FoundationModifyResult& result
	) {
		const auto* foundation = constructionWorld.get(id);
		if (ecsWorld == nullptr || foundation == nullptr) {
			return;
		}
		auto* blueprint = ecsWorld->getComponent<ecs::StructureBlueprint>(foundation->entity);
		if (blueprint == nullptr) {
			return;
		}
		auto& constructionSystem = ecsWorld->getSystem<ecs::ConstructionSystem>();

		const float			   areaAfter = constructionWorld.areaSquareMeters(id);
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

		if (auto* health = ecsWorld->getComponent<ecs::StructureHealth>(foundation->entity)) {
			*health = ecs::StructureHealth{sizing.maxHp, sizing.maxHp};
		}
		if (ecsWorld->hasComponent<ecs::Location>(foundation->entity)) {
			ecs::placeStructure(
				*ecsWorld,
				foundation->entity,
				sitePosition(foundation->ring, foundation->holes),
				foundation->ring,
				ecs::siteScanReachMeters()
			);
		}

		constructionSystem.followReshapedFoundation(foundation->entity);
	}

	void FoundationTarget::takeDownWalls(const construction::FoundationModifyResult& result) {
		if (ecsWorld == nullptr) {
			return;
		}
		auto& constructionSystem = ecsWorld->getSystem<ecs::ConstructionSystem>();
		for (const construction::SegmentId wall : result.takenWalls) {
			const construction::WallSegment* segment = constructionWorld.getSegment(wall);
			if (segment == nullptr) {
				continue;
			}
			if (construction::isBuilt(*segment)) {
				if (auto* blueprint = ecsWorld->getComponent<ecs::StructureBlueprint>(segment->entity)) {
					blueprint->demolishing = true;
				}
			} else {
				constructionSystem.cancelBlueprint(segment->entity);
			}
		}
	}

	void FoundationTarget::recordRemovalOrders(construction::RemovalId removalId, const construction::FoundationModifyResult& result) {
		if (ecsWorld == nullptr) {
			return;
		}
		const auto notYetOrdered = [this](ecs::EntityID entity) {
			const auto* blueprint = ecsWorld->getComponent<ecs::StructureBlueprint>(entity);
			return blueprint != nullptr && !blueprint->demolishing;
		};
		std::vector<construction::SegmentId> walls;
		for (const construction::SegmentId wall : result.takenWalls) {
			const construction::WallSegment* segment = constructionWorld.getSegment(wall);
			if (segment != nullptr && construction::isBuilt(*segment) && notYetOrdered(segment->entity)) {
				walls.push_back(wall);
			}
		}
		std::vector<construction::OpeningId> openings;
		for (const construction::OpeningId id : result.takenOpenings) {
			const construction::Opening* opening = constructionWorld.getOpening(id);
			if (opening != nullptr && std::find(walls.begin(), walls.end(), opening->segment) != walls.end() &&
				notYetOrdered(opening->entity)) {
				openings.push_back(id);
			}
		}
		constructionWorld.recordRemovalOrders(removalId, std::move(walls), std::move(openings));
	}

	ecs::EntityID FoundationTarget::spawnRemovalOrder(construction::RemovalId removalId) {
		const construction::FloorRemoval* removal = constructionWorld.getRemoval(removalId);
		const construction::Foundation*	  target = removal != nullptr ? constructionWorld.get(removal->target) : nullptr;
		const auto*						  targetBlueprint =
			  target != nullptr && ecsWorld != nullptr ? ecsWorld->getComponent<ecs::StructureBlueprint>(target->entity) : nullptr;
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

		const ecs::EntityID entity = ecsWorld->createEntity();
		ecsWorld->addComponent<ecs::Structure>(entity, ecs::Structure{ecs::StructureKind::FloorRemoval, removalId});
		ecsWorld->addComponent<ecs::StructureBlueprint>(entity, std::move(order));
		ecs::placeStructure(*ecsWorld, entity, sitePosition(removal->piece, removal->pieceHoles), removal->piece, 0.0F);
		constructionWorld.setRemovalEntity(removalId, entity);
		return entity;
	}

	FoundationTarget::ModifyOutcome
	FoundationTarget::applyModify(construction::FoundationId target, const std::vector<world::WorldPoint>& chain, bool subtract) {
		// The two ends land on the target as the tool lands them, once, and the chain is judged in the target's
		// structure's millimetres.
		if (chain.empty()) {
			// No chain to read: judgeChain refuses it, in any frame.
			const world::Frame frame;
			return applyValidatedModify(target, frame, 0, judgeChain(target, frame, {}, subtract));
		}
		const auto*		   edited = constructionWorld.get(target);
		const world::Frame frame =
			edited != nullptr ? constructionWorld.structureFrame(edited->structure) : constructionWorld.frameAt(chain.front());
		geometry::Ring chainMm;
		chainMm.reserve(chain.size());
		for (const world::WorldPoint& point : chain) {
			chainMm.push_back(frame.millimeters(point));
		}
		const std::optional<geometry::RegionPolygon> region = outline(target, frame);
		const auto									 land = [&](const world::WorldPoint& point, geometry::Vec2i64& landed) {
			  if (!region) {
				  return;
			  }
			  const glm::dvec2 at = frame.metersExact(point) * static_cast<double>(geometry::kMillimetersPerMeter);
			  if (const auto attach = landOn(*region, {at.x, at.y}, assets::ConstructionRegistry::Get().snapping())) {
				  landed = attach->point;
			  }
		};
		land(chain.front(), chainMm.front());
		land(chain.back(), chainMm.back());
		return applyValidatedModify(target, frame, chain.size(), judgeChain(target, frame, chainMm, subtract));
	}

	FoundationTarget::ModifyOutcome FoundationTarget::applyValidatedModify(
		construction::FoundationId					target,
		const world::Frame&							frame,
		std::size_t									chainPoints,
		const construction::FoundationModifyResult& result
	) {
		ModifyOutcome outcome;
		outcome.target = target;
		if (std::string refusal = changeRefusal(result, frame); !refusal.empty()) {
			outcome.reason = std::move(refusal);
			return outcome;
		}

		const auto* foundation = constructionWorld.get(target);
		if (foundation->state == construction::FoundationState::Built && result.subtract) {
			// The built outline stays as it is until the order's floor work is done.
			const construction::RemovalCommitResult removal = constructionWorld.commitRemoval(target, frame, result.piece, result.outline);
			if (!removal.ok()) {
				outcome.reason = removalRefusal(removal.status);
				return outcome;
			}
			outcome.entity = spawnRemovalOrder(removal.id);
			if (outcome.entity == ecs::kInvalidEntity) {
				constructionWorld.removeRemoval(removal.id);
				outcome.reason = "the foundation has no site to work";
				return outcome;
			}
			outcome.removal = removal.id;
			recordRemovalOrders(removal.id, result);
			takeDownWalls(result);
		} else if (foundation->state == construction::FoundationState::Built) {
			// The built outline stays as it is; the merge finds the stretch the piece shares with it.
			const construction::CommitResult extension = constructionWorld.commitExtension(target, frame, result.piece.outer);
			if (!extension.ok()) {
				outcome.reason = "extension rejected";
				return outcome;
			}
			outcome.extension = extension.id;
			outcome.entity = spawnBlueprintEntity(extension.id);
		} else {
			const float areaBefore = constructionWorld.areaSquareMeters(target);
			if (constructionWorld.reshapeFoundation(target, frame, result.outline) != construction::CommitStatus::Ok) {
				outcome.reason = "modify rejected";
				return outcome;
			}
			takeDownWalls(result);
			resizeBlueprintEntity(target, areaBefore, frame, result);
			outcome.entity = constructionWorld.get(target)->entity;
		}

		outcome.ok = true;
		outcome.areaSquareMeters = constructionWorld.areaSquareMeters(target);
		LOG_INFO(
			Game,
			"Foundation #%llu modified (%s, %zu points): outline %.1f m^2%s, %zu walls and %zu openings taken",
			static_cast<unsigned long long>(target),
			result.subtract ? "cut" : "addition",
			chainPoints,
			static_cast<double>(outcome.areaSquareMeters),
			outcome.extension != construction::kInvalidFoundation ? " (extension blueprint)"
			: outcome.removal != construction::kInvalidRemoval	  ? " (removal pending)"
																  : "",
			result.takenWalls.size(),
			result.takenOpenings.size()
		);
		return outcome;
	}

	bool FoundationTarget::holds(std::uint64_t target) const {
		return constructionWorld.get(target) != nullptr;
	}

	std::optional<geometry::RegionPolygon> FoundationTarget::outline(std::uint64_t target, const world::Frame& frame) const {
		const construction::Foundation* foundation = constructionWorld.get(target);
		return foundation != nullptr ? construction::inFrame(frame, constructionWorld, *foundation) : std::nullopt;
	}

	construction::ValidationResult FoundationTarget::judgeChange(std::uint64_t target, bool subtract) const {
		// Read from the target's state alone, so in no frame.
		const world::Frame						  frame;
		const construction::ConstructionValidator validator(assets::ConstructionRegistry::Get().constraints(), constructionWorld, frame);
		return validator.validateModifyTarget(target, subtract, blueprintOf(target));
	}

	construction::ValidationResult FoundationTarget::judgeChainPoint(
		std::uint64_t		  target,
		const world::Frame&	  frame,
		const geometry::Ring& chain,
		geometry::Vec2i64	  candidate
	) const {
		const construction::ConstructionValidator validator(assets::ConstructionRegistry::Get().constraints(), constructionWorld, frame);
		return validator.validateModifyPoint(target, chain, candidate);
	}

	construction::FoundationModifyResult
	FoundationTarget::judgeChain(std::uint64_t target, const world::Frame& frame, const geometry::Ring& chain, bool subtract) const {
		const construction::ConstructionValidator validator(
			assets::ConstructionRegistry::Get().constraints(), constructionWorld, frame, placedItems()
		);
		return validator.validateModify(target, chain, subtract, blueprintOf(target));
	}

	std::string FoundationTarget::changeRefusal(const construction::FoundationModifyResult& result, const world::Frame& frame) const {
		if (!result.ok()) {
			return construction::validationReason(result.validation.code);
		}
		if (result.subtract) {
			return {};
		}
		std::string refusal = groundRefusal(frame.ring(result.piece.outer));
		return refusal.empty() ? overlapRefusal(frame, result.piece.outer) : refusal;
	}

	std::string FoundationTarget::changeRefusedTitle() const {
		return "Can't modify foundation";
	}

	ModifyCommit FoundationTarget::commitChange(
		std::uint64_t								target,
		const world::Frame&							frame,
		std::size_t									chainPoints,
		const construction::FoundationModifyResult& result
	) {
		const ModifyOutcome outcome = applyValidatedModify(target, frame, chainPoints, result);
		if (!outcome.ok) {
			return {.ok = false, .notice = {.title = changeRefusedTitle(), .message = outcome.reason}};
		}
		if (outcome.extension != construction::kInvalidFoundation) {
			return {
				.ok = true,
				.notice = {.title = "Extension placed", .message = "merges into the foundation once built"},
				.leavesNewPiece = true,
			};
		}
		if (outcome.removal != construction::kInvalidRemoval) {
			return {
				.ok = true,
				.notice = {.title = "Removal placed", .message = "the part goes once its walls are down"},
				.endsTool = true,
			};
		}
		return {.ok = true, .notice = {.title = "Foundation reshaped", .message = result.subtract ? "area removed" : "area added"}};
	}

	void
	FoundationTarget::describeChange(std::uint64_t target, const construction::FoundationModifyResult* trial, DrawingStatus& status) const {
		if (const auto* foundation = constructionWorld.get(target)) {
			status.material = foundation->material;
		}
		const float current = constructionWorld.areaSquareMeters(target);
		status.areaSquareMeters = current;
		if (trial != nullptr) {
			status.areaSquareMeters = static_cast<float>(geometry::regionAreaSquareMeters(trial->outline));
			status.areaDeltaSquareMeters = status.areaSquareMeters - current;
			status.modifyTakes = cutTakesText(*trial, constructionWorld);
		}
	}

} // namespace world_sim
