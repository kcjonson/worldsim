#include "Checks.h"

#include <globe/Frame.h>
#include <nav/globe/NavFeed.h>
#include <nav/globe/NavOutlines.h>
#include <world/chunk/HoldKind.h>
#include <world/globe/ChunkLoader.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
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

		CheckResult compareColonists(
			const CountryMap& map, const Play& play, const std::vector<RouteReply>& answers, const std::vector<RouteReply>& wanted
		) {
			constexpr double kSameMeters = 0.01; // corners are rounded to millimetres
			std::size_t		 asked = 0;
			std::size_t		 routed = 0;
			std::size_t		 different = 0;
			double			 most = 0.0;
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
									  answers[at].goal == wanted[at].goal && gap <= kSameMeters;
				most = std::max(most, gap);
				if (!isSame && different++ == 0) {
					first = "; first: route " + std::to_string(route.id) + " of tick " + std::to_string(route.askedAt) + " from " +
							placeText(map, route.start) + " to " + placeText(map, route.goals.front()) + ", outcome " +
							std::to_string(static_cast<int>(answers[at].outcome)) + " and " + std::to_string(answers[at].lengthMeters) +
							" m, not " + std::to_string(static_cast<int>(wanted[at].outcome)) + " and " +
							std::to_string(wanted[at].lengthMeters) + " m";
				}
			}
			char text[160];
			std::snprintf(
				text, sizeof text, "%zu asked, %zu with a way, %zu different, lengths at most %.4f m apart", asked, routed, different, most
			);
			return {
				.name = "colonists' answers as with no sparse ground",
				.isPassed = different == 0 && answers.size() == wanted.size() && answers.size() == play.routes.size(),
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
		results.push_back(compareColonists(map, play, answers, settledAnswers(entryNamed("detailed"), map, play)));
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

} // namespace prototype
