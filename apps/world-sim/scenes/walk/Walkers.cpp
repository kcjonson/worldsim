#include "Walkers.h"

#include <assets/AssetRegistry.h>
#include <assets/DetailLevels.h>
#include <cedar/utils/Log.h>
#include <ecs/components/Body.h>
#include <ecs/figure/BodyRoll.h>
#include <ecs/figure/WornRoll.h>
#include <globe/PathQuery.h>
#include <world/chunk/HoldKind.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <numbers>
#include <random>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace world_sim::walk {

	using geometry::globe::Frame;
	using geometry::globe::groundDistanceMeters;
	using geometry::globe::PatchableMesh;
	using geometry::globe::Place;
	using geometry::globe::Segment;

	namespace {

		constexpr std::int64_t kRadiusMillimeters = 300; // a colonist's
		constexpr double	   kThereMeters = 0.002;
		constexpr double	   kTurnSpeed = 3.0 * std::numbers::pi; // radians a second, as the game's figures
		constexpr double	   kFullTurn = 2.0 * std::numbers::pi;

		constexpr std::string_view kWalkClip = "walk";

		double metersFromPole(const geometry::globe::Planet& planet, const Place& place) {
			const auto radius = planet.radiusMillimeters();
			return groundDistanceMeters(planet, place, {0, 0, place.z < 0 ? -radius : radius});
		}

		double longitudeOf(const Place& place) {
			return std::atan2(static_cast<double>(place.y), static_cast<double>(place.x));
		}

		// Whether walls that are known keep a place from all ground yet to come.
		bool isShutIn(const PatchableMesh& mesh, std::int32_t goal) {
			std::vector<std::int32_t>		 pending{goal};
			std::unordered_set<std::int32_t> reached{goal};
			while (!pending.empty()) {
				const auto& at = mesh.triangles()[static_cast<std::size_t>(pending.back())];
				pending.pop_back();
				for (const std::int32_t next : at.neighbor) {
					if (next < 0) {
						return false;
					}
					if (geometry::nav::truthTraversable(mesh.triangles()[static_cast<std::size_t>(next)]) && reached.insert(next).second) {
						pending.push_back(next);
					}
				}
			}
			return true;
		}

		glm::dvec3 upAt(const Place& place) {
			return glm::normalize(glm::dvec3(geometry::globe::directionOf(place)));
		}

	} // namespace

	Walkers::Walkers(WalkGround& ground, const std::vector<Thing>& things)
		: ground(ground),
		  things(things),
		  planet(ground.planet().planet()),
		  feed(
			  {.loader = ground.keeper().loader(),
			   .obstaclesNear =
				   [this](const Place& middle, double meters, std::vector<nav::globe::ObstacleKey>& out) {
					   for (const Thing& thing : this->things) {
						   if (groundDistanceMeters(planet, middle, thing.place) <= meters) {
							   out.push_back(thing.obstacle.key);
						   }
					   }
				   },
			   .outlineOf =
				   [this](const nav::globe::ObstacleKey& key) {
					   return std::ranges::find(this->things, key, [](const Thing& thing) { return thing.obstacle.key; })->obstacle.outline;
				   },
			   .isPlaced = [](world::globe::ChunkName) { return true; },
			   .obstacleReachMeters = kThingReachMeters}
		  ),
		  mesh(planet),
		  human(assets::AssetRegistry::Get().getDefinition("Human")) {}

	Walkers::~Walkers() {
		if (patch.valid()) {
			patch.wait();
		}
		for (const Walker& walker : walkers) {
			ground.keeper().release(walker.hold);
		}
	}

	void Walkers::setHouse(const House& house) {
		constexpr nav::globe::NavFeed::StructureId kHouse = 1;
		feed.putStructure(kHouse, house.outlines(planet));
	}

	void Walkers::add(const std::string& name, const Place& place) {
		Walker walker{.name = name, .id = ++ids, .at = {.place = place}, .start = place};
		walker.heading = walker.facing = Frame(planet, place).south();
		if (human != nullptr && human->figure != nullptr) {
			std::mt19937		 roll(static_cast<std::uint32_t>(walkers.size()) + 7U);
			ecs::Body			 body = ecs::rollBody(*human->figure, roll);
			const ecs::WornLooks worn = ecs::rollWorn(*human->figure, assets::AssetRegistry::Get(), roll);
			ecs::rollHair(*human->figure, body, roll);
			walker.look = worldview::personLook(*human, &body, &worn);
			walker.legLength = walker.look.body.boneLengths[assets::SkeletonDef::limbBone(0, 0)] +
							   walker.look.body.boneLengths[assets::SkeletonDef::limbBone(0, 1)];
		}
		holdGround(walker, true);
		walkers.push_back(std::move(walker));
	}

	void Walkers::bring(std::size_t who, const Place& place) {
		Walker& walker = walkers.at(who);
		feed.remove(walker.id);
		walker.id = ++ids;
		walker.at = {.place = place};
		walker.heading = walker.facing = Frame(planet, place).south();
		send(who, place);
		walker.goals.clear();
		holdGround(walker, false);
	}

	void Walkers::send(std::size_t who, const Place& goal) {
		Walker& walker = walkers.at(who);
		walker.goals = {goal};
		walker.route.clear();
		walker.corner = 0;
		walker.isGoalOnRoute = false;
		walker.plannedOn = 0;
		walker.start = walker.at.place;
		walker.walkedMeters = 0.0;
		walker.walkedSeconds = 0.0;
		walker.waitedSeconds = 0.0;
		walker.nearestPoleMeters = walker.furthestPoleMeters = metersFromPole(planet, walker.at.place);
		walker.lapMeters.reset();
		walker.stopped.clear();
		if (!isDry(ground.planet(), goal, 0.0)) {
			walker.goals.clear();
			walker.stopped = "that is in the water";
		}
	}

	void Walkers::sendRoundPole(std::size_t who) {
		constexpr double kLegMeters = 20.0;
		constexpr int	 kFewestLegs = 90;
		Walker&			 walker = walkers.at(who);
		send(who, walker.at.place);
		if (!walker.stopped.empty()) {
			return;
		}
		const glm::dvec3 up = upAt(walker.start);
		const double	 ring = std::hypot(up.x, up.y);
		const double	 lap = kFullTurn * ring * static_cast<double>(planet.radiusMillimeters()) / 1000.0;
		const int		 legs = std::max(kFewestLegs, static_cast<int>(lap / kLegMeters));
		walker.goals.clear();
		for (int leg = 1; leg < legs; ++leg) {
			const double longitude = longitudeOf(walker.start) + kFullTurn * leg / legs;
			walker.goals.push_back(
				geometry::globe::placeToward(planet, glm::dvec3{ring * std::cos(longitude), ring * std::sin(longitude), up.z})
			);
		}
		walker.goals.push_back(walker.start);
		walker.lapMeters = lap;
	}

	void Walkers::holdGround(Walker& walker, bool isNew) {
		const auto				range = static_cast<float>(feed.holdMeters(kSight));
		world::globe::GroundAsk ask{
			.kind = world::HoldKind::Mover,
			.outline = {walker.at.place},
			.takeMeters = world::moverNearRange(range),
			.keepMeters = world::moverFarRange(range),
		};
		if (isNew) {
			walker.hold = ground.keeper().hold(std::move(ask));
		} else {
			ground.keeper().move(walker.hold, std::move(ask));
		}
		feed.move(walker.id, walker.at.place, kSight);
	}

	void Walkers::walk(double seconds) {
		if (patch.valid() && patch.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
			meshNow();
		}
		for (Walker& walker : walkers) {
			walker.isWalking = false;
			if (seconds > 0.0 && !walker.goals.empty()) {
				if (!patch.valid() && wantsPlan(walker)) {
					plan(walker);
				}
				step(walker, seconds * kSpeed);
			}
			turn(walker, seconds);
			holdGround(walker, false);
		}
	}

	void Walkers::step(Walker& walker, double meters) {
		double left = meters;
		while (left > 0.0) {
			if (walker.corner >= walker.route.size()) {
				if (walker.isGoalOnRoute) {
					walker.isGoalOnRoute = false;
					walker.goals.pop_front();
				}
				if (walker.goals.empty()) {
					return;
				}
				walker.route.clear();
				plan(walker);
				if (walker.corner >= walker.route.size()) {
					break;
				}
			}
			const Place	 from = walker.at.place;
			const double toCorner = groundDistanceMeters(planet, from, walker.route[walker.corner]);
			if (toCorner < kThereMeters) {
				++walker.corner;
				continue;
			}
			const double	 stride = std::min(left, toCorner);
			const Frame		 here(planet, from);
			const glm::dvec2 way = geometry::globe::groundDirection(here, walker.route[walker.corner]);
			auto			 next = geometry::globe::moved(planet, walker.at, way * stride);
			const double	 share = feed.shareOfStep(walker.id, from, next.place);
			if (share < 1.0) {
				next = geometry::globe::moved(planet, walker.at, way * (stride * share));
			}
			walker.heading = here.east() * way.x + here.south() * way.y;
			walker.at = next;
			walker.isWalking = true;
			const double walked = groundDistanceMeters(planet, from, next.place);
			walker.walkedMeters += walked;
			walker.walkedSeconds += stride * share / kSpeed;
			if (human != nullptr && human->figure != nullptr) {
				if (const assets::ClipDef* clip = human->figure->clip(kWalkClip); clip != nullptr && clip->stride > 0.0F) {
					walker.phase += static_cast<float>(walked) / (clip->stride * walker.legLength);
					walker.phase -= std::floor(walker.phase);
				}
			}
			const double fromPole = metersFromPole(planet, next.place);
			walker.nearestPoleMeters = std::min(walker.nearestPoleMeters, fromPole);
			walker.furthestPoleMeters = std::max(walker.furthestPoleMeters, fromPole);
			left -= stride * share;
			if (share < 1.0) {
				break;
			}
		}
		if (!walker.goals.empty()) {
			walker.waitedSeconds += std::max(left, 0.0) / kSpeed;
		}
	}

	const PatchableMesh& Walkers::meshNow() {
		if (patch.valid()) {
			feed.landed(patch.get());
			triangles = mesh.liveTriangleCount();
		}
		return mesh;
	}

	void Walkers::growMesh() {
		if (patch.valid()) {
			return;
		}
		geometry::globe::PatchEdits edits = feed.gather(mesh);
		if (edits.isEmpty()) {
			feed.landed({});
			return;
		}
		patch = std::async(std::launch::async, [this, edits = std::move(edits)] {
			geometry::globe::PatchReport report = mesh.applyPatch(edits);
			mesh.refreshWidths();
			return report;
		});
	}

	// Ground that came in may show a shorter way, or the first way on, and what stands on it may close the one he is on. A
	// straight way can't be bettered.
	bool Walkers::wantsPlan(const Walker& walker) const {
		constexpr double kStraightMeters = 0.01;
		if (walker.plannedOn == mesh.epoch()) {
			return false;
		}
		if (!walker.isGoalOnRoute) {
			return true;
		}
		std::vector<Place> rest{walker.at.place};
		rest.insert(rest.end(), walker.route.begin() + static_cast<std::ptrdiff_t>(walker.corner), walker.route.end());
		if (!feed.staysOpen(rest, kRadiusMillimeters / 1000.0)) {
			return true;
		}
		double		 meters = 0.0;
		const Place* from = &walker.at.place;
		for (std::size_t i = walker.corner; i < walker.route.size(); ++i) {
			meters += groundDistanceMeters(planet, *from, walker.route[i]);
			from = &walker.route[i];
		}
		return meters > groundDistanceMeters(planet, walker.at.place, walker.goals.front()) + kStraightMeters;
	}

	void Walkers::plan(Walker& walker) {
		const PatchableMesh& now = meshNow();
		walker.plannedOn = now.epoch();
		const Place& goal = walker.goals.front();
		if (geometry::globe::standingTriangle(now.view(), walker.at.place) < 0) {
			return; // his first ground isn't in yet
		}
		auto whole = geometry::globe::pathThrough(now.view(), walker.at.place, goal, kRadiusMillimeters);
		if (whole.reachable) {
			walker.route = std::move(whole.points);
			walker.corner = 1;
			walker.isGoalOnRoute = true;
			return;
		}
		walker.isGoalOnRoute = false;
		const bool isOnMesh = now.locate(goal) >= 0;
		if (isOnMesh && geometry::globe::standingTriangle(now.view(), goal) < 0) {
			walker.goals.clear();
			walker.route.clear();
			walker.stopped = "nobody can stand there";
			return;
		}
		const bool isCutOff = isOnMesh && (isShutIn(now, now.locate(goal)) || isShutIn(now, now.locate(walker.at.place)));
		if (isCutOff || (!planTowards(walker, goal) && !feed.isComing(walker.at.place))) {
			walker.goals.clear();
			walker.route.clear();
			walker.stopped = "there is no way there";
		}
	}

	// To the edge of the ground he knows, where what he would walk to it and the straight line on from it are the least.
	bool Walkers::planTowards(Walker& walker, const Place& goal) {
		constexpr double kInsideMeters = 1.0; // of the edge
		constexpr double kNearMeters = 60.0;
		constexpr double kGoodEnoughMeters = 0.05;
		constexpr int	 kThirds = 24;
		struct Way {
			double least = 0.0; // however clear it is
			double beyond = 0.0;
			Place  edge{0, 0, 0};
		};
		const Place&					from = walker.at.place;
		const Frame						here(planet, from);
		const geometry::globe::SpaceBox near =
			geometry::globe::boxAt(planet, geometry::globe::directionOf(from)).grown(std::llround(kNearMeters * 1000.0));
		const geometry::globe::SpaceBox everywhere =
			geometry::globe::boxAt(planet, geometry::globe::directionOf(from)).grown(2 * planet.radiusMillimeters());
		const double straight = groundDistanceMeters(planet, from, goal);
		double		 best = std::numeric_limits<double>::infinity();

		for (const auto& box : {near, everywhere}) {
			std::vector<Way> ways;
			for (const Segment& edge : mesh.meshEdgesNear(box)) {
				const Frame		 there(planet, edge.start);
				const glm::dvec2 along = there.toMeters(edge.end);
				// Ground is on its left seen from above, and y runs south.
				const glm::dvec2 inside = glm::dvec2(along.y, -along.x) * (kInsideMeters / glm::length(along));
				const auto		 at = [&](double share) {
					  return there.toPlace(along * share + inside);
				};
				const auto least = [&](double share) {
					const Place place = at(share);
					return groundDistanceMeters(planet, from, place) + groundDistanceMeters(planet, place, goal);
				};
				double low = 0.0;
				double high = 1.0;
				for (int i = 0; i < kThirds; ++i) {
					const double third = (high - low) / 3.0;
					if (least(low + third) < least(high - third)) {
						high -= third;
					} else {
						low += third;
					}
				}
				const double share = 0.5 * (low + high);
				const Place	 spot = at(share);
				ways.push_back({.least = least(share), .beyond = groundDistanceMeters(planet, spot, goal), .edge = spot});
			}
			std::ranges::sort(ways, {}, &Way::least);
			for (const Way& way : ways) {
				if (way.least >= best) {
					break;
				}
				if (geometry::globe::standingTriangle(mesh.view(), way.edge) < 0) {
					continue;
				}
				auto path = geometry::globe::pathThrough(
					mesh.view(), from, way.edge, kRadiusMillimeters, {}, {.maxCost = (best - way.beyond) * 1000.0}
				);
				if (path.reachable && path.cost / 1000.0 + way.beyond < best) {
					best = path.cost / 1000.0 + way.beyond;
					walker.route = std::move(path.points);
					walker.corner = 1;
				}
			}
			if (best <= straight + kGoodEnoughMeters) {
				break;
			}
		}
		return std::isfinite(best);
	}

	void Walkers::turn(Walker& walker, double seconds) {
		const Frame here(planet, walker.at.place);
		const auto	angleOf = [&](const glm::dvec3& way) {
			 return std::atan2(glm::dot(way, here.south()), glm::dot(way, here.east()));
		};
		const double from = angleOf(walker.facing);
		const double left = std::remainder(angleOf(walker.heading) - from, kFullTurn);
		const double turned = from + std::clamp(left, -kTurnSpeed * seconds, kTurnSpeed * seconds);
		walker.facing = here.east() * std::cos(turned) + here.south() * std::sin(turned);
	}

	const assets::FigureMesh& Walkers::meshOf(const Walker& walker, std::size_t who, float turnRadians, float pixelsPerMeter) {
		constexpr std::size_t	 kMostKept = 1024;
		const assets::FigureDef& figure = *human->figure;
		const std::uint8_t		 level = assets::detailLevelFor(figure.detailLevels, pixelsPerMeter);
		const float				 density = figure.detailLevels[level];
		const assets::ClipDef*	 clip = figure.clip(walker.isWalking ? kWalkClip : assets::kStandClip);
		const float				 share = turnRadians / static_cast<float>(kFullTurn);
		worldview::FigureKey	 key;
		key.figure = &figure;
		key.person = static_cast<std::uint32_t>(who) + 1;
		key.clip = clip;
		key.phaseStep = walker.isWalking ? worldview::figureStep(walker.phase, worldview::figurePhaseSteps(density)) : 0;
		key.turnStep = worldview::figureStep(share - std::floor(share), worldview::figureTurnSteps(density));
		key.level = level;
		if (const auto found = figures.find(key); found != figures.end()) {
			return found->second;
		}
		if (figures.size() >= kMostKept) {
			figures.clear();
		}
		assets::FigureMesh built = worldview::buildFigureMesh(worldview::figureBuild(key), walker.look);
		if (!built.error.empty()) {
			LOG_ERROR(Renderer, "Walk: %s can't be drawn: %s", walker.name.c_str(), built.error.c_str());
		}
		return figures.emplace(key, std::move(built)).first->second;
	}

	void Walkers::draw(const worldview::globe::GroundCamera& camera, std::size_t who) {
		constexpr double kAheadMeters = 0.1;
		if (human == nullptr || human->figure == nullptr) {
			return;
		}
		const Walker&	 walker = walkers.at(who);
		const Place&	 place = walker.at.place;
		const glm::dvec3 ahead = upAt(place) + walker.facing * (kAheadMeters * 1000.0 / static_cast<double>(planet.radiusMillimeters()));
		const glm::dvec2 at = onScreen(camera, place);
		const glm::dvec2 way = camera.metersTo(ahead) - camera.metersTo(upAt(place));
		// A figure at no turn looks down the screen.
		const double turn = std::atan2(way.y, way.x) - std::numbers::pi / 2.0;
		const auto	 pixelsPerMeter = camera.pixelsPerMeter();
		drawMesh(meshOf(walker, who, static_cast<float>(turn), static_cast<float>(pixelsPerMeter)).mesh, at, pixelsPerMeter);
	}

	double Walkers::trueMeters(const Walker& walker) const {
		if (!walker.lapMeters) {
			return groundDistanceMeters(planet, walker.start, walker.at.place);
		}
		const double turned = (longitudeOf(walker.at.place) - longitudeOf(walker.start)) / kFullTurn;
		return *walker.lapMeters * (walker.goals.empty() ? 1.0 : turned - std::floor(turned));
	}

} // namespace world_sim::walk
