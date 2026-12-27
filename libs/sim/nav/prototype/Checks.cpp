#include "Checks.h"

#include "Fence.h"

#include <globe/Frame.h>
#include <globe/PathQuery.h>
#include <nav/globe/NavFeed.h>
#include <nav/globe/NavOutlines.h>
#include <world/chunk/HoldKind.h>
#include <world/globe/ChunkLoader.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <set>
#include <unordered_set>

namespace prototype {

	using geometry::globe::groundDistanceMeters;
	using geometry::globe::NavOutline;
	using geometry::globe::PatchableMesh;
	using geometry::globe::PatchEdits;
	using geometry::globe::Place;
	using world::globe::ChunkGround;
	using world::globe::ChunkName;

	namespace {

		const VariantEntry& entryNamed(const std::string& name) {
			return *std::ranges::find_if(allVariants(), [&](const VariantEntry& each) { return name == each.name; });
		}

		template <typename AtTick>
		std::vector<RouteReply> playSettled(MeshVariant& variant, const Play& play, const AtTick& atTick) {
			std::vector<RouteReply> answers;
			variant.prepare();
			for (Tick tick = 0; tick < play.ticks.size(); ++tick) {
				variant.beginTick(tick, play.ticks[tick]);
				variant.settle();
				for (const std::uint32_t route : play.ticks[tick].routes) {
					variant.askRoute(play.routes[route]);
				}
				variant.endTick();
				variant.settle();
				variant.takeAnswers(answers);
				atTick(tick);
			}
			std::ranges::sort(answers, {}, &RouteReply::id);
			return answers;
		}

		std::string placeText(const CountryMap& map, const Place& place) {
			const glm::dvec2 at = map.frame().toMeters(place);
			char			 text[80];
			std::snprintf(text, sizeof text, "%.3f m east %.3f m south", at.x, at.y);
			return text;
		}

		std::string sideText(const SideFacts& side) {
			return "kind " + std::to_string(static_cast<int>(side.kind)) + " blocker " + std::to_string(side.blocker) + " opening " +
				   std::to_string(side.opening) + (side.isFord ? " ford" : "");
		}

		CheckResult compareFacts(const char* name, const CountryMap& map, const MeshFacts& has, const MeshFacts& wanted) {
			MeshFacts extra;
			MeshFacts missing;
			std::ranges::set_difference(has, wanted, std::back_inserter(extra));
			std::ranges::set_difference(wanted, has, std::back_inserter(missing));
			CheckResult result{.name = name, .isPassed = extra.empty() && missing.empty()};
			result.detail = std::to_string(has.size()) + " edges";
			if (!result.isPassed) {
				result.detail += ", " + std::to_string(extra.size()) + " it shouldn't have and " + std::to_string(missing.size()) + " it lacks";
				for (const auto& [what, list] : {std::pair{"has", &extra}, std::pair{"lacks", &missing}}) {
					for (std::size_t at = 0; at < std::min<std::size_t>(3, list->size()); ++at) {
						const EdgeFacts& edge = (*list)[at];
						result.detail += std::string("; ") + what + " " + placeText(map, edge.from) + " to " + placeText(map, edge.to) + ", " +
										 sideText(edge.left);
					}
				}
			}
			return result;
		}

		// The detailed ground as the recorded country has it: these asks' discs, all that is solid on them, and their water.
		struct DetailedGround {
			MeshFacts	 facts;
			std::int64_t outlines = 0;
		};
		DetailedGround detailedAlone(const CountryMap& map, const Play& play, const std::vector<std::uint32_t>& grounds) {
			const Country&									 country = map.country();
			PatchEdits										 edits;
			std::unordered_set<const nav::globe::Obstacle*>	 solid;
			std::set<std::int32_t>							 chunks;
			std::vector<std::int32_t>						 stageOf(country.buildings.size(), -1);
			std::set<nav::globe::ObstacleKey>				 felled;
			for (const StructureAsk& ask : play.structures) {
				std::int32_t& stage = stageOf[static_cast<std::size_t>(ask.building)];
				stage = std::max(stage, ask.stage);
			}
			for (std::size_t hut = 0; hut < stageOf.size(); ++hut) {
				if (stageOf[hut] >= 0) {
					const auto& stage = country.buildings[hut].stages[static_cast<std::size_t>(stageOf[hut])];
					edits.adds.insert(edits.adds.end(), stage.walls.begin(), stage.walls.end());
					edits.doorAdds.insert(edits.doorAdds.end(), stage.doors.begin(), stage.doors.end());
					felled.insert(country.buildings[hut].cleared.begin(), country.buildings[hut].cleared.end());
				}
			}
			const double reach = nav::globe::reachOfGroundRound(kGroundMeters);
			for (const std::uint32_t id : grounds) {
				const GroundAsk& ask = play.grounds[id];
				edits.adds.push_back(ask.outline);
				chunks.insert(ask.chunks.begin(), ask.chunks.end());
				map.eachObstacleNear(map.frame().toMeters(ask.centre), reach + country.obstacleReachMeters, [&](const nav::globe::Obstacle& each) {
					if (solid.contains(&each) || felled.contains(each.key)) {
						return;
					}
					double extent = 0.0;
					for (const Place& corner : each.outline.ring) {
						extent = std::max(extent, groundDistanceMeters(country.planet, each.key.place, corner));
					}
					if (groundDistanceMeters(country.planet, ask.centre, each.key.place) <= reach + extent) {
						solid.insert(&each);
						edits.adds.push_back(each.outline);
					}
				});
			}
			for (const std::int32_t chunk : chunks) {
				const auto& water = country.chunks[static_cast<std::size_t>(chunk)].water;
				edits.adds.insert(edits.adds.end(), water.begin(), water.end());
			}
			PatchableMesh fresh(country.planet);
			fresh.applyPatch(edits);
			MeshFacts facts;
			for (std::int32_t triangle = 0; triangle < static_cast<std::int32_t>(fresh.triangles().size()); ++triangle) {
				if (!fresh.triangleLive(triangle)) {
					continue;
				}
				const auto& at = fresh.triangles()[static_cast<std::size_t>(triangle)];
				for (std::size_t edge = 0; edge < 3; ++edge) {
					if (!fresh.edgeSources(triangle, static_cast<int>(edge)).empty()) {
						facts.push_back(
							{fresh.vertices()[at.v[edge]],
							 fresh.vertices()[at.v[(edge + 1) % 3]],
							 {.kind = GroundKind::Detailed,
							  .blocker = at.faceBlocker,
							  .opening = at.faceOpening,
							  .isFord = nav::globe::isInFord(fresh, triangle)}}
						);
					}
				}
			}
			std::ranges::sort(facts);
			return {.facts = std::move(facts), .outlines = static_cast<std::int64_t>(edits.adds.size() + edits.doorAdds.size())};
		}

		// Metres of a route that lie on none of the ground asked for by then, looked at every quarter of a metre.
		double metersOffDetailed(const CountryMap& map, const Play& play, const RouteReply& answer) {
			constexpr double					 kStep = 0.25;
			constexpr double					 kRounding = 0.005; // a route may run along the very edge
			std::vector<std::vector<glm::dvec2>> grounds;
			for (const GroundAsk& ground : play.grounds) {
				if (ground.askedAt <= play.routes[answer.id].askedAt) {
					std::vector<glm::dvec2>& ring = grounds.emplace_back();
					for (const Place& corner : ground.outline.ring) {
						ring.push_back(map.frame().toMeters(corner));
					}
				}
			}
			// They are convex, whichever way round.
			const auto holds = [&](const std::vector<glm::dvec2>& ring, const glm::dvec2& spot) {
				double least = 1.0;
				double most = -1.0;
				for (std::size_t at = 0; at < ring.size(); ++at) {
					const glm::dvec2 side = ring[(at + 1) % ring.size()] - ring[at];
					const glm::dvec2 to = spot - ring[at];
					const double	 away = (side.x * to.y - side.y * to.x) / glm::length(side);
					least = at == 0 ? away : std::min(least, away);
					most = at == 0 ? away : std::max(most, away);
				}
				return least >= -kRounding || most <= kRounding;
			};
			double off = 0.0;
			for (std::size_t at = 1; at < answer.waypoints.size(); ++at) {
				const glm::dvec2 from = map.frame().toMeters(answer.waypoints[at - 1]);
				const glm::dvec2 leg = map.frame().toMeters(answer.waypoints[at]) - from;
				for (double along = 0.0; along < glm::length(leg); along += kStep) {
					const glm::dvec2 spot = from + leg * (along / glm::length(leg));
					off += std::ranges::none_of(grounds, [&](const auto& ring) { return holds(ring, spot); }) ? kStep : 0.0;
				}
			}
			return off;
		}

		CheckResult compareColonists(
			const CountryMap& map, const Play& play, const std::vector<RouteReply>& answers, const std::vector<RouteReply>& wanted,
			double bendSlackMeters
		) {
			constexpr double kSameMeters = 0.01; // corners are rounded to millimetres
			std::size_t		 asked = 0;
			std::size_t		 routed = 0;
			std::size_t		 different = 0;
			double			 most = 0.0;
			double			 off = 0.0;
			std::string		 first;
			for (std::size_t at = 0; at < std::min(answers.size(), wanted.size()); ++at) {
				const RouteRequest& route = play.routes[wanted[at].id];
				if (route.who != Traveller::Colonist) {
					continue;
				}
				++asked;
				routed += wanted[at].outcome == nav::RouteOutcome::Routed ? 1 : 0;
				const double gap = std::abs(answers[at].lengthMeters - wanted[at].lengthMeters);
				const bool	 isSame = answers[at].id == wanted[at].id && answers[at].outcome == wanted[at].outcome &&
									  answers[at].goal == wanted[at].goal && gap <= kSameMeters + bendSlackMeters * static_cast<double>(wanted[at].waypoints.size());
				most = std::max(most, gap);
				off += metersOffDetailed(map, play, answers[at]);
				if (!isSame && different++ == 0) {
					first = "; first: route " + std::to_string(route.id) + " of tick " + std::to_string(route.askedAt) + " from " +
							placeText(map, route.start) + " to " + placeText(map, route.goals.front()) + ", outcome " +
							std::to_string(static_cast<int>(answers[at].outcome)) + " and " + std::to_string(answers[at].lengthMeters) +
							" m, not " + std::to_string(static_cast<int>(wanted[at].outcome)) + " and " +
							std::to_string(wanted[at].lengthMeters) + " m";
				}
			}
			char text[200];
			std::snprintf(
				text, sizeof text, "%zu asked, %zu with a way, %zu different, lengths at most %.4f m apart, %.2f m of them off detailed ground", asked, routed,
				different, most, off
			);
			return {
				.name = "colonists' answers as with no sparse ground",
				.isPassed = different == 0 && off == 0.0 && answers.size() == wanted.size() && answers.size() == play.routes.size(),
				.detail = text + first
			};
		}

	} // namespace

	std::vector<RouteReply> settledAnswers(const VariantEntry& entry, const CountryMap& map, const Play& play) {
		WaitClock	 waits;
		const auto variant = entry.make({.map = map, .play = play, .waits = waits});
		return playSettled(*variant, play, [](Tick) {});
	}

	std::vector<CheckResult> checkVariant(const VariantEntry& entry, const CountryMap& map, const Play& play) {
		std::vector<CheckResult>		  results;
		WaitClock						  waits;
		const auto						  variant = entry.make({.map = map, .play = play, .waits = waits});
		const std::vector<RouteReply> answers = playSettled(*variant, play, [&](Tick tick) {
			if (tick == play.ticks.size() / 2) {
				results.push_back(compareFacts("half way, as made fresh", map, variant->facts(), variant->factsMadeFresh()));
			}
		});
		results.push_back(compareFacts("at the end, as made fresh", map, variant->facts(), variant->factsMadeFresh()));

		TickRequests last;
		last.movers = play.ticks.back().movers;
		last.chunksOut = play.chunksLeft;
		variant->beginTick(static_cast<Tick>(play.ticks.size()), last);
		variant->settle();
		variant->endTick();
		variant->settle();
		const std::string wrong = variant->validate();
		results.push_back({.name = "the mesh is sound", .isPassed = wrong.empty(), .detail = wrong});
		const DetailedGround alone = detailedAlone(map, play, variant->groundsIn());
		results.push_back(compareFacts("all chunks gone, as detailed ground alone", map, variant->facts(), alone.facts));
		const std::int64_t outlines = variant->size().outlines;
		results.push_back(
			{.name = "all chunks gone, nothing left of them",
			 .isPassed = outlines == alone.outlines,
			 .detail = std::to_string(outlines) + " outlines of " + std::to_string(alone.outlines)}
		);
		results.push_back(compareColonists(map, play, answers, settledAnswers(entryNamed("detailed"), map, play), entry.bendSlackMeters));
		return results;
	}

	CheckResult compareWithNavFeed(const CountryMap& map, const Play& play) {
		using nav::globe::NavFeed;
		using nav::globe::ObstacleKey;
		const Country& country = map.country();
		const auto	   chunks = std::make_shared<const world::globe::GroundChunks>(country.planet);

		// A chunk whose ground is only its recorded water.
		const auto makeGround = [&](ChunkName name) {
			const world::globe::MeshWindow points = chunks->window(name);
			ChunkGround					   ground{.name = name, .points = points, .amounts = {}, .biomes = {points, points, {world::Biome::Ocean}}};
			const auto found = std::ranges::find(country.chunks, name, &CountryChunk::name);
			for (const NavOutline& ring : found->water) {
				geometry::globe::WaterOutline& water = ring.coverOnly ? ground.wadedWater : ground.deepWater;
				for (std::size_t at = 0; at < ring.ring.size(); ++at) {
					water.shores.push_back({ring.ring[at], ring.ring[(at + 1) % ring.ring.size()]});
				}
			}
			ground.water = ground.deepWater;
			return ground;
		};
		world::globe::ChunkLoader loader(chunks, makeGround, 4);
		std::set<ObstacleKey>	  felled;
		NavFeed					  feed(
			  {.loader = loader,
			   .obstaclesNear =
				   [&](const Place& middle, double meters, std::vector<ObstacleKey>& out) {
					   map.eachObstacleNear(map.frame().toMeters(middle), meters, [&](const nav::globe::Obstacle& each) {
						   if (!felled.contains(each.key) && groundDistanceMeters(country.planet, middle, each.key.place) <= meters) {
							   out.push_back(each.key);
						   }
					   });
				   },
			   .outlineOf = [&](const ObstacleKey& key) { return map.obstacle(key)->outline; },
			   .isPlaced = [](ChunkName) { return true; },
			   .obstacleReachMeters = [&] { return country.obstacleReachMeters; }}
		  );
		PatchableMesh itsMesh(country.planet);
		PatchableMesh ourMesh(country.planet);
		AskQueue	  asks(map, play);

		std::vector<world::globe::ChunkLoader::HoldId> holds;
		const auto									   holdAt = [&](const Place& place) {
			const auto range = static_cast<float>(feed.holdMeters(kSightMeters));
			return world::globe::GroundAsk{
				.kind = world::HoldKind::Mover,
				.outline = {place},
				.takeMeters = world::moverNearRange(range),
				.keepMeters = world::moverFarRange(range)
			};
		};
		const auto keyOf = [](const NavOutline& outline) { return std::tuple(outline.ring, outline.provenanceId, outline.openingId); };
		std::size_t patches = 0;
		std::size_t outlines = 0;

		// The first tick asks for where everyone starts, which a play has done before it begins.
		for (Tick tick = 0; tick <= play.ticks.size(); ++tick) {
			TickRequests requests;
			if (tick == 0) {
				for (const std::uint32_t ground : play.groundsBefore) {
					if (play.grounds[ground].mover >= 0) {
						requests.grounds.push_back(ground);
						requests.movers.push_back(play.grounds[ground].centre);
					}
				}
			} else {
				requests = play.ticks[tick - 1];
			}
			for (std::size_t mover = 0; mover < requests.movers.size(); ++mover) {
				if (holds.size() <= mover) {
					holds.push_back(loader.hold(holdAt(requests.movers[mover])));
				} else {
					loader.move(holds[mover], holdAt(requests.movers[mover]));
				}
			}
			loader.finish();
			loader.update();
			for (std::size_t mover = 0; mover < requests.movers.size(); ++mover) {
				feed.move(mover, requests.movers[mover], kSightMeters);
			}
			for (const std::uint32_t id : requests.structures) {
				const StructureAsk& ask = play.structures[id];
				const Building&		building = country.buildings[static_cast<std::size_t>(ask.building)];
				if (ask.stage == 0) {
					for (const ObstacleKey& key : building.cleared) {
						felled.insert(key);
						feed.take(key);
					}
				}
				feed.putStructure(static_cast<std::uint64_t>(ask.building), building.stages[static_cast<std::size_t>(ask.stage)]);
			}
			asks.ask(requests);
			// As a long search would, now and then.
			const bool isHeld = tick % 50 > 40;
			PatchEdits its = feed.gather(itsMesh, {.holdGrounds = isHeld});
			PatchEdits ours = asks.gather(ourMesh, {.holdGrounds = isHeld});
			feed.landed(itsMesh.applyPatch(its));
			asks.landed(ourMesh.applyPatch(ours));
			std::ranges::sort(its.adds, {}, keyOf);
			std::ranges::sort(ours.adds, {}, keyOf);
			const bool isSame = std::ranges::equal(its.adds, ours.adds, {}, [&](const NavOutline& each) {
									// A water ring rebuilt from links may begin at another corner.
									NavOutline same = each;
									if (same.holeCapable || same.coverOnly) {
										std::ranges::rotate(same.ring, std::ranges::min_element(same.ring));
									}
									return keyOf(same);
								}, [&](const NavOutline& each) {
									NavOutline same = each;
									if (same.holeCapable || same.coverOnly) {
										std::ranges::rotate(same.ring, std::ranges::min_element(same.ring));
									}
									return keyOf(same);
								}) && its.removes.size() == ours.removes.size() && its.doorAdds.size() == ours.doorAdds.size() &&
								its.doorRemoves.size() == ours.doorRemoves.size();
			patches += its.isEmpty() ? 0 : 1;
			outlines += its.adds.size();
			if (!isSame) {
				return {
					.name = "AskQueue asks as NavFeed does",
					.detail = "tick " + std::to_string(tick) + ": NavFeed adds " + std::to_string(its.adds.size()) + " and removes " +
							  std::to_string(its.removes.size()) + ", AskQueue " + std::to_string(ours.adds.size()) + " and " +
							  std::to_string(ours.removes.size())
				};
			}
		}
		return {
			.name = "AskQueue asks as NavFeed does",
			.isPassed = true,
			.detail = std::to_string(patches) + " patches of " + std::to_string(outlines) + " outlines in all"
		};
	}

	std::vector<CheckResult> checkFence(std::uint64_t seed) {
		constexpr int				 kLayouts = 2000;
		const geometry::globe::Planet planet(637'100'000);
		const Place					 middle = geometry::globe::placeAtLatitudeLongitude(planet, 38.0, 71.0);
		const geometry::globe::Frame frame(planet, middle);
		std::mt19937_64				 random(seed);
		const auto					 between = [&](double low, double high) {
			  return low + (high - low) * static_cast<double>(random() >> 11U) * 0x1.0p-53;
		};
		const auto turned = [](double angle) { return glm::dvec2(std::cos(angle), std::sin(angle)); };
		int			different = 0;
		int			unanswered = 0;
		double		most = 0.0;
		std::string first;
		for (int layout = 0; layout < kLayouts; ++layout) {
			// Two grounds that meet at a narrow waist, so that a way from one to the other bends at a corner of it.
			const glm::dvec2 onward = turned(between(0.0, 2.0 * std::numbers::pi));
			const glm::dvec2 side(-onward.y, onward.x);
			const glm::dvec2 other = onward * between(60.0, 90.0);
			const double	 hand = layout % 2 == 0 ? 1.0 : -1.0;
			const Place		 start = frame.toPlace(side * hand * between(25.0, 40.0));
			const Place		 goal = frame.toPlace(other + side * hand * between(25.0, 40.0));
			PatchEdits		 grounds;
			grounds.adds = {
				nav::globe::groundRound(planet, middle, kGroundMeters), nav::globe::groundRound(planet, frame.toPlace(other), kGroundMeters)
			};
			PatchableMesh alone(planet);
			alone.applyPatch(grounds);
			alone.refreshWidths();

			const std::vector<Place> border{
				frame.toPlace(glm::dvec2(-200.0, -200.0)), frame.toPlace(glm::dvec2(200.0, -200.0)), frame.toPlace(glm::dvec2(200.0, 200.0)), frame.toPlace(glm::dvec2(-200.0, 200.0))
			};
			Fence fence(planet, true);
			fence.addGround(grounds.adds);
			fence.addChunk(0, border);
			PatchEdits both = grounds;
			both.adds.push_back({.ring = border, .blocked = false});
			fence.gather(both);
			PatchableMesh fenced(planet);
			fenced.applyPatch(both);
			fenced.refreshWidths();

			const auto wanted = geometry::globe::pathThrough(alone.view(), start, goal, kMoverRadiusMillimeters);
			const auto has = geometry::globe::pathThrough(fenced.view(), start, goal, kMoverRadiusMillimeters);
			if (wanted.reachable != has.reachable) {
				++unanswered;
				continue;
			}
			const double gap = std::abs(wanted.cost - has.cost) / 1000.0;
			most = std::max(most, gap);
			if (gap > 0.01 + 2.0 * kFenceOverlapMeters * static_cast<double>(wanted.points.size()) && different++ == 0) {
				char text[200];
				std::snprintf(
					text, sizeof text, "; first: layout %d, the second ground %.3f m east and %.3f m south, %.4f m and not %.4f m", layout, other.x,
					other.y, has.cost / 1000.0, wanted.cost / 1000.0
				);
				first = text;
			}
		}
		return {
			{.name = "a way past a corner of the fence is as long as without it",
			 .isPassed = different == 0 && unanswered == 0,
			 .detail = std::to_string(different) + " of " + std::to_string(kLayouts) + " differ, by " + std::to_string(most) + " m at most, and " +
					   std::to_string(unanswered) + " have a way in only one" + first}
		};
	}

} // namespace prototype
