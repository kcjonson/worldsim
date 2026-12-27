#include "Play.h"

#include "Walls.h"

#include <nav/globe/NavOutlines.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <deque>
#include <map>
#include <numbers>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace prototype {

	using geometry::globe::Place;

	namespace {

		constexpr double kGoalMeters = 40.0; // from a centre, well inside its ground

		struct Walker {
			glm::dvec2 home{0.0};
			glm::dvec2 at{0.0};
			glm::dvec2 goal{0.0};
			std::vector<glm::dvec2> asksAt; // of all his ground so far
			Tick	   restsUntil = 0;
			glm::dvec2 askedAt{0.0};
			std::uint32_t asked = 0;
			std::set<std::int32_t> held; // chunks
		};

		class Maker {
		  public:
			Maker(CountryMap& map, const Scenario& scenario, std::uint64_t seed)
				: map(map),
				  random(seed * 1'000'003U + 17U) {
				play.scenario = scenario;
				play.seed = seed;
				play.planet = map.country().planet;
			}

			Play make() {
				const Scenario& scenario = play.scenario;
				play.world.resize(scenario.ticks);
				play.walkers.resize(static_cast<std::size_t>(scenario.colonists));
				layOldPaths();
				layCrossing();
				settleColonists();
				for (int animal = 0; animal < scenario.animals; ++animal) {
					nextAnimalAsk.push_back(static_cast<Tick>(between(0.0, 400.0)));
				}
				for (now = 0; now < scenario.ticks; ++now) {
					wave();
					churn();
					build();
					moveWalls();
					for (std::size_t mover = 0; mover < walkers.size(); ++mover) {
						walk(mover);
					}
					animalsAsk();
					const Walker& watched = walkers[pick(walkers.size())];
					framesDue += kFramesPerSecond * kTickSeconds / scenario.speed;
					for (; framesDue >= 1.0; framesDue -= 1.0) {
						play.queries.push_back(
							{map.frame().toPlace(watched.at + glm::dvec2(between(-20.0, 20.0), between(-20.0, 20.0))), now + between(0.0, 1.0)}
						);
					}
				}
				std::ranges::sort(play.queries, {}, &Query::at);
				return std::move(play);
			}

		  private:
			double		between(double low, double high) { return low + (high - low) * static_cast<double>(random() >> 11U) * 0x1.0p-53; }
			std::size_t pick(std::size_t count) { return static_cast<std::size_t>(random() % count); }
			glm::dvec2	inDisc(double meters) {
				 const double angle = between(0.0, 2.0 * std::numbers::pi);
				 return glm::dvec2(std::cos(angle), std::sin(angle)) * (meters * std::sqrt(between(0.0, 1.0)));
			}

			static constexpr double kClearMeters = 0.5; // more than a mover's own, so a millimetre changes no answer

			std::optional<glm::dvec2> clearNear(const glm::dvec2& at, double within) {
				for (int tries = 0; tries < 40; ++tries) {
					const glm::dvec2 spot = at + inDisc(tries == 0 ? 0.0 : within);
					if (glm::length(spot) < map.country().walkMeters && map.isClear(spot, kClearMeters)) {
						return spot;
					}
				}
				return std::nullopt;
			}

			bool isDryBetween(const glm::dvec2& from, const glm::dvec2& to) const {
				const int steps = std::max(1, static_cast<int>(glm::length(to - from) / 3.0));
				for (int step = 0; step <= steps; ++step) {
					if (map.isWater(from + (to - from) * (static_cast<double>(step) / steps))) {
						return false;
					}
				}
				return true;
			}

			std::uint32_t addGround(const glm::dvec2& at, std::int32_t mover, std::uint32_t number) {
				GroundAsk ask;
				ask.id = static_cast<std::uint32_t>(play.grounds.size());
				ask.mover = mover;
				ask.number = number;
				ask.centre = map.frame().toPlace(at);
				ask.outline = nav::globe::groundRound(map.country().planet, ask.centre, kGroundMeters);
				ask.chunks =
					map.chunksNear(ask.centre, nav::globe::reachOfGroundRound(kGroundMeters) + map.country().obstacleReachMeters);
				ask.askedAt = now;
				play.grounds.push_back(std::move(ask));
				return play.grounds.back().id;
			}

			// Walks of a kilometre each over the country, ground every 4 m.
			void layOldPaths() {
				double left = play.scenario.oldPathKilometers * 1000.0;
				while (left > 0.0) {
					glm::dvec2 at = inDisc(map.country().walkMeters * 0.95);
					double	   heading = between(0.0, 2.0 * std::numbers::pi);
					for (double walked = 0.0; walked < 1000.0 && left > 0.0; walked += kRetakeMeters, left -= kRetakeMeters) {
						play.groundsBefore.push_back(addGround(at, -1, 0));
						heading += between(-0.12, 0.12);
						glm::dvec2 next = at + glm::dvec2(std::cos(heading), std::sin(heading)) * kRetakeMeters;
						if (glm::length(next) > map.country().walkMeters) {
							heading += std::numbers::pi * 0.75;
							next = at;
						}
						at = next;
					}
				}
			}

			// Ground all along the walls' way, there before anyone comes.
			void layCrossing() {
				const std::vector<Place>& ends = map.country().crossing;
				if (ends.empty()) {
					return;
				}
				const glm::dvec2 from = map.frame().toMeters(ends.front());
				const glm::dvec2 way = map.frame().toMeters(ends.back()) - from;
				constexpr int	 kGrounds = 14;
				for (int each = 0; each <= kGrounds; ++each) {
					play.groundsBefore.push_back(addGround(from + way * (static_cast<double>(each) / kGrounds), -1, 0));
				}
			}

			void moveWalls() {
				const std::vector<Place>& ends = map.country().crossing;
				if (ends.empty()) {
					return;
				}
				for (std::size_t wall = 0; wall < kWallTicks.size(); ++wall) {
					for (std::size_t stage = 0; stage < kWallStages; ++stage) {
						if (kWallTicks[wall][stage] == now) {
							addStructure(static_cast<int>(wall), static_cast<std::int32_t>(stage));
						}
					}
				}
				constexpr Tick kEvery = 9;
				if (now % kEvery == 5 && now + 50 < play.scenario.ticks) {
					const Traveller who = now / kEvery % 2 == 0 ? Traveller::Colonist : Traveller::Animal;
					play.crossings.push_back(addRoute(who, map.frame().toMeters(ends.front()), map.frame().toMeters(ends.back())));
					play.world[now].routes.push_back(play.crossings.back());
				}
			}

			// Where one lives, by the kind of play: in a line or a block that walks east, or anywhere 40 to 100 m from the nearest
			// other.
			glm::dvec2 homeOf(int colonist) {
				const Scenario& scenario = play.scenario;
				const double	reach = map.country().walkMeters;
				if (scenario.kind == Kind::Stress) {
					return {-0.6 * reach, (colonist - scenario.colonists / 2.0) * 7.0 + between(-2.0, 2.0)};
				}
				if (scenario.kind == Kind::Forest || scenario.kind == Kind::Bridge) {
					constexpr int kAbreast = 20;
					const double  apart = scenario.kind == Kind::Bridge ? 100.0 : 52.0;
					const double  shake = scenario.kind == Kind::Bridge ? 0.0 : 4.0;
					const int	  abreast = scenario.kind == Kind::Bridge ? 10 : std::min(kAbreast, scenario.colonists);
					return {
						-0.6 * reach - colonist / abreast * apart + between(-shake, shake),
						(colonist % abreast - (abreast - 1) / 2.0) * apart + between(-shake, shake)
					};
				}
				if (walkers.empty()) {
					return inDisc(scenario.kind == Kind::Build ? 60.0 : reach * 0.3);
				}
				const double angle = between(0.0, 2.0 * std::numbers::pi);
				return walkers[pick(walkers.size())].home + glm::dvec2(std::cos(angle), std::sin(angle)) * between(44.0, 96.0);
			}

			bool isFarEnough(const glm::dvec2& at) const {
				return play.scenario.kind == Kind::Stress ||
					   std::ranges::none_of(walkers, [&](const Walker& each) { return glm::length(each.home - at) < 40.0; });
			}

			void settleColonists() {
				const Scenario& scenario = play.scenario;
				for (int colonist = 0; colonist < scenario.colonists; ++colonist) {
					Walker walker;
					for (int tries = 0;; ++tries) {
						if (tries == 20'000) {
							throw std::runtime_error("no room for the colonists");
						}
						const glm::dvec2 home = homeOf(colonist);
						const auto		 spot = glm::length(home) < map.country().walkMeters * 0.95 ? clearNear(home, 3.0) : std::nullopt;
						if (spot && isFarEnough(*spot)) {
							walker.home = walker.at = walker.goal = walker.askedAt = *spot;
							break;
						}
					}
					walker.restsUntil = isMarching() ? 0 : static_cast<Tick>(between(0.0, 100.0));
					walker.asked = 1;
					walker.asksAt = {walker.at};
					play.groundsBefore.push_back(addGround(walker.at, colonist, 1));
					walkers.push_back(std::move(walker));
					for (const std::int32_t chunk : map.chunksNear(play.grounds.back().centre, kChunkTakeMeters)) {
						walkers.back().held.insert(chunk);
						++holds[chunk];
						play.chunksBefore.push_back(chunk);
					}
				}
			}

			bool isMarching() const {
				return play.scenario.kind == Kind::Forest || play.scenario.kind == Kind::Stress || play.scenario.kind == Kind::Bridge;
			}

			void take(std::int32_t chunk) { ++holds[chunk]; }
			void giveBack(std::int32_t chunk) {
				if (--holds.at(chunk) == 0) {
					holds.erase(chunk);
				}
			}
			void note(std::size_t mover, WalkerEvent::What what, std::uint32_t id) { play.walkers[mover].events.push_back({now, what, id}); }

			void holdChunks(std::size_t mover) {
				Walker&		walker = walkers[mover];
				const Place place = map.frame().toPlace(walker.at);
				for (const std::int32_t chunk : map.chunksNear(place, kChunkTakeMeters)) {
					if (walker.held.insert(chunk).second) {
						take(chunk);
						note(mover, WalkerEvent::What::ChunkTaken, static_cast<std::uint32_t>(chunk));
					}
				}
				const std::vector<std::int32_t> kept = map.chunksNear(place, kChunkKeepMeters);
				for (auto held = walker.held.begin(); held != walker.held.end();) {
					if (std::ranges::find(kept, *held) == kept.end()) {
						giveBack(*held);
						note(mover, WalkerEvent::What::ChunkLeft, static_cast<std::uint32_t>(*held));
						held = walker.held.erase(held);
					} else {
						++held;
					}
				}
			}

			std::uint32_t addRoute(Traveller who, const glm::dvec2& start, const glm::dvec2& goal) {
				RouteRequest route;
				route.id = static_cast<std::uint32_t>(play.routes.size());
				route.who = who;
				route.start = map.frame().toPlace(start);
				route.goals = {map.frame().toPlace(goal)};
				route.askedAt = now;
				play.routes.push_back(std::move(route));
				return play.routes.back().id;
			}

			void chooseGoal(std::size_t mover) {
				Walker&	   walker = walkers[mover];
				const auto askRoute = [&](const glm::dvec2& start, const glm::dvec2& goal) {
					note(mover, WalkerEvent::What::Route, addRoute(Traveller::Colonist, start, goal));
				};
				if (play.scenario.kind == Kind::Bridge) {
					// The older bench's: 60 m and no routes.
					if (walker.asked == 1) {
						walker.goal = walker.at + glm::dvec2(60.0, 0.0);
					}
					return;
				}
				if (isMarching()) {
					if (const auto ahead = clearNear(walker.at + glm::dvec2(20.0, 0.0), 2.0)) {
						walker.goal = *ahead;
						if (const auto start = clearNear(walker.at, 2.0)) {
							askRoute(*start, walker.goal);
						}
					}
					return;
				}
				// A thing he has seen, so on ground asked for on his way: mostly from where he is, which takes him on to new
				// ground, and else from any of it.
				for (int tries = 0; tries < 60; ++tries) {
					const glm::dvec2 seenFrom = between(0.0, 1.0) < 0.6 ? walker.askedAt : walker.asksAt[pick(walker.asksAt.size())];
					const auto		 goal = clearNear(seenFrom + inDisc(kGoalMeters), 1.0);
					const double	 away = goal ? glm::length(*goal - walker.at) : 0.0;
					if (away > 15.0 && away < 80.0 && isDryBetween(walker.at, *goal)) {
						walker.goal = *goal;
						askRoute(walker.at, *goal);
						break;
					}
				}
				// Now and then a thing he can't get to: ground no one has been near, or another colonist's.
				if (between(0.0, 1.0) < 0.15) {
					const glm::dvec2 far = between(0.0, 1.0) < 0.5 ? walkers[pick(walkers.size())].home : walker.at + inDisc(200.0);
					if (const auto spot = clearNear(far, 3.0)) {
						askRoute(walker.at, *spot);
					}
				}
			}

			void walk(std::size_t mover) {
				Walker& walker = walkers[mover];
				if (now >= walker.restsUntil) {
					const glm::dvec2 gap = walker.goal - walker.at;
					const double	 left = glm::length(gap);
					const double	 step = kWalkMetersPerSecond * kTickSeconds;
					if (left > step) {
						walker.at += gap * (step / left);
					} else {
						const bool isResting = play.scenario.kind != Kind::Stress && left > 0.0;
						walker.at = walker.goal;
						if (isResting) {
							walker.restsUntil = now + static_cast<Tick>(between(40.0, 200.0));
							walker.goal = walker.at;
						} else {
							chooseGoal(mover);
						}
					}
				}
				const Place place = map.frame().toPlace(walker.at);
				play.walkers[mover].places.push_back(place);
				// Measured as NavFeed does, to ask on the same tick.
				if (groundDistanceMeters(map.country().planet, map.frame().toPlace(walker.askedAt), place) >= kRetakeMeters) {
					note(mover, WalkerEvent::What::Ground, addGround(walker.at, static_cast<std::int32_t>(mover), ++walker.asked));
					walker.askedAt = walker.at;
					walker.asksAt.push_back(walker.at);
					holdChunks(mover);
				}
			}

			// The middle of a pen on ground some colonist has asked for, so that its walls are in the mesh.
			std::optional<glm::dvec2> shutInPlace() {
				for (int tries = 0; tries < 20; ++tries) {
					const Walker&			near = walkers[pick(walkers.size())];
					const glm::dvec2		seen = near.asksAt[pick(near.asksAt.size())];
					std::vector<glm::dvec2> pens;
					for (const Place& pen : map.country().pens) {
						if (glm::length(map.frame().toMeters(pen) - seen) < kGoalMeters) {
							pens.push_back(map.frame().toMeters(pen));
						}
					}
					if (!pens.empty()) {
						return pens[pick(pens.size())];
					}
				}
				return std::nullopt;
			}

			void animalsAsk() {
				if (holds.empty()) {
					return;
				}
				for (Tick& next : nextAnimalAsk) {
					if (next != now) {
						continue;
					}
					next = now + static_cast<Tick>(between(200.0, 600.0));
					auto home = holds.begin();
					std::advance(home, static_cast<std::ptrdiff_t>(pick(holds.size())));
					const glm::dvec2 middle = map.frame().toMeters(map.country().chunks[static_cast<std::size_t>(home->first)].middle);
					const auto		 isFit = [&](const glm::dvec2& at) {
						  return holds.contains(map.chunkAt(map.frame().toPlace(at))) && map.isClear(at, kClearMeters);
					};
					const bool isHopeless = between(0.0, 100.0) < play.scenario.hopelessPercent;
					if (const auto goal = isHopeless ? shutInPlace() : std::nullopt) {
						for (int tries = 0; tries < 60; ++tries) {
							const double	 turn = between(0.0, 2.0 * std::numbers::pi);
							const glm::dvec2 start = *goal + glm::dvec2(std::cos(turn), std::sin(turn)) * between(100.0, 200.0);
							if (isFit(start)) {
								play.world[now].routes.push_back(addRoute(Traveller::Animal, start, *goal));
								play.routes.back().isHopeless = true;
								++play.hopelessAsks;
								break;
							}
						}
						continue;
					}
					for (int tries = 0; tries < 60; ++tries) {
						const glm::dvec2 start = middle + glm::dvec2(between(-256.0, 256.0), between(-256.0, 256.0));
						const double	 turn = between(0.0, 2.0 * std::numbers::pi);
						const glm::dvec2 goal = start + glm::dvec2(std::cos(turn), std::sin(turn)) * between(100.0, 200.0);
						if (isFit(start) && isFit(goal)) {
							play.world[now].routes.push_back(addRoute(Traveller::Animal, start, goal));
							break;
						}
					}
				}
			}

			void takeForWorld(std::int32_t chunk) {
				take(chunk);
				play.world[now].chunksTaken.push_back(chunk);
			}
			void leaveForWorld(std::int32_t chunk) {
				giveBack(chunk);
				play.world[now].chunksLeft.push_back(chunk);
			}

			// The nearest chunks to the middle that aren't active yet, all in one tick, and gone again later.
			void wave() {
				const Scenario& scenario = play.scenario;
				if (scenario.waveChunks > 0 && now == scenario.ticks / 4) {
					const auto count = static_cast<std::int32_t>(map.country().chunks.size());
					for (std::int32_t chunk = 0; chunk < count && static_cast<int>(waved.size()) < scenario.waveChunks; ++chunk) {
						if (!holds.contains(chunk)) {
							waved.push_back(chunk);
							takeForWorld(chunk);
						}
					}
				}
				if (!waved.empty() && now == scenario.ticks * 3 / 4) {
					for (const std::int32_t chunk : waved) {
						leaveForWorld(chunk);
					}
					waved.clear();
				}
			}

			void churn() {
				const Scenario& scenario = play.scenario;
				if (scenario.churnedChunks == 0) {
					return;
				}
				while (!churned.empty() && churned.front().first <= now) {
					leaveForWorld(churned.front().second);
					churned.pop_front();
				}
				const auto due = static_cast<int>(static_cast<std::int64_t>(scenario.churnedChunks) * (now + 1) / scenario.ticks);
				for (; churnedSoFar < due; ++churnedSoFar) {
					for (int tries = 0; tries < 200; ++tries) {
						const auto chunk = static_cast<std::int32_t>(pick(map.country().chunks.size()));
						if (!holds.contains(chunk)) {
							takeForWorld(chunk);
							churned.emplace_back(now + 40, chunk);
							break;
						}
					}
				}
			}

			void build() {
				const Scenario& scenario = play.scenario;
				const auto&		huts = map.country().buildings;
				for (int hut = 0; hut < std::min(scenario.huts, static_cast<int>(huts.size())); ++hut) {
					const auto stages = static_cast<Tick>(huts[static_cast<std::size_t>(hut)].stages.size());
					const Tick begins = 20 + static_cast<Tick>(hut) * 7;
					const Tick every = (scenario.ticks - 100) / (stages + 1);
					if (now < begins || (now - begins) % every != 0 || (now - begins) / every >= stages) {
						continue;
					}
					addStructure(hut, static_cast<std::int32_t>((now - begins) / every));
				}
			}
			void addStructure(int building, std::int32_t stage) {
				const auto id = static_cast<std::uint32_t>(play.structures.size());
				play.world[now].structures.push_back(id);
				play.structures.push_back({.id = id, .building = building, .stage = stage, .askedAt = now});
			}

			CountryMap&										 map;
			std::mt19937_64									 random;
			Play											 play;
			Tick											 now = 0;
			std::vector<Walker>								 walkers;
			std::map<std::int32_t, int>						 holds; // of each active chunk
			std::vector<Tick>								 nextAnimalAsk;
			std::vector<std::int32_t>						 waved;
			std::deque<std::pair<Tick, std::int32_t>>		 churned;
			int												 churnedSoFar = 0;
			double											 framesDue = 0.0;
		};

	} // namespace

	std::uint64_t fingerprintOf(const CountryMap& map, const Play& play) {
		std::uint64_t all = 14'695'981'039'346'656'037U;
		const auto	  add = [&all](std::int64_t value) { all = (all ^ static_cast<std::uint64_t>(value)) * 1'099'511'628'211U; };
		const auto	  addPlace = [&add](const Place& place) {
			   add(place.x);
			   add(place.y);
			   add(place.z);
		};
		for (const CountryChunk& chunk : map.country().chunks) {
			for (const auto& ring : chunk.water) {
				std::ranges::for_each(ring.ring, addPlace);
			}
			for (const auto& obstacle : chunk.obstacles) {
				std::ranges::for_each(obstacle.outline.ring, addPlace);
			}
		}
		for (const GroundAsk& ground : play.grounds) {
			add(ground.askedAt);
			addPlace(ground.centre);
		}
		for (const RouteRequest& route : play.routes) {
			add(route.askedAt);
			add(static_cast<std::int64_t>(route.who));
			addPlace(route.start);
			std::ranges::for_each(route.goals, addPlace);
		}
		for (const WalkerScript& walker : play.walkers) {
			add(static_cast<std::int64_t>(walker.events.size()));
			std::ranges::for_each(walker.places, addPlace);
		}
		for (const WorldTick& tick : play.world) {
			for (const auto* chunks : {&tick.chunksTaken, &tick.chunksLeft}) {
				add(-1);
				std::ranges::for_each(*chunks, add);
			}
			std::ranges::for_each(tick.structures, add);
		}
		return all;
	}

	Play makePlay(CountryMap& map, const Scenario& scenario, std::uint64_t seed) {
		return Maker(map, scenario, seed).make();
	}

} // namespace prototype
