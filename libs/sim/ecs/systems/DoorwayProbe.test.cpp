#include "CollisionSystem.h"
#include "MovementSystem.h"
#include "PhysicsSystem.h"
#include "TimeSystem.h"
#include "WallCollisionSystem.h"
#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/Location.h"
#include "../components/Movement.h"
#include "../components/NavPath.h"
#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>
#include <ecs/EntityPosition.h>
#include <ecs/RouteMeters.test.h>
#include <ecs/TestPlanetClock.test.h>
#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <cstdio>
#include <algorithm>
using namespace ecs;
using ecs::test::kLanding;
using construction::FoundationState;
namespace {
struct Walker { glm::vec2 from; std::vector<glm::vec2> to; float speed = 2.0F; };
bool quiet = false; int lastGaveUp = 0; float lastContactJamb = 0, lastJamb = 0, lastBack = 0; double lastSeconds = 0; std::vector<int> extraWallsY;
void wall(construction::ConstructionWorld& cw, geometry::Vec2i64 a, geometry::Vec2i64 b, const char* preset, bool door) {
	auto r = cw.commitSegment(construction::test::landingFrame(), a, b, "Wood", preset, construction::kInvalidFoundation, cw.version());
	ASSERT_TRUE(r.ok());
	for (auto id : r.createdSegments) cw.setSegmentState(id, FoundationState::Built);
	if (door) { auto o = cw.addOpening(r.id, 0.5F, "Door", "Wood", "Regular"); ASSERT_TRUE(cw.setOpeningState(o, FoundationState::Built)); }
}
void run(const char* name, const std::vector<Walker>& walkers, GameSpeed speed, float dt, const char* preset, int corridorMm, bool trace = false) {
	construction::ConstructionWorld cw;
	wall(cw, {0, 0}, {4000, 0}, preset, true);
	if (corridorMm > 0) {
		const std::int64_t half = corridorMm / 2;
		wall(cw, {2000 - half, 300}, {2000 - half, 5000}, preset, false);
		wall(cw, {2000 + half, 300}, {2000 + half, 5000}, preset, false);
	}
	for (int y : extraWallsY) wall(cw, {0, y}, {4000, y}, preset, false);
	const float h = static_cast<float>(assets::ConstructionRegistry::Get().getThicknessPreset("Wood", preset)->halfThicknessMm) / 1000.0F;
	World world;
	world.registerSystem<TimeSystem>(testPlanetClock()).setSpeed(speed);
	world.registerSystem<MovementSystem>();
	world.registerSystem<PhysicsSystem>();
	world.registerSystem<CollisionSystem>();
	world.registerSystem<WallCollisionSystem>().setConstructionWorld(&cw);
	std::vector<EntityID> ids; std::vector<int> arrived(walkers.size(), -1), gaveUp(walkers.size(), -1); std::vector<float> jamb(walkers.size(), 0.0F), back(walkers.size(), 0.0F);
	for (const Walker& w : walkers) {
		auto e = world.createEntity();
		setPosition(world, e, kLanding + w.from);
		world.addComponent<AgentRadius>(e, AgentRadius{0.3F, 1.0F});
		world.addComponent<Velocity>(e, Velocity{});
		if (!w.to.empty()) {
			world.addComponent<MovementTarget>(e, MovementTarget{kLanding + w.to.back(), w.speed, true});
			NavPath p; p.waypoints = test::pointsFromLanding(w.to); p.valid = true;
			world.addComponent<NavPath>(e, p);
		}
		ids.push_back(e);
	}
	float contact = 0;
	std::vector<float> most(walkers.size(), -100.0F);
	for (int f = 1; f < 3000; ++f) {
		world.update(dt);
		bool any = false; bool touching = ids.size() > 1 && metersApart(placeOf(world, ids[0]), placeOf(world, ids[1])) < 0.62F;
		for (std::size_t i = 0; i < ids.size(); ++i) {
			const glm::vec2 at = world::offset(kLanding, placeOf(world, ids[i]));
			// penetration into the solid wall either side of the gap
			for (float side : {-1.0F, 1.0F}) {
				const float across = std::max(0.0F, 0.45F - side * (at.x - 2.0F));
				const float through = std::max(0.0F, std::abs(at.y) - h);
				jamb[i] = std::max(jamb[i], 0.3F - std::sqrt(across * across + through * through));
			}
			if (touching) for (float side : {-1.0F, 1.0F}) { const float across = std::max(0.0F, 0.45F - side * (at.x - 2.0F)); const float through = std::max(0.0F, std::abs(at.y) - h); contact = std::max(contact, 0.3F - std::sqrt(across * across + through * through)); }
			if (walkers[i].to.empty()) continue;
			const float sign = walkers[i].to.back().y > walkers[i].from.y ? 1.0F : -1.0F;
			most[i] = std::max(most[i], sign * at.y); back[i] = std::max(back[i], most[i] - sign * at.y);
			const bool active = world.getComponent<MovementTarget>(ids[i])->active;
			any = any || active;
			if (!active && arrived[i] < 0 && gaveUp[i] < 0) (glm::distance(at, walkers[i].to.back()) < 0.25F ? arrived : gaveUp)[i] = f;
			if (trace && f % 6 == 0) std::printf("   f%d #%zu (%.3f %.3f)\n", f, i, at.x, at.y);
		}
		if (!any) break;
	}
	lastGaveUp = 0; lastJamb = 0; lastBack = 0; lastSeconds = 0; lastContactJamb = contact; for (std::size_t i = 0; i < ids.size(); ++i) { if (walkers[i].to.empty()) continue; if (arrived[i] < 0) ++lastGaveUp; lastJamb = std::max(lastJamb, jamb[i]); lastBack = std::max(lastBack, back[i]); lastSeconds = std::max(lastSeconds, double(std::max(arrived[i], gaveUp[i]) * dt)); }
	if (quiet) return;
	std::printf("%-26s %-8s sp%d dt%.4f corr%4d:", name, preset, (int)speed, dt, corridorMm);
	for (std::size_t i = 0; i < ids.size(); ++i) {
		const glm::vec2 at = world::offset(kLanding, placeOf(world, ids[i]));
		std::printf(" [%s %.2fs jamb%.3f back%.2f end(%.2f,%.2f)]", arrived[i] > 0 ? "ok" : gaveUp[i] > 0 ? "GAVEUP" : "-", std::max(arrived[i], gaveUp[i]) * dt, jamb[i], back[i], at.x, at.y);
	}
	std::printf("\n");
}
} // namespace
TEST(DoorwayProbe, All) {
	auto& reg = assets::ConstructionRegistry::Get(); reg.clear();
	ASSERT_TRUE(reg.load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	const float f60 = 1.0F / 60.0F;
	for (const char* preset : {"Standard", "Heavy"}) {
		for (auto sp : {GameSpeed::Normal, GameSpeed::Fast, GameSpeed::VeryFast}) {
			for (float dt : {f60, 1.0F / 144.0F, 1.0F / 30.0F}) {
				run("dead centre", {{{2, 3}, {{2, -3}}}, {{2, -3}, {{2, 3}}}}, sp, dt, preset, 0);
				run("same, far goals", {{{2, 3}, {{2, -9}}}, {{2, -3}, {{2, 9}}}}, sp, dt, preset, 0);
				run("ids swapped", {{{2, -3}, {{2, 3}}}, {{2, 3}, {{2, -3}}}}, sp, dt, preset, 0);
				run("late second", {{{2, 2.6F}, {{2, -3}}}, {{2, -3}, {{2, 3}}}}, sp, dt, preset, 0);
				run("late first", {{{2, 3}, {{2, -3}}}, {{2, -2.6F}, {{2, 3}}}}, sp, dt, preset, 0);
				run("waypoint in door", {{{2, 3}, {{2, 0}, {2, -3}}}, {{2, -3}, {{2, 0}, {2, 3}}}}, sp, dt, preset, 0);
			}
		}
	}
	const auto n = GameSpeed::Normal;
	for (float off : {0.001F, 0.002F, 0.005F, 0.01F, 0.03F, 0.1F}) run(("offset " + std::to_string(off)).c_str(), {{{2 + off, 3}, {{2 + off, -3}}}, {{2, -3}, {{2, 3}}}}, n, f60, "Standard", 0);
	for (auto sp : {n, GameSpeed::Fast, GameSpeed::VeryFast}) {
		run("at an angle", {{{1, 2}, {{3, -2}}}, {{1, -2}, {{3, 2}}}}, sp, f60, "Standard", 0);
		run("opposite diagonals", {{{1, 2}, {{3, -2}}}, {{3, -2}, {{1, 2}}}}, sp, f60, "Standard", 0);
		run("three, two behind", {{{2, 3}, {{2, -4}}}, {{2, -3}, {{2, 3}}}, {{2, -3.7F}, {{2, 4}}}}, sp, f60, "Standard", 0);
		run("three, yielder leads", {{{2, -3}, {{2, 3}}}, {{2, -3.7F}, {{2, 4}}}, {{2, 3}, {{2, -4}}}}, sp, f60, "Standard", 0);
		run("three, mixed", {{{2, -3}, {{2, 3}}}, {{2, 3}, {{2, -4}}}, {{2, -3.7F}, {{2, 4}}}}, sp, f60, "Standard", 0);
		run("stander in door", {{{2, 0}, {}}, {{2, -3}, {{2, 3}}}}, sp, f60, "Standard", 0);
		run("stander in door, id last", {{{2, -3}, {{2, 3}}}, {{2, 0}, {}}}, sp, f60, "Standard", 0);
		for (int c : {900, 1000, 1100, 1200, 1300, 1500}) {
			run("corridor", {{{2, 4.5F}, {{2, -3}}}, {{2, -3}, {{2, 4.5F}}}}, sp, f60, "Standard", c);
			run("corridor, swapped", {{{2, -3}, {{2, 4.5F}}}, {{2, 4.5F}, {{2, -3}}}}, sp, f60, "Standard", c);
		}
	}
	for (float s : {1.0F, 1.4F, 1.9F}) run("one slower", {{{2, 3}, {{2, -3}}}, {{2, -3}, {{2, 3}}, s}}, n, f60, "Standard", 0);
	reg.clear();
}
TEST(DoorwayProbe, Sweep) {
	auto& reg = assets::ConstructionRegistry::Get(); reg.clear();
	ASSERT_TRUE(reg.load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	quiet = true;
	for (const char* what : {"straight", "diagonal", "corridor1000", "roomy", "stander behind", "door off middle"}) for (auto sp : {GameSpeed::Normal, GameSpeed::Fast, GameSpeed::VeryFast}) for (float dt : {1.0F / 60.0F, 1.0F / 144.0F}) {
		int runs = 0, bad = 0; float contact = 0, jamb = 0, back = 0; double secs = 0; std::string which;
		for (int mm = -150; mm <= 150; mm += (std::abs(mm) < 20 ? 2 : 10)) for (bool swap : {false, true}) {
			const float o = mm / 1000.0F; const std::string w = what; extraWallsY.clear(); int corr = 0;
			Walker one{{2 + o, 3}, {{2 + o, -3}}}, two{{2, -3}, {{2, 3}}};
			if (w == "diagonal") { one = {{1 + o, 2}, {{3 + o, -2}}}; two = {{3, -2}, {{1, 2}}}; }
			if (w == "corridor1000") { corr = 1000; one = {{2 + o, 4.5F}, {{2 + o, -3}}}; two = {{2, -3}, {{2, 4.5F}}}; }
			if (w == "roomy") { extraWallsY = {-1100, 1100}; one = {{2 + o, 0.7F}, {{2 + o, -0.7F}}}; two = {{2, -0.7F}, {{2, 0.7F}}}; }
			if (w == "door off middle") { one = {{2 + o, 3}, {{2, 0.35F}, {2 + o, -3}}}; two = {{2, -3}, {{2, -0.35F}, {2, 3}}}; }
			std::vector<Walker> walkers = swap ? std::vector<Walker>{two, one} : std::vector<Walker>{one, two};
			if (w == "stander behind") { walkers.push_back({{2, -1.2F}, {}}); walkers.push_back({{2, 1.2F}, {}}); }
			run(what, walkers, sp, dt, "Standard", corr);
			++runs; if (lastGaveUp > 0) { ++bad; if (which.size() < 60) which += " " + std::to_string(mm) + (swap ? "s" : ""); }
			contact = std::max(contact, lastContactJamb); jamb = std::max(jamb, lastJamb); back = std::max(back, lastBack); secs = std::max(secs, lastSeconds);
		}
		std::printf("SWEEP %-16s sp%d dt%.4f bad %d/%d contactjamb %.3f jamb %.3f back %.2f secs %.2f |%s\n", what, (int)sp, dt, bad, runs, contact, jamb, back, secs, which.c_str());
	}
	quiet = false; extraWallsY.clear(); reg.clear();
}
