#pragma once

// Foundations as a thing to draw: the material they are laid in, what an outline of one must be, the blueprint a
// finished outline becomes, and changing one that stands (Modify).

#include "AreaTarget.h"

#include <construction/ConstructionValidator.h>
#include <construction/ConstructionWorld.h>
#include <ecs/EntityID.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace construction {
	class DrawnAreas;
}

namespace ecs {
	class NavigationSystem;
	class PlacedItemIndex;
	class World;
	struct StructureBlueprint;
} // namespace ecs

namespace world_sim {

	/// Why no foundation is placed in `material`: empty when the construction registry holds it with a floor, which one
	/// listed only for walls has not. The foundation tools, the dev foundation verb, and the dev test base all ask before
	/// they commit, so every foundation has a material, and with it the floor pattern and the colour it is drawn in.
	[[nodiscard]] std::string foundationMaterialRefusal(const std::string& material);

	class FoundationTarget final : public AreaTarget, public AreaModify {
	  public:
		/// Result of a Modify commit, from the tool or the dev verb.
		/// `extension` is the new extension blueprint's id for an addition to a Built
		/// foundation (0 otherwise); `removal` is the pending removal's id for a cut on a
		/// Built foundation (0 otherwise); `entity` is the entity that now carries the
		/// work (the resized target, the extension, or the removal order).
		struct ModifyOutcome {
			bool					   ok = false;
			std::string				   reason; // empty when ok
			construction::FoundationId target = construction::kInvalidFoundation;
			construction::FoundationId extension = construction::kInvalidFoundation;
			construction::RemovalId	   removal = construction::kInvalidRemoval;
			ecs::EntityID			   entity = ecs::kInvalidEntity;
			float					   areaSquareMeters = 0.0F; // the target's outline once the commit lands
		};

		/// `constructionWorld` outlives this. With no `ecsWorld` a foundation is topology alone and all ground counts as
		/// seen; with no `navigation` all of it is buildable.
		FoundationTarget(construction::ConstructionWorld& constructionWorld, ecs::World* ecsWorld, const ecs::NavigationSystem* navigation);

		/// Every area drawn, which a foundation overlaps none of but its own kind. With none set there is nothing but
		/// foundations.
		void setDrawnAreas(const construction::DrawnAreas* areas) { drawnAreas = areas; }

		/// The material the strip has picked, which walls are built in too.
		void							 setMaterial(const std::string& material) { chosenMaterial = material; }
		[[nodiscard]] const std::string& material() const { return chosenMaterial; }

		/// Spawn the ECS blueprint entity for committed foundation `id`, sized from its
		/// own ring and material (manifest, work, HP). kInvalidEntity for an unknown id.
		ecs::EntityID spawnBlueprintEntity(construction::FoundationId id);

		/// Validate and apply the finished Modify chain `chain` (both ends on
		/// `target`'s outline) as an addition, or with `subtract` a cut. The one Modify
		/// path: the tool's commit and /api/dev/foundation-modify both land here. A
		/// blueprint is reshaped in place (resizeBlueprintEntity), a cut cancelling the
		/// wall blueprints it takes; an addition to a Built foundation commits an extension
		/// blueprint that merges once built; a cut on a Built foundation places a pending
		/// removal order (spawnRemovalOrder) and takes its walls down (takeDownWalls).
		ModifyOutcome applyModify(construction::FoundationId target, const std::vector<world::WorldPoint>& chain, bool subtract);

		/// Foundation `id`'s ECS mirror blueprint (deliveries, work, demolish order),
		/// or nullptr when it has no live entity.
		[[nodiscard]] const ecs::StructureBlueprint* blueprintOf(construction::FoundationId id) const;

		/// The placed item index (installed items and pending install targets) a cut and a wall must keep clear of, or null
		/// with no placed item system.
		[[nodiscard]] const ecs::PlacedItemIndex* placedItems() const;

		/// Why no foundation is laid in `outline` for the other kinds of area drawn there ("overlaps Field 2"); empty when it
		/// may. Whoever commits one without the tool, a dev verb or a replay, asks it too.
		[[nodiscard]] std::string overlapRefusal(const world::Frame& frame, const geometry::Ring& outline) const;

		// --- AreaTarget ---

		[[nodiscard]] AreaUse				   use() const override { return AreaUse::Foundation; }
		[[nodiscard]] world::Frame			   frameAt(const world::WorldPoint& first) const override;
		[[nodiscard]] construction::SnapShapes snapShapes(const world::Frame& frame, double reachMeters) const override;
		[[nodiscard]] std::uint64_t			   version() const override;
		[[nodiscard]] geometry::Ring		   fitted(const world::Frame& frame, geometry::Ring ring) const override;
		[[nodiscard]] construction::RectangleShape
		fittedRectangle(const world::Frame& frame, const construction::RectangleShape& drawn, bool turns) const override;
		[[nodiscard]] std::int64_t leastPointDistanceMm() const override;
		[[nodiscard]] float		   sideClearanceMeters() const override;
		[[nodiscard]] construction::ValidationResult
		judgePoint(const world::Frame& frame, const geometry::Ring& placed, geometry::Vec2i64 candidate) const override;
		[[nodiscard]] std::string choiceRefusal() const override { return foundationMaterialRefusal(chosenMaterial); }
		[[nodiscard]] std::string shapeRefusal(const world::Frame& frame, const geometry::Ring& ring) const override;
		[[nodiscard]] std::string groundRefusal(const world::PointRing& outline) const override;
		[[nodiscard]] AreaNotice  refusedNotice(const std::string& reason) const override;
		AreaCommit				  commit(const world::Frame& frame, const geometry::Ring& ring) override;
		[[nodiscard]] AreaModify* modify() override { return this; }
		[[nodiscard]] AreaRows*	  rows() override { return nullptr; }
		void					  describe(const world::Frame& frame, const DrawnShape& shape, DrawingStatus& status) const override;

		// --- AreaModify ---

		[[nodiscard]] bool									 holds(std::uint64_t target) const override;
		[[nodiscard]] std::optional<geometry::RegionPolygon> outline(std::uint64_t target, const world::Frame& frame) const override;
		[[nodiscard]] construction::ValidationResult		 judgeChange(std::uint64_t target, bool subtract) const override;
		[[nodiscard]] construction::ValidationResult		 judgeChainPoint(
					std::uint64_t		  target,
					const world::Frame&	  frame,
					const geometry::Ring& chain,
					geometry::Vec2i64	  candidate
				) const override;
		[[nodiscard]] construction::FoundationModifyResult
		judgeChain(std::uint64_t target, const world::Frame& frame, const geometry::Ring& chain, bool subtract) const override;
		/// Its validation, then for an addition the ground the piece adds and what else is drawn there.
		[[nodiscard]] std::string
		changeRefusal(const construction::FoundationModifyResult& result, const world::Frame& frame) const override;
		[[nodiscard]] std::string changeRefusedTitle() const override;
		ModifyCommit			  commitChange(
						 std::uint64_t								 target,
						 const world::Frame&						 frame,
						 std::size_t								 chainPoints,
						 const construction::FoundationModifyResult& result
					 ) override;
		void describeChange(std::uint64_t target, const construction::FoundationModifyResult* trial, DrawingStatus& status) const override;

	  private:
		/// Apply a chain of `chainPoints` points already validated as `result` (judgeChain's, in `frame`),
		/// refusing it when changeRefusal does. applyModify validates, then lands here.
		ModifyOutcome applyValidatedModify(
			construction::FoundationId					target,
			const world::Frame&							frame,
			std::size_t									chainPoints,
			const construction::FoundationModifyResult& result
		);

		/// Re-size the mirror entity of a blueprint reshaped in place by `result` from `areaBefore`
		/// square metres to its new ring: manifest, HP, and position, its goal tree following the new
		/// footprint in place (ConstructionSystem::followReshapedFoundation). An addition goes back to
		/// Clearing (the added ground may hold blockers). A cut keeps its phase for the construction
		/// tick to re-decide, drops the materials beyond the smaller manifest on the ground it freed,
		/// and keeps the share of the work done that the area it keeps holds.
		void resizeBlueprintEntity(
			construction::FoundationId					id,
			float										areaBefore,
			const world::Frame&							frame,
			const construction::FoundationModifyResult& result
		);

		/// Take down the walls a cut takes (result.takenWalls), blueprint and built cuts alike: a built
		/// wall is marked for demolition (its openings follow through the demolition path), and a wall
		/// blueprint or a wall still being built is cancelled now, in the commit's frame, with the
		/// openings on it, through ConstructionSystem::cancelBlueprint: a construction tick later would
		/// leave a wall outside its host until then.
		void takeDownWalls(const construction::FoundationModifyResult& result);

		/// Record on removal `removal` the built walls of `result` takeDownWalls is about to order down, and
		/// the openings on them, leaving out any already ordered down: its cancel withdraws only these.
		void recordRemovalOrders(construction::RemovalId removal, const construction::FoundationModifyResult& result);

		/// Spawn the entity of removal `removal` on its Built foundation: at a point inside the
		/// part, demolishing, Complete, its work and materials the target's less what the outline the
		/// cut leaves would need (sizeFoundation), so the remainder keeps exactly its own share.
		ecs::EntityID spawnRemovalOrder(construction::RemovalId removal);

		construction::ConstructionWorld& constructionWorld;
		ecs::World*						 ecsWorld;
		const ecs::NavigationSystem*	 navigation;
		const construction::DrawnAreas*	 drawnAreas = nullptr;
		std::string						 chosenMaterial = "Wood";
	};

} // namespace world_sim
