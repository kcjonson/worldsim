// Tilling a strip of a field (docs/technical/ground-state-and-strips.md, The moving action).

#include "../AIDecisionSystem.h"
#include "../ActionSystem.h"
#include "../NavigationSystem.h"
#include "../StripSystem.h"
#include "../TimeSystem.h"

#include "../../EntityPosition.h"
#include "../../World.h"
#include "../../components/Action.h"
#include "../../components/AgentRadius.h"
#include "../../components/Location.h"
#include "../../components/Movement.h"
#include "../../components/PlayerControlled.h"
#include "../../components/Skills.h"

#include <fields/FieldConfig.h>
#include <fields/WorkedGround.h>
#include <polygon/Region.h>

#include <cedar/utils/Log.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <variant>
#include <vector>

namespace ecs {

	namespace {

		constexpr double kSecondsPerHour = 3600.0;
		/// He steps along after this much of the row.
		constexpr double kStandEveryMm = 100.0;
		/// Work this near an edge between two half metres, or its end, is there: what rounding leaves.
		constexpr double kRoundingMm = 0.01;
		constexpr double kAtStartMeters = 0.001;

		/// 1 at level 10, by the shape building has.
		double skillFactor(float level) {
			constexpr double kPerLevelBonus = 0.08;
			constexpr float	 kMiddlingLevel = 10.0F;
			constexpr float	 kMaxLevel = 20.0F;
			return (1.0 + kPerLevelBonus * std::clamp(level, 0.0F, kMaxLevel)) / (1.0 + kPerLevelBonus * kMiddlingLevel);
		}

		float radiusOf(const World& world, EntityID entity) {
			const auto* radius = world.getComponent<AgentRadius>(entity);
			return radius != nullptr ? radius->radiusMeters : AgentRadius{}.radiusMeters;
		}

		double walkingSpeed(const World& world, EntityID entity) {
			const auto* movement = world.getComponent<MovementTarget>(entity);
			return movement != nullptr ? movement->speed : MovementTarget{}.speed;
		}

		/// Where he stands to work `place`; nullopt when no spot is clear.
		std::optional<world::WorldPoint>
		standFor(const World& world, EntityID worker, const world::WorldPoint& at, const world::WorldPoint& place) {
			const auto* navigation = world.tryGetSystem<NavigationSystem>();
			if (navigation == nullptr || !navigation->hasMesh()) {
				return place;
			}
			return navigation->standPointsBeside(place, at, radiusOf(world, worker)).nearest();
		}

		/// Walks him straight toward `to`, as far as `meters`. The metres he went: none when something is in the way.
		double stepToward(World& world, EntityID worker, const world::WorldPoint& to, double meters) {
			const world::WorldPoint from = placeOf(world, worker);
			const double			apart = world::distanceMeters(from, to);
			if (apart <= 0.0) {
				return 0.0;
			}
			const world::WorldPoint next = apart <= meters ? to : from + world::offsetExact(from, to) * (meters / apart);
			const auto*				navigation = world.tryGetSystem<NavigationSystem>();
			if (navigation != nullptr && navigation->hasMesh() && !navigation->isStraightWayClear(from, next)) {
				return 0.0;
			}
			setPosition(world, worker, next);
			return std::min(apart, meters);
		}

		struct Disc {
			double x = 0.0; // in the rows' millimetres, as the radius is
			double y = 0.0;
			double radius = 0.0;

			[[nodiscard]] bool overlaps(const geometry::TreeBox& box) const {
				const double besideX = std::max({box.lowX - x, 0.0, x - box.highX});
				const double besideY = std::max({box.lowY - y, 0.0, y - box.highY});
				return besideX * besideX + besideY * besideY < radius * radius;
			}
		};

		/// The colonists the player controls, but for him.
		std::vector<Disc> controlledBut(World& world, EntityID worker, const fields::RowAxes& rows) {
			std::vector<Disc> controlled;
			for (const auto& [entity, control, location] : world.view<PlayerControlled, Location>()) {
				if (entity != worker && rows.frame.reaches(location.point)) {
					const geometry::Vec2i64 at = fields::inRows(rows, {location.point}).front();
					controlled.push_back(
						{.x = static_cast<double>(at.x), .y = static_cast<double>(at.y), .radius = radiusOf(world, entity) * 1000.0}
					);
				}
			}
			return controlled;
		}

	} // namespace

	ActionSystem::DoStart ActionSystem::buildTill(const ChainActor& actor, const ChainTarget& target, Action& started) {
		const auto* key = std::get_if<fields::StripKey>(&target.identity);
		auto*		strips = world->tryGetSystem<StripSystem>();
		if (key == nullptr || strips == nullptr) {
			LOG_WARNING(Engine, "[Chain] %s tills, and its target is no strip of a field", started.values->id.c_str());
			return DoStart::Refused;
		}
		const fields::Stretch* stretch =
			strips->beginStretch(actor.entity, *key, target.position) ? strips->stretchOf(actor.entity, *key) : nullptr;
		if (stretch == nullptr) {
			return DoStart::Ended;
		}
		const auto&	 row = std::get<TillRow>(started.values->effects[started.values->boundRow]);
		const auto*	 skills = world->getComponent<Skills>(actor.entity);
		const double squareMetersPerSecond =
			row.squareMetersPerHour / kSecondsPerHour * skillFactor(skills != nullptr ? skills->getLevel(row.skill) : 0.0F);
		const auto	 length = static_cast<double>(std::abs(stretch->to - stretch->from));
		const double squareMeters = geometry::regionAreaSquareMeters(stretch->ground);
		const auto	 middle = stretch->middleAhead();
		const auto	 place = fields::placeOf(stretch->rows, middle);
		started.rowTarget = WorkedStrip{
			.strip = *key,
			.millimetersPerSecond = squareMetersPerSecond * length / squareMeters,
			.ahead = world::offset(
				fields::placeOf(stretch->rows, {stretch->from, middle.y}), fields::placeOf(stretch->rows, {stretch->to, middle.y})
			),
			.stand = standFor(*world, actor.entity, actor.position, place).value_or(actor.position),
			.standMm = stretch->workedMm,
		};
		return DoStart::Started;
	}

	void ActionSystem::advanceTill(float gameSeconds, const Actor& actor, Action& action) {
		action.state = ActionState::InProgress;
		if (gameSeconds <= 0.0F) {
			return;
		}
		WorkedStrip&		   till = *action.workedStrip();
		auto&				   strips = world->getSystem<StripSystem>();
		const fields::Stretch* stretch = strips.stretchOf(actor.entity, till.strip);
		if (stretch == nullptr) {
			endChainOf(actor.entity, "its work on the strip is over");
			return;
		}
		const double reach = kActionReachMeters + radiusOf(*world, actor.entity);

		// He walks at the player's speed and not the clock's, as everywhere.
		const double metersPerSecond = walkingSpeed(*world, actor.entity) / kClockRate;
		double		 secondsLeft = gameSeconds;
		double		 metersLeft = secondsLeft * metersPerSecond;
		if (!till.isAtStart) {
			const double apart = world::distanceMeters(actor.position, till.stand);
			const double went = stepToward(*world, actor.entity, till.stand, metersLeft);
			const bool	 isThere = apart - went < kAtStartMeters;
			if (!isThere && apart < till.metersToStart) {
				till.metersToStart = apart;
				return;
			}
			if (!isThere && apart - went > reach) {
				// Pushed back on a clear way he may get there yet.
				if (AIDecisionSystem* decisions = decisionSystem(); went <= 0.0 && decisions != nullptr) {
					decisions->recordNoWayTo(actor.entity, fields::placeOf(stretch->rows, {stretch->reached(), stretch->middleAhead().y}));
				}
				endChainOf(actor.entity, "it can't get near enough to begin on the strip");
				return;
			}
			till.isAtStart = true;
			if (went > 0.0) {
				metersLeft -= went;
				secondsLeft -= went / metersPerSecond;
			}
		}

		const std::vector<Disc> controlled = controlledBut(*world, actor.entity, stretch->rows);
		const double			way = stretch->to < stretch->from ? -1.0 : 1.0;
		const auto				length = static_cast<double>(std::abs(stretch->to - stretch->from));
		const double			stripStart = strips.halfMetreBox(till.strip, 0).lowX;
		while (secondsLeft > 0.0 && action.state != ActionState::Complete) {
			if (world::distanceMeters(placeOf(*world, actor.entity), till.stand) > reach) {
				endChainOf(actor.entity, "it is too far from its work on the strip");
				return;
			}
			const double place = static_cast<double>(stretch->from) + way * stretch->workedMm;
			const auto	 halfMetre =
				static_cast<std::int32_t>(std::floor((place + way * kRoundingMm - stripStart) / static_cast<double>(fields::kHalfMetreMm)));
			const geometry::TreeBox box = strips.halfMetreBox(till.strip, halfMetre);
			if (std::ranges::any_of(controlled, [&box](const Disc& disc) { return disc.overlaps(box); })) {
				break;
			}
			if (halfMetre != till.halfMetre) {
				if (!strips.enterHalfMetre(*stretch, halfMetre)) {
					endChainOf(actor.entity, "something lies on the ground it was to till");
					return;
				}
				till.halfMetre = halfMetre;
			}
			const double toEdge = std::min(std::abs((way < 0.0 ? box.lowX : box.highX) - place), length - stretch->workedMm);
			const double inTime = secondsLeft * till.millimetersPerSecond;
			if (!strips.moveOn(actor.entity, till.strip, std::min(toEdge, inTime))) {
				endChainOf(actor.entity, "its work on the strip is over");
				return;
			}
			secondsLeft = inTime > toEdge ? secondsLeft - toEdge / till.millimetersPerSecond : 0.0;
			if (length - stretch->workedMm < kRoundingMm) {
				action.state = ActionState::Complete;
			}
			// Within the loop, so that a long tick takes him the way many short ones do.
			if (stretch->workedMm - till.standMm >= kStandEveryMm) {
				const world::WorldPoint at = placeOf(*world, actor.entity);
				till.stand =
					standFor(*world, actor.entity, at, fields::placeOf(stretch->rows, stretch->middleAhead())).value_or(till.stand);
				till.standMm = stretch->workedMm;
			}
			metersLeft -= stepToward(*world, actor.entity, till.stand, metersLeft);
		}
	}

} // namespace ecs
