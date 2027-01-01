#pragma once

// Fields as a thing to draw: what the outline of one may be, which way its rows run while it is drawn, and the field a
// finished outline becomes.

#include "AreaTarget.h"
#include "FieldClearing.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace construction {
	class ConstructionWorld;
	class DrawnAreas;
} // namespace construction

namespace ecs {
	class NavigationSystem;
	class World;
} // namespace ecs

namespace fields {
	class FieldStore;
}

namespace world_sim {

	class FieldTarget final : public AreaTarget, public AreaRows {
	  public:
		/// All of them outlive this. With no `navigation` all ground is buildable.
		FieldTarget(
			const construction::ConstructionWorld& constructionWorld,
			ecs::World&							   ecsWorld,
			const ecs::NavigationSystem*		   navigation,
			fields::FieldStore&					   store,
			const construction::DrawnAreas&		   areas
		);

		// --- AreaTarget ---

		[[nodiscard]] AreaUse				   use() const override { return AreaUse::Field; }
		[[nodiscard]] world::Frame			   frameAt(const world::WorldPoint& first) const override;
		[[nodiscard]] construction::SnapShapes snapShapes(const world::Frame& frame, double reachMeters) const override;
		[[nodiscard]] std::uint64_t			   version() const override;
		[[nodiscard]] geometry::Ring		   fitted(const world::Frame& frame, geometry::Ring ring) const override;
		[[nodiscard]] construction::RectangleShape
		fittedRectangle(const world::Frame& frame, const construction::RectangleShape& drawn, bool turns) const override;
		[[nodiscard]] std::int64_t leastPointDistanceMm() const override;
		[[nodiscard]] float		   sideClearanceMeters() const override { return 0.0F; }
		[[nodiscard]] std::optional<std::size_t> paintPointLimit() const override;
		[[nodiscard]] construction::ValidationResult
		judgePoint(const world::Frame& frame, const geometry::Ring& placed, geometry::Vec2i64 candidate) const override;
		[[nodiscard]] std::string choiceRefusal() const override { return {}; }
		[[nodiscard]] std::string handPlacedRefusal(const geometry::Ring& ring) const override;
		[[nodiscard]] std::string shapeRefusal(const world::Frame& frame, const geometry::Ring& ring) const override;
		[[nodiscard]] std::string paintedRefusal(const world::Frame& frame, const geometry::Ring& ring) const override;
		[[nodiscard]] std::string groundRefusal(const world::PointRing& outline) const override;
		[[nodiscard]] AreaNotice  refusedNotice(const std::string& reason) const override;
		AreaCommit				  commit(const world::Frame& frame, const geometry::Ring& ring) override;
		[[nodiscard]] AreaModify* modify() override { return nullptr; }
		[[nodiscard]] AreaRows*	  rows() override { return this; }
		void					  describe(const world::Frame& frame, const DrawnShape& shape, DrawingStatus& status) const override;

		// --- AreaRows ---

		[[nodiscard]] std::int32_t directionOver(const geometry::Ring& ring) const override;
		void					   turn(const geometry::Ring& ring, int direction, bool freeform) override;
		void					   forgetTurn() override { turnedMillidegrees.reset(); }
		[[nodiscard]] double	   lineSpacingMeters() const override;

	  private:
		const construction::ConstructionWorld& constructionWorld;
		ecs::World&							   ecsWorld;
		const ecs::NavigationSystem*		   navigation;
		fields::FieldStore&					   store;
		const construction::DrawnAreas&		   areas;
		/// What the player has turned the rows of the shape in hand to; none while they follow its length.
		std::optional<std::int32_t> turnedMillidegrees;
		mutable KeptLook			lookedOver; // the shape in hand
	};

} // namespace world_sim
