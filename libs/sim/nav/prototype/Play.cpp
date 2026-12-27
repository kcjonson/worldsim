#include "Play.h"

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
#include <utility>

namespace prototype {

	using geometry::globe::Place;

	namespace {

		// How far from an old centre a colonist may stand and see no further than the mesh.
		constexpr double kSlackMeters = kGroundMeters - kSightMeters;

		constexpr double kGoalMeters = 40.0; // from a centre, well inside its ground

		struct Walker {
			glm::dvec2 home{0.0};
			glm::dvec2 at{0.0};
			glm::dvec2 goal{0.0};
			std::vector<glm::dvec2> asksAt; // of all his ground so far
			Tick	   restsUntil = 0;
			glm::dvec2 askedAt{0.0};
			std::uint32_t asked = 0;

			// Those not needed yet, each with the centre of the one before it.
			struct Coming {
				std::uint32_t ground;
				glm::dvec2	  before;
			};
			std::vector<Coming>	   coming;
			std::set<std::int32_t> held; // chunks
		};

		class Maker {
		  public:
			Maker(CountryMap& map, const Scenario& scenario, std::uint64_t seed)
				: map(map),
				  random(seed * 1'000'003U + 17U) {
				play.scenario = scenario;
				play.seed = seed;
			}

			Play make() {
				const Scenario& scenario = play.scenario;
				play.ticks.resize(scenario.ticks);
				layOldPaths();
				settleColonists();
				for (int animal = 0; animal < scenario.animals; ++animal) {
					nextAnimalAsk.push_back(static_cast<Tick>(between(0.0, 400.0)));
				}
				for (now = 0; now < scenario.ticks; ++now) {
					wave();
					churn();
					build();
					for (std::size_t mover = 0; mover < walkers.size(); ++mover) {
						walk(mover);
					}
					animalsAsk();
					TickRequests& tick = play.ticks[now];
					for (const Walker& walker : walkers) {
						tick.movers.push_back(map.frame().toPlace(walker.at));
					}
					const Walker& watched = walkers[pick(walkers.size())];
					framesDue += kFramesPerSecond * kTickSeconds / scenario.speed;
					for (; framesDue >= 1.0; framesDue -= 1.0) {
						tick.queries.push_back(
							{map.frame().toPlace(watched.at + glm::dvec2(between(-20.0, 20.0), between(-20.0, 20.0))), between(0.0, 1.0)}
						);
					}
					std::ranges::sort(tick.queries, {}, &TickRequests::Query::at);
				}
				for (const auto& [chunk, holders] : holds) {
					play.chunksLeft.push_back(chunk);
				}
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

			void settleColonists() {
				const Scenario& scenario = play.scenario;
				const double	reach = map.country().walkMeters;
				// Old paths cover only so much, and the huts stand near the middle.
				const bool	 isNearMiddle = scenario.kind == Kind::Build;
				const double spread = isNearMiddle ? 420.0 : reach * 0.95;
				for (int colonist = 0; colonist < scenario.colonists; ++colonist) {
					Walker walker;
					for (int tries = 0;; ++tries) {
						if (tries == 4000) {
							throw std::runtime_error("no room for the colonists");
						}
						const glm::dvec2 home = scenario.kind == Kind::Forest
													? glm::dvec2(-0.6 * reach, (colonist - scenario.colonists / 2.0) * 7.0 + between(-2.0, 2.0))
													: inDisc(spread);
						if (const auto spot = clearNear(home, 4.0)) {
							walker.home = walker.at = walker.goal = walker.askedAt = *spot;
							break;
						}
					}
					walker.restsUntil = scenario.kind == Kind::Forest ? 0 : static_cast<Tick>(between(0.0, 100.0));
					walker.asked = 1;
					walker.asksAt = {walker.at};
					play.groundsBefore.push_back(addGround(walker.at, colonist, 1));
					walkers.push_back(std::move(walker));
					holdChunks(walkers.back());
				}
				for (const auto& [chunk, holders] : holds) {
					play.chunksBefore.push_back(chunk);
				}
			}

			void take(std::int32_t chunk) {
				if (++holds[chunk] == 1 && isPlaying && std::erase(play.ticks[now].chunksOut, chunk) == 0) {
					play.ticks[now].chunksIn.push_back(chunk);
				}
			}
			void giveBack(std::int32_t chunk) {
				if (--holds.at(chunk) == 0) {
					holds.erase(chunk);
					std::vector<std::int32_t>& comingIn = play.ticks[now].chunksIn;
					// Never in and out in one tick.
					if (std::erase(comingIn, chunk) == 0) {
						play.ticks[now].chunksOut.push_back(chunk);
					}
				}
			}

			void holdChunks(Walker& walker) {
				const Place place = map.frame().toPlace(walker.at);
				for (const std::int32_t chunk : map.chunksNear(place, kChunkTakeMeters)) {
					if (walker.held.insert(chunk).second) {
						take(chunk);
					}
				}
				const std::vector<std::int32_t> kept = map.chunksNear(place, kChunkKeepMeters);
				for (auto held = walker.held.begin(); held != walker.held.end();) {
					if (std::ranges::find(kept, *held) == kept.end()) {
						giveBack(*held);
						held = walker.held.erase(held);
					} else {
						++held;
					}
				}
			}

			void askRoute(Traveller who, const glm::dvec2& start, const glm::dvec2& goal) {
				RouteRequest route;
				route.id = static_cast<std::uint32_t>(play.routes.size());
				route.who = who;
				route.start = map.frame().toPlace(start);
				route.goals = {map.frame().toPlace(goal)};
				route.askedAt = now;
				play.routes.push_back(std::move(route));
				play.ticks[now].routes.push_back(play.routes.back().id);
			}

			void chooseGoal(Walker& walker) {
				if (play.scenario.kind == Kind::Forest) {
					if (const auto ahead = clearNear(walker.at + glm::dvec2(20.0, 0.0), 2.0)) {
						walker.goal = {ahead->x, ahead->y};
						if (const auto start = clearNear(walker.at, 2.0)) {
							askRoute(Traveller::Colonist, *start, walker.goal);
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
						askRoute(Traveller::Colonist, walker.at, *goal);
						break;
					}
				}
				// Now and then a thing he can't get to: ground no one has been near, or another colonist's.
				if (between(0.0, 1.0) < 0.15) {
					const glm::dvec2 far = between(0.0, 1.0) < 0.5 ? walkers[pick(walkers.size())].home : walker.at + inDisc(200.0);
					if (const auto spot = clearNear(far, 3.0)) {
						askRoute(Traveller::Colonist, walker.at, *spot);
					}
				}
			}

			void walk(std::size_t mover) {
				isPlaying = true;
				Walker& walker = walkers[mover];
				if (now >= walker.restsUntil) {
					const glm::dvec2 gap = walker.goal - walker.at;
					const double	 left = glm::length(gap);
					const double	 step = kWalkMetersPerSecond * kTickSeconds;
					if (left > step) {
						walker.at += gap * (step / left);
					} else {
						const bool isResting = play.scenario.kind != Kind::Forest && left > 0.0;
						walker.at = walker.goal;
						if (isResting) {
							walker.restsUntil = now + static_cast<Tick>(between(40.0, 200.0));
							walker.goal = walker.at;
						} else {
							chooseGoal(walker);
						}
					}
				}
				for (auto coming = walker.coming.begin(); coming != walker.coming.end();) {
					if (glm::length(walker.at - coming->before) > kSlackMeters) {
						play.grounds[coming->ground].neededBy = now;
						coming = walker.coming.erase(coming);
					} else {
						++coming;
					}
				}
				// Measured as NavFeed does, to ask on the same tick.
				if (groundDistanceMeters(map.country().planet, map.frame().toPlace(walker.askedAt), map.frame().toPlace(walker.at)) >=
					kRetakeMeters) {
					const std::uint32_t ground = addGround(walker.at, static_cast<std::int32_t>(mover), ++walker.asked);
					play.ticks[now].grounds.push_back(ground);
					walker.coming.push_back({ground, walker.askedAt});
					walker.askedAt = walker.at;
					walker.asksAt.push_back(walker.at);
					holdChunks(walker);
				}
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
					for (int tries = 0; tries < 60; ++tries) {
						const glm::dvec2 start = middle + glm::dvec2(between(-256.0, 256.0), between(-256.0, 256.0));
						const double	 turn = between(0.0, 2.0 * std::numbers::pi);
						const glm::dvec2 goal = start + glm::dvec2(std::cos(turn), std::sin(turn)) * between(100.0, 200.0);
						if (isFit(start) && isFit(goal)) {
							askRoute(Traveller::Animal, start, goal);
							break;
						}
					}
				}
			}

			// The nearest chunks to the middle that aren't active yet, all in one tick, and gone again later.
			void wave() {
				const Scenario& scenario = play.scenario;
				if (scenario.waveChunks > 0 && now == scenario.ticks / 4) {
					isPlaying = true;
					const auto count = static_cast<std::int32_t>(map.country().chunks.size());
					for (std::int32_t chunk = 0; chunk < count && static_cast<int>(waved.size()) < scenario.waveChunks; ++chunk) {
						if (!holds.contains(chunk)) {
							waved.push_back(chunk);
							take(chunk);
						}
					}
				}
				if (!waved.empty() && now == scenario.ticks * 3 / 4) {
					for (const std::int32_t chunk : waved) {
						giveBack(chunk);
					}
					waved.clear();
				}
			}

			void churn() {
				const Scenario& scenario = play.scenario;
				if (scenario.churnedChunks == 0) {
					return;
				}
				isPlaying = true;
				while (!churned.empty() && churned.front().first <= now) {
					giveBack(churned.front().second);
					churned.pop_front();
				}
				const auto due = static_cast<int>(static_cast<std::int64_t>(scenario.churnedChunks) * (now + 1) / scenario.ticks);
				for (; churnedSoFar < due; ++churnedSoFar) {
					for (int tries = 0; tries < 200; ++tries) {
						const auto chunk = static_cast<std::int32_t>(pick(map.country().chunks.size()));
						if (!holds.contains(chunk)) {
							take(chunk);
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
					play.ticks[now].structures.push_back(static_cast<std::uint32_t>(play.structures.size()));
					play.structures.push_back(
						{.id = static_cast<std::uint32_t>(play.structures.size()),
						 .building = hut,
						 .stage = static_cast<std::int32_t>((now - begins) / every),
						 .askedAt = now}
					);
				}
			}

			CountryMap&										 map;
			std::mt19937_64									 random;
			Play											 play;
			Tick											 now = 0;
			bool											 isPlaying = false;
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
		for (const TickRequests& tick : play.ticks) {
			for (const auto* chunks : {&tick.chunksIn, &tick.chunksOut}) {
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
