#include "Checks.h"

#include "AnimalWays.h"
#include "FakeMesh.h"
#include "KnownSolids.h"
#include "Memory.h"
#include "Runner.h"
#include "Stage.h"
#include "WorkBook.h"

#include <globe/PathQuery.h>
#include <nav/globe/NavFeed.h>
#include <nav/globe/NavOutlines.h>
#include <world/chunk/HoldKind.h>
#include <world/globe/ChunkLoader.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <set>
#include <thread>
#include <tuple>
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

		constexpr double kSameMeters = 0.01; // corners are rounded to millimetres
		// Some 2 cm is seen. Trees left out of one of two meshes have shown as little as 9.
		constexpr double kMostByTightBends = 0.05;
		// The same where no walk is seen to cut one, but the longer way's mesh is shown to have the shorter way: 2.6 cm is seen.
		constexpr double kMostByBends = 0.03;
		// The most that the game's own search may miss, where its mesh is shown to have a shorter way than it gave: 76 cm is seen,
		// on the shore. And the most of all ways that it may do so in, or two in a small case: 4 in 1,819 is seen.
		constexpr double kMostBySearchBug = 1.0;
		constexpr double kMostShareBySearchBug = 0.01;
		// How much longer such a way may be there, walked bend by bend. Each bend adds a little: 16.4 cm is seen, over some 40.
		constexpr double kMostByLegs = 0.2;
		// Round the ends of Walls.h, sharp bends on an open plain: 5.7 cm is seen, and a wrong wall is metres.
		constexpr double kMostByTightWalls = 0.1;
		// How far apart every two states of Walls.h have to be.
		constexpr double kApartByWalls = 1.0;

		// A variant played with everything finished at every tick, so that nobody waits or stops.
		class Settled {
		  public:
			Settled(const VariantEntry& entry, const CountryMap& map, const Play& play, Kept keeps)
				: play(play),
				  stage(play, true),
				  active(play.chunksBefore.begin(), play.chunksBefore.end()),
				  variant(entry.make({.map = map, .play = play, .waits = waits, .keeps = keeps})) {
				variant->prepare();
			}

			std::vector<RouteReply> tick(Tick at) {
				Requests requests;
				stage.advance(at, requests);
				asked = requests.grounds;
				active.insert(requests.chunksIn.begin(), requests.chunksIn.end());
				for (const std::int32_t chunk : requests.chunksOut) {
					active.erase(chunk);
				}
				variant->beginStep(at, requests);
				variant->settle();
				for (const std::uint32_t route : requests.routes) {
					variant->askRoute(play.routes[route]);
				}
				variant->endStep();
				variant->settle();
				std::vector<RouteReply> answers;
				variant->takeAnswers(answers);
				return answers;
			}

			void letGoOfChunks() {
				Requests last;
				stage.advance(static_cast<Tick>(play.world.size()), last);
				stage.letGoOfChunks(last);
				variant->beginStep(static_cast<Step>(play.world.size()), last);
				variant->settle();
				variant->endStep();
				variant->settle();
			}

			const MeshVariant&				  mesh() const { return *variant; }
			const std::vector<std::uint32_t>& groundsAsked() const { return asked; } // in the last tick
			const std::set<std::int32_t>&	  activeChunks() const { return active; }

		  private:
			const Play&					 play;
			WaitClock					 waits;
			Stage						 stage;
			std::set<std::int32_t>		 active;
			std::unique_ptr<MeshVariant> variant;
			std::vector<std::uint32_t>	 asked;
		};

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

		// The detailed ground as the recorded country has it, in the game's own mesh: these asks' discs, all that is solid on them,
		// and their water.
		struct DetailedGround {
			MeshFacts	  facts;
			std::int64_t  outlines = 0;
			PatchableMesh mesh; // the game's own
		};
		DetailedGround detailedAlone(const CountryMap& map, const Play& play, const std::vector<std::uint32_t>& grounds, Tick upTo) {
			const Country&									 country = map.country();
			PatchEdits										 edits;
			std::unordered_set<const nav::globe::Obstacle*>	 solid;
			std::set<std::int32_t>							 chunks;
			std::vector<std::int32_t>						 stageOf(country.buildings.size(), -1);
			std::set<nav::globe::ObstacleKey>				 felled;
			for (const StructureAsk& ask : play.structures) {
				if (ask.askedAt > upTo) {
					continue;
				}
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
			for (const std::uint32_t id : grounds) {
				const GroundAsk& ask = play.grounds[id];
				edits.adds.push_back(ask.outline);
				chunks.insert(ask.chunks.begin(), ask.chunks.end());
				eachObstacleOn(map, ask, [&](const nav::globe::Obstacle& each) {
					if (!felled.contains(each.key) && solid.insert(&each).second) {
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
			fresh.refreshWidths();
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
			return {
				.facts = std::move(facts),
				.outlines = static_cast<std::int64_t>(edits.adds.size() + edits.doorAdds.size()),
				.mesh = std::move(fresh)
			};
		}

		// Metres of a route that lie on none of the ground asked for by then, looked at every quarter of a metre.
		double metersOffDetailed(const CountryMap& map, const Play& play, const RouteReply& answer, const std::vector<std::uint32_t>& asked) {
			constexpr double					 kStep = 0.25;
			constexpr double					 kRounding = 0.005; // a route may run along the very edge
			std::vector<std::vector<glm::dvec2>> grounds;
			for (const std::uint32_t id : asked) {
				std::vector<glm::dvec2>& ring = grounds.emplace_back();
				for (const Place& corner : play.grounds[id].outline.ring) {
					ring.push_back(map.frame().toMeters(corner));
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

		// One mesh's best way for a request, of a search from the start and one from the goal. The game's search can give a longer
		// way than there is, and then often only in one of the two directions. An answer is no third: it is one of the two over
		// again, and mostly the one from the goal.
		struct BothWays {
			std::optional<FoundWay> there;
			std::optional<FoundWay> back;

			const std::optional<FoundWay>& best() const {
				return there && (!back || there->lengthMeters <= back->lengthMeters) ? there : back;
			}
			bool agrees() const {
				return there.has_value() == back.has_value() && (!there || std::abs(there->lengthMeters - back->lengthMeters) <= kSameMeters);
			}
		};
		using SearchOn = std::function<std::optional<FoundWay>(const RouteRequest&, SearchWay)>; // one mesh
		std::optional<double> metersOf(const std::optional<FoundWay>& way) {
			return way ? std::optional(way->lengthMeters) : std::nullopt;
		}

		// The length on one mesh of a way that was found on another, each leg searched for alone, or nothing where one is closed.
		// A short straight leg hardly has rivals for the search to choose wrongly between, and it goes by the mesh's own widths. So
		// where this is less than what the mesh answered, the search is at fault and not the ground.
		std::optional<double> walkedOn(const SearchOn& mesh, const RouteRequest& route, const FoundWay& way) {
			double meters = 0.0;
			for (std::size_t at = 1; at < way.waypoints.size(); ++at) {
				RouteRequest leg = route;
				leg.start = way.waypoints[at - 1];
				leg.goals = {way.waypoints[at]};
				const auto found = mesh(leg, SearchWay::FromStart);
				if (!found) {
					return std::nullopt;
				}
				meters += found->lengthMeters;
			}
			return meters;
		}
		bool isSame(const std::optional<double>& one, const std::optional<double>& other) {
			return one.has_value() == other.has_value() && (!one || std::abs(*one - *other) <= kSameMeters);
		}
		std::optional<double> metersOf(const RouteReply& answer) {
			return answer.outcome == nav::RouteOutcome::Routed ? std::optional(answer.lengthMeters) : std::nullopt;
		}
		std::string metersText(const std::optional<double>& meters) {
			return meters ? std::to_string(*meters) + " m" : "no way";
		}

		// Holds one mesh's answers against another's.
		class Comparison {
		  public:
			Comparison(const CountryMap& map, const char* what)
				: map(map),
				  what(what) {}

			// `isTight` where one of the two walks cuts a corner (WalkCheck.h): then their lengths can differ by a little.
			void add(const RouteRequest& route, const SearchOn& tested, const SearchOn& other, bool isTight, double mostByTight = kMostByTightBends) {
				const auto bothOn = [&](const SearchOn& mesh) {
					return BothWays{.there = mesh(route, SearchWay::FromStart), .back = mesh(route, SearchWay::FromGoal)};
				};
				const BothWays hasWays = bothOn(tested);
				const BothWays wantedWays = bothOn(other);
				const auto	   has = metersOf(hasWays.best());
				const auto	   wanted = metersOf(wantedWays.best());
				if (!hasWays.agrees() || !wantedWays.agrees()) {
					faults.push_back(route.id);
				}
				if (isSame(has, wanted)) {
					addSame(wanted.has_value());
					return;
				}
				++asked;
				routed += wanted ? 1 : 0;
				// Never between a way and none.
				const double apart = has && wanted ? std::abs(*has - *wanted) : std::numeric_limits<double>::infinity();
				std::optional<double> walked;
				if (apart < kMostBySearchBug) {
					walked = *has < *wanted ? walkedOn(other, route, *hasWays.best()) : walkedOn(tested, route, *wantedWays.best());
				}
				const double byLegs = walked ? *walked - std::min(*has, *wanted) : std::numeric_limits<double>::infinity();
				if (apart < kMostByBends && byLegs < kMostByBends) {
					++bends;
					mostBends = std::max(mostBends, apart);
				} else if (byLegs < kMostByLegs && *walked < std::max(*has, *wanted)) {
					++excused;
					mostLegs = std::max(mostLegs, byLegs);
					most = std::max(most, apart);
					if (excused <= kListed) {
						excuses += "; route " + std::to_string(route.id) + " " + bothText(hasWays) + " against " + bothText(wantedWays) +
									", walked there " + metersText(walked);
					}
				} else if (isTight && apart < mostByTight) {
					++tight;
					mostTight = std::max(mostTight, apart);
				} else if (different++ < kListed) {
					list += "; route " + std::to_string(route.id) + " of tick " + std::to_string(route.askedAt) + " from " +
							placeText(map, route.start) + " to " + placeText(map, route.goals.front()) + ", " + metersText(has) + ", not " +
							metersText(wanted) + ", the shorter walked on the other's mesh " + metersText(walked) +
							(isTight ? ", and a walk cuts a corner" : "");
				}
			}

			void addSame(bool hasWay) {
				++asked;
				routed += hasWay ? 1 : 0;
			}

			CheckResult result() const {
				std::string detail = std::to_string(asked) + " asked, " + std::to_string(routed) + " with a way, " + std::to_string(different) +
									 " different" + list;
				if (!faults.empty()) {
					detail += "; search bug, there and back of one mesh disagree: " + std::to_string(faults.size()) + ", routes";
					for (std::size_t at = 0; at < std::min<std::size_t>(faults.size(), 12); ++at) {
						detail += " " + std::to_string(faults[at]);
					}
				}
				const bool isTooMany = excused > std::max<std::size_t>(2, static_cast<std::size_t>(kMostShareBySearchBug * static_cast<double>(routed)));
				if (excused > 0) {
					detail += "; search bug, the longer one's mesh has a shorter way than it gave: " + std::to_string(excused) +
							  (isTooMany ? ", TOO MANY," : "") + " different by up to " + std::to_string(most) + " m, longer leg by leg by up to " +
							  std::to_string(mostLegs) + " m" + excuses;
				}
				if (bends > 0) {
					detail += "; bends: " + std::to_string(bends) + " different by up to " + std::to_string(mostBends) + " m";
				}
				if (tight > 0) {
					detail += "; cut corners: " + std::to_string(tight) + " different by up to " + std::to_string(mostTight) + " m";
				}
				return {.name = what, .isPassed = different == 0 && !isTooMany, .detail = detail};
			}

		  private:
			static constexpr std::size_t kListed = 4;

			static std::string bothText(const BothWays& ways) { return metersText(metersOf(ways.there)) + " and back " + metersText(metersOf(ways.back)); }

			const CountryMap&		   map;
			const char*				   what;
			std::size_t				   asked = 0;
			std::size_t				   routed = 0;
			std::size_t				   different = 0;
			std::size_t				   excused = 0;
			std::size_t				   bends = 0;
			std::size_t				   tight = 0;
			double					   most = 0.0;
			double					   mostLegs = 0.0;
			double					   mostBends = 0.0;
			double					   mostTight = 0.0;
			std::vector<std::uint32_t> faults;
			std::string				   list;
			std::string				   excuses;
		};

		SearchOn searchOn(const MeshVariant& mesh, std::uint64_t version) {
			return [&mesh, version](const RouteRequest& route, SearchWay way) { return mesh.searchAgain(version, route, way); };
		}

		// Whether an answer is to the bit what a search made like it gives on the version it names, and if not, what is wrong.
		std::string notAsSearchedAgain(const RouteReply& answer, const RouteRequest& route, const MeshVariant& mesh) {
			const auto has = metersOf(answer);
			const auto again = metersOf(mesh.searchAgain(answer.version, route, SearchWay::AsAsked));
			if (has == again) {
				return "";
			}
			std::string text = metersText(has) + ", and searched again on the version it names " + metersText(again);
			if (has && again) {
				char apart[40];
				std::snprintf(apart, sizeof apart, ", %.3g m apart", *has - *again);
				text += apart;
			}
			return text;
		}

		// Plays by counted work, on every step's due results and no real time. `shake` puts pauses of up to so many
		// milliseconds after some steps, which mustn't change anything.
		struct Played {
			std::vector<std::tuple<Step, int, std::uint32_t, double>> log; // what landed or was answered at which step
			std::vector<std::string>								  faults;
			std::int64_t											  answered = 0;
			std::int64_t											  stale = 0; // that go through what the newest version has changed
			std::int64_t											  otherOnNewest = 0; // walls' crossings with another length on the newest version
			WorkSums												  work;
			std::map<std::uint32_t, std::pair<Step, Step>>			  crossings; // of those: asked first and answered
			std::vector<std::pair<Step, std::uint32_t>>				  structures; // landed when
			std::int64_t											  stops = 0;
			std::int64_t											  restarts = 0;	// searches begun again
			std::int64_t											  overtaken = 0; // answers on a version that wasn't the newest
			std::int64_t											  gaps = 0;		 // too narrow, that animals' ways go through
			std::string												  gapsList;
		};
		Played playCounted(
			MeshVariant& variant, bool changesInPlace, const CountryMap& map, const Play& play, const Budgets& budgets, bool isChecked,
			double shake, const char* part
		) {
			KnownSolids			 known(map, play);
			Played				 played;
			Stage				 stage(play, false);
			const Steps			 steps(play, budgets);
			const auto			 ticks = static_cast<Tick>(play.world.size());
			std::vector<int>	 landings(play.grounds.size(), 0);
			std::vector<bool>	 isAsked(play.grounds.size(), false);
			std::vector<int>	 replies(play.routes.size(), 0);
			std::set<std::uint32_t> awaiting;
			std::set<std::uint32_t> open;
			std::vector<std::uint64_t> askedOn(play.routes.size(), 0); // the version that was newest when each was asked, the last time
			std::vector<PatchRecord>   patches;
			std::vector<SliceRecord>   slices;
			const std::set<std::uint32_t> crossings(play.crossings.begin(), play.crossings.end());
			std::mt19937		 random(7);
			const auto			 wrong = [&](const std::string& what) {
				if (played.faults.size() < 5) {
					played.faults.push_back(what);
				}
			};
			variant.prepare();
			variant.takeLandings();
			known.groundsLanded(variant.groundsIn(), variant.version());
			Tick tick = 0;
			constexpr Step kDrain = 4000;
			Step		   drained = 0;
			const std::string began = "the mesh " + megabytes(variant.size().bytes) + " at the beginning";
			for (Step step = 0; tick < ticks || (drained < kDrain && !open.empty()); ++step) {
				Requests requests;
				for (; tick < std::min(ticks, steps.ticksUntil(step)); ++tick) {
					logMemory(part, tick, ticks, [&] { return began; });
					stage.advance(tick, requests);
				}
				if (requests.movers.empty()) {
					stage.advance(ticks, requests);
					drained += tick == ticks ? 1 : 0;
				}
				for (const std::uint32_t ground : requests.grounds) {
					isAsked[ground] = true;
				}
				for (const std::uint32_t structure : requests.structures) {
					known.structureAsked(structure, variant.version());
				}
				variant.beginStep(step, requests);
				bool hasGround = false;
				for (const Landing& landing : variant.takeLandings()) {
					played.log.emplace_back(step, static_cast<int>(landing.kind), landing.id, landing.isDropped ? 1.0 : 0.0);
					hasGround = hasGround || landing.kind != AskKind::Structure;
					if (landing.kind == AskKind::Structure) {
						played.structures.emplace_back(step, landing.id);
						known.structureLanded(landing.id, variant.version());
					}
					if (landing.kind == AskKind::Ground) {
						if (++landings[landing.id] > 1) {
							wrong("ground " + std::to_string(landing.id) + " landed twice");
						}
						if (!landing.isDropped) {
							stage.landed(landing.id);
						}
					}
				}
				known.groundsLanded(variant.groundsIn(), variant.version());
				const auto askRoute = [&](std::uint32_t route) {
					askedOn[route] = variant.version();
					variant.askRoute(play.routes[route]);
				};
				for (const std::uint32_t route : requests.routes) {
					open.insert(route);
					if (crossings.contains(route)) {
						played.crossings[route] = {step, kNever};
					}
					askRoute(route);
				}
				if (hasGround) {
					std::ranges::for_each(std::exchange(awaiting, {}), askRoute);
				}
				std::vector<RouteReply> answers;
				variant.takeAnswers(answers);
				for (const RouteReply& answer : answers) {
					if (answer.outcome == nav::RouteOutcome::AwaitingMesh) {
						awaiting.insert(answer.id);
						continue;
					}
					open.erase(answer.id);
					played.log.emplace_back(step, 10 + static_cast<int>(answer.outcome), answer.id, answer.lengthMeters);
					++played.answered;
					played.restarts += answer.restarts;
					const std::uint64_t newest = variant.version();
					played.overtaken += answer.version < newest ? 1 : 0;
					if (crossings.contains(answer.id)) {
						played.crossings[answer.id].second = step;
					}
					const std::string name = "route " + std::to_string(answer.id) + " at step " + std::to_string(step) + ": ";
					if (++replies[answer.id] > 1) {
						wrong(name + "answered twice");
					}
					// The length alone can't tell, where two versions have the same.
					if (changesInPlace ? answer.begunOn > answer.version : answer.begunOn != answer.version) {
						wrong(name + "its search began on version " + std::to_string(answer.begunOn) + ", and it names " + std::to_string(answer.version));
					}
					if (answer.version < askedOn[answer.id]) {
						wrong(name + "names a version from before it was asked");
					}
					if (!changesInPlace && answer.version > newest) {
						wrong(name + "names a version that hasn't landed");
					}
					if (!isChecked) {
						continue;
					}
					const RouteRequest& route = play.routes[answer.id];
					if (const std::string differs = notAsSearchedAgain(answer, route, variant); !differs.empty()) {
						wrong(name + differs);
					}
					if (answer.version < newest && crossings.contains(answer.id)) {
						played.otherOnNewest += isSame(metersOf(answer), metersOf(variant.searchAgain(newest, route, SearchWay::AsAsked))) ? 0 : 1;
					}
					if (answer.outcome != nav::RouteOutcome::Routed) {
						continue;
					}
					const auto walkOn = [&](std::uint64_t version) {
						return variant.walkPast(answer, route, version, known.nearWay(answer.waypoints, version));
					};
					const auto noteGaps = [&](const Walk& walk, const char* where) {
						for (const Gap& gap : walk.gaps) {
							++played.gaps;
							played.gapsList += "; " + name + textOf(gap, map) + where;
						}
					};
					const Walk walk = walkOn(answer.version);
					if (!walk.fault.empty()) {
						wrong(name + walk.fault);
					}
					noteGaps(walk, "");
					// Whoever asked sets out on the ground as it now is.
					if (answer.version < newest) {
						const Walk now = walkOn(newest);
						if (!now.fault.empty()) {
							++played.stale;
							wrong(name + "stale, on the newest version " + now.fault);
						}
						noteGaps(now, ", on the newest version");
					}
				}
				variant.endStep();
				for (PatchRecord& patch : variant.takePatches()) {
					patch.landedAt = step;
					patches.push_back(patch);
				}
				for (SliceRecord& slice : variant.takeSlices()) {
					slice.landedAt = step;
					slices.push_back(slice);
				}
				if (shake > 0.0 && random() % 8U == 0) {
					std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(shake * static_cast<double>(random() % 1000U) / 1000.0));
				}
			}
			variant.settle();
			for (const Landing& landing : variant.takeLandings()) {
				if (landing.kind == AskKind::Ground) {
					++landings[landing.id];
				} else if (landing.kind == AskKind::Structure) {
					known.structureLanded(landing.id, variant.version());
				}
			}
			known.groundsLanded(variant.groundsIn(), variant.version());
			if (const auto kept = variant.solidsKept()) {
				if (const CheckResult same = compareSolids("at the end ", *kept, known.all()); !same.isPassed) {
					wrong(same.name + ": " + same.detail);
				}
			}
			for (std::size_t ground = 0; ground < landings.size(); ++ground) {
				if (isAsked[ground] && landings[ground] != 1) {
					wrong("ground " + std::to_string(ground) + " landed " + std::to_string(landings[ground]) + " times");
				}
			}
			if (!open.empty()) {
				wrong(std::to_string(open.size()) + " routes had no answer 4,000 steps after the end, route " + std::to_string(*open.begin()) + " first");
			}
			played.work = sumWork(budgets, patches, slices);
			std::ranges::for_each(played.work.faults, wrong);
			played.stops = static_cast<std::int64_t>(stage.stops().size());
			return played;
		}

		std::string workText(const WorkSums& work) {
			const Counted& most = work.mostBegun;
			char		   shares[80];
			std::snprintf(shares, sizeof shares, "%.2f of the patches allowed and %.2f of the search", work.mostUnderWay, work.mostSearchUnderWay);
			return "the most begun in a step " + std::to_string(most.grounds) + " grounds, " + std::to_string(most.solids) + " solids, " +
				   std::to_string(most.removals) + " removals, " + std::to_string(most.chunks) + " chunks; the most under way " + shares;
		}

		CheckResult resultOf(const char* name, const std::vector<std::string>& faults, std::string detail) {
			for (const std::string& fault : faults) {
				detail += "; " + fault;
			}
			return {.name = name, .isPassed = faults.empty(), .detail = std::move(detail)};
		}

		// That every two states of the walls give their way lengths far enough apart, or a wrong version on an answer wouldn't
		// show. `lengths` has one list for each kind of traveller.
		CheckResult wallsTellVersionsApart(const CountryMap& map, const Play& play, const std::map<Traveller, std::vector<double>>& lengths) {
			CheckResult result{.name = "each state of the walls gives their way a length of its own", .isPassed = lengths.size() == 2};
			for (const auto& [who, all] : lengths) {
				double least = std::numeric_limits<double>::infinity();
				result.detail += who == Traveller::Colonist ? "colonists" : "; animals";
				for (std::size_t at = 0; at < all.size(); ++at) {
					char text[20];
					std::snprintf(text, sizeof text, " %.2f", all[at]);
					result.detail += text;
					for (std::size_t other = 0; other < at; ++other) {
						least = std::min(least, std::abs(all[at] - all[other]));
					}
				}
				result.detail += " m, the nearest two " + std::to_string(least) + " apart";
				result.isPassed = result.isPassed && all.size() == play.structures.size() + 1 && least >= kApartByWalls;
			}
			const auto		   chunkOf = [&](std::size_t wall) { return map.chunkAt(map.country().buildings[wall].middle); };
			const std::int32_t start = map.chunkAt(map.country().crossing.front());
			if (chunkOf(0) != start || chunkOf(1) == start) {
				result.isPassed = false;
				result.detail += "; one wall should be in the start's chunk and the other not";
			}
			return result;
		}

		// That walls did land before, during, and after searches for their way, the one far from the start too.
		CheckResult wallsMovedUnderSearches(const std::string& load, const Play& play, const Played& played) {
			std::int64_t				before = 0;
			std::int64_t				after = 0;
			std::array<std::int64_t, 2> during{};
			for (const auto& [route, steps] : played.crossings) {
				for (const auto& [step, id] : played.structures) {
					const auto wall = static_cast<std::size_t>(play.structures[id].building);
					before += step < steps.first ? 1 : 0;
					after += step > steps.second ? 1 : 0;
					during[wall] += step > steps.first && step <= steps.second ? 1 : 0;
				}
			}
			const std::int64_t noticed = played.restarts + played.overtaken;
			return {
				.name = load + "walls moved before, during, and after searches for their way",
				.isPassed = before > 0 && after > 0 && during[0] > 0 && during[1] > 0 && noticed > 0,
				.detail = std::to_string(played.crossings.size()) + " searches, " + std::to_string(before) + " moves before one, " +
						  std::to_string(during[0]) + " and " + std::to_string(during[1]) + " during, " + std::to_string(after) + " after; " +
						  std::to_string(played.restarts) + " restarts, " + std::to_string(played.overtaken) + " answers on an older version, " +
						  std::to_string(played.otherOnNewest) + " of them with another length on the newest"
			};
		}

	} // namespace

	std::vector<RouteReply> settledAnswers(const VariantEntry& entry, const CountryMap& map, const Play& play) {
		Settled					settled(entry, map, play, Kept::None);
		std::vector<RouteReply> all;
		for (Tick tick = 0; tick < play.world.size(); ++tick) {
			std::ranges::move(settled.tick(tick), std::back_inserter(all));
		}
		return all;
	}

	std::vector<CheckResult> checkSettled(const VariantEntry& entry, const CountryMap& map, const Play& play) {
		std::vector<CheckResult> results;
		Settled					 tested(entry, map, play, Kept::Newest);
		std::optional<Settled>	 detailed;
		std::optional<Settled>	 twin; // of the same ground in another way, for the animals
		if (entry.hasSparseGround) {
			detailed.emplace(variantNamed("detailed"), map, play, Kept::Newest);
			twin.emplace(variantNamed(entry.name == std::string("merged") ? "sparse" : "merged"), map, play, Kept::Newest);
		}
		std::optional<AnimalWays> ways;	 // for one that puts them together over two meshes
		std::optional<Settled>	  exact; // the same let off with nothing
		if (entry.waysWithin > 0.0) {
			ways.emplace(map, play, entry.waysWithin);
			if (entry.waysWithin > 1.0) {
				exact.emplace(variantNamed("separate-exact"), map, play, Kept::Newest);
			}
		}
		KnownSolids known(map, play);
		known.groundsLanded(tested.mesh().groundsIn(), tested.mesh().version());
		Comparison		 colonists(map, "colonists' answers as with no sparse ground");
		Comparison		 animals(map, "animals' answers as with one kind of ground");
		Comparison		 game(map, "colonists' ways as on the game's own mesh, at each comparison");
		std::string		 walkFault;
		std::string		 answerFault;
		std::size_t		 searchedAgain = 0;
		std::map<Traveller, std::vector<double>> wallLengths;
		const auto		 searchAgain = [&](const RouteReply& answer, const RouteRequest& route) {
			  ++searchedAgain;
			  if (const std::string differs = notAsSearchedAgain(answer, route, tested.mesh()); answerFault.empty() && !differs.empty()) {
				  answerFault = "route " + std::to_string(answer.id) + ": " + differs;
			  }
		};
		std::size_t		 tightWalks = 0;
		double			 nearest = kMoverRadiusMillimeters / 1000.0;
		double			 off = 0.0;
		std::size_t		 answered = 0;
		const auto		 ticks = static_cast<Tick>(play.world.size());
		// Fresh ones cost more than the play, so a long case has them twice.
		const Tick every = play.scenario.isSmoke ? 100 : ticks / 2;
		std::vector<std::uint32_t> grounds = play.groundsBefore;

		const auto compareMesh = [&](Tick tick) {
			const std::string when = "tick " + std::to_string(tick) + ", ";
			CheckResult		  facts = compareFacts("", map, tested.mesh().facts(), tested.mesh().factsMadeFresh());
			facts.name = when + "as made fresh";
			results.push_back(facts);
			const std::string wrong = tested.mesh().validate();
			results.push_back({.name = when + "sound, widths, doors, and labels too", .isPassed = wrong.empty(), .detail = wrong});
			if (const auto kept = tested.mesh().solidsKept()) {
				results.push_back(compareSolids(when, *kept, known.all()));
			}
		};
		constexpr std::uint32_t kRimWays = 150;
		std::mt19937			random(11);
		std::vector<RouteReply> lately; // colonists', since the last comparison
		const auto holds = [&] {
			std::string text;
			for (const auto& [name, each] : {std::pair{entry.name, &tested}, std::pair{"detailed", detailed ? &*detailed : nullptr},
											 std::pair{"the twin", twin ? &*twin : nullptr}, std::pair{"the exact one", exact ? &*exact : nullptr}}) {
				if (each != nullptr) {
					text += (text.empty() ? "" : ", ") + std::string(name) + " " + megabytes(each->mesh().size().bytes);
				}
			}
			return text;
		};
		for (Tick tick = 0; tick < ticks; ++tick) {
			logMemory("settled at every tick", tick, ticks, holds);
			for (const std::uint32_t structure : play.world[tick].structures) {
				known.structureAsked(structure, tested.mesh().version());
			}
			std::vector<RouteReply> answers = tested.tick(tick);
			answered += answers.size();
			for (const std::uint32_t structure : play.world[tick].structures) {
				known.structureLanded(structure, tested.mesh().version());
			}
			known.groundsLanded(tested.mesh().groundsIn(), tested.mesh().version());
			if (!play.crossings.empty() && (tick == 0 || !play.world[tick].structures.empty())) {
				for (const std::size_t each : {0U, 1U}) { // one of either traveller
					const RouteRequest& route = play.routes[play.crossings[each]];
					const auto			way = tested.mesh().searchAgain(tested.mesh().version(), route, SearchWay::AsAsked);
					wallLengths[route.who].push_back(metersOf(way).value_or(0.0));
				}
			}
			grounds.insert(grounds.end(), tested.groundsAsked().begin(), tested.groundsAsked().end());
			const std::vector<RouteReply> plain = detailed ? detailed->tick(tick) : std::vector<RouteReply>{};
			const std::vector<RouteReply> other = twin ? twin->tick(tick) : std::vector<RouteReply>{};
			const std::vector<RouteReply> best = exact ? exact->tick(tick) : std::vector<RouteReply>{};
			for (std::size_t at = 0; at < answers.size(); ++at) {
				const RouteReply&	answer = answers[at];
				const RouteRequest& route = play.routes[answer.id];
				const Walk walk = tested.mesh().walkPast(answer, route, answer.version, known.nearWay(answer.waypoints, answer.version));
				if (walkFault.empty() && !walk.fault.empty()) {
					walkFault = "route " + std::to_string(answer.id) + ": " + walk.fault;
				}
				tightWalks += walk.isTight ? 1 : 0;
				nearest = std::min(nearest, walk.nearestMeters);
				if (route.who == Traveller::Colonist) {
					searchAgain(answer, route);
					off += entry.keepsKindsApart || !entry.hasSparseGround ? metersOffDetailed(map, play, answer, grounds) : 0.0;
					if (entry.keepsKindsApart && detailed) {
						colonists.add(route, searchOn(tested.mesh(), answer.version), searchOn(detailed->mesh(), plain.at(at).version),
									  walk.isTight || detailed->mesh().walkOf(plain[at], route, plain[at].version).isTight);
					}
					lately.push_back(answer);
				} else if (ways) {
					searchAgain(answer, route);
					bool isThroughGap = false;
					if (answer.outcome == nav::RouteOutcome::Routed) {
						const RouteReply& merged = other.at(at);
						const Walk		  mergedWalk = tested.mesh().walkPast(merged, route, answer.version, known.nearWay(merged.waypoints, answer.version));
						const auto		  again = tested.mesh().searchAgain(answer.version, route, SearchWay::AsAsked);
						isThroughGap = ways->addGaps(
							route, again.value_or(FoundWay{.lengthMeters = answer.lengthMeters, .waypoints = answer.waypoints, .onSparse = {}}), walk, &mergedWalk
						);
					}
					ways->add(route, answer, exact ? best.at(at) : answer, other.at(at),
							  walk.isTight || twin->mesh().walkOf(other[at], route, other[at].version).isTight, isThroughGap,
							  searchOn(twin->mesh(), other[at].version),
							  {.solids = known, .version = answer.version, .activeChunks = tested.activeChunks()});
				} else if (twin) {
					// More searches only where there is something to settle: a hopeless one floods the mesh each time.
					if (const auto has = metersOf(answer); isSame(has, metersOf(other.at(at)))) {
						animals.addSame(has.has_value());
					} else {
						searchAgain(answer, route);
						animals.add(route, searchOn(tested.mesh(), answer.version), searchOn(twin->mesh(), other[at].version),
									walk.isTight || twin->mesh().walkOf(other[at], route, other[at].version).isTight,
									play.crossings.empty() ? kMostByTightBends : kMostByTightWalls);
					}
				}
			}
			if ((tick + 1) % every == 0 || tick + 1 == ticks) {
				compareMesh(tick);
				if (entry.keepsKindsApart) {
					// Asked of both now, whenever they were asked: the ground is another by this time.
					const DetailedGround alone = detailedAlone(map, play, tested.mesh().groundsIn(), tick);
					const std::size_t	 from = lately.size() > 60 ? lately.size() - 60 : 0;
					std::vector<RouteRequest> asked;
					for (std::size_t at = from; at < lately.size(); ++at) {
						asked.push_back(play.routes[lately[at].id]);
					}
					// Few colonists go by the edge of their ground, where the kinds meet: so also short ways along it.
					const std::vector<std::uint32_t> in = tested.mesh().groundsIn();
					for (std::uint32_t count = 0; count < kRimWays && !in.empty(); ++count) {
						const auto	 share = [&random] { return static_cast<double>(random()) * 0x1.0p-32; };
						const auto	 middle = map.frame().toMeters(play.grounds[in[random() % in.size()]].centre);
						const double angle = share() * 2.0 * std::numbers::pi;
						const auto	 spot = [&](double turn) {
							  return map.frame().toPlace(middle + glm::dvec2(std::cos(turn), std::sin(turn)) * (kGroundMeters - 5.0 * share()));
						};
						asked.push_back(
							{.id = static_cast<std::uint32_t>(play.routes.size()) + count,
							 .start = spot(angle),
							 .goals = {spot(angle + 0.1 + 0.4 * share())},
							 .askedAt = tick}
						);
					}
					for (const RouteRequest& route : asked) {
						const SearchOn onGames = [&](const RouteRequest& asks, SearchWay how) -> std::optional<FoundWay> {
							const bool isBackwards = how == SearchWay::FromGoal;
							auto	   way = geometry::globe::pathThrough(
								  alone.mesh.view(), isBackwards ? asks.goals.front() : asks.start, isBackwards ? asks.start : asks.goals.front(),
								  kMoverRadiusMillimeters
							  );
							return way.reachable ? std::optional(FoundWay{way.cost / 1000.0, std::move(way.points)}) : std::nullopt;
						};
						game.add(route, searchOn(tested.mesh(), tested.mesh().version()), onGames, false);
					}
					if (ways) {
						const auto		   on = [](const Settled& each) { return searchOn(each.mesh(), each.mesh().version()); };
						const Settled&	   strict = exact ? *exact : tested;
						const auto		   walk = [&](const RouteRequest& route, const FoundWay& way) {
							const std::uint64_t version = strict.mesh().version();
							const RouteReply	answer{
								   .id = route.id,
								   .outcome = nav::RouteOutcome::Routed,
								   .goal = 0,
								   .lengthMeters = way.lengthMeters,
								   .version = version,
								   .begunOn = version,
								   .waypoints = way.waypoints
							   };
							return strict.mesh().walkPast(answer, route, version, known.nearWay(way.waypoints, tested.mesh().version()));
						};
						ways->judge(
							tick,
							{.exact = on(strict), .merged = on(*twin), .detailed = on(*detailed), .walk = walk},
							{.detailed = alone.mesh,
							 .grounds = in,
							 .country = {.solids = known, .version = tested.mesh().version(), .activeChunks = tested.activeChunks()}}
						);
					}
				}
				lately.clear();
			}
		}
		results.push_back(
			{.name = "every request answered, every walk on its ground and touching nothing solid",
			 .isPassed = walkFault.empty() && off == 0.0 && answered == play.routes.size(),
			 .detail = std::to_string(answered) + " of " + std::to_string(play.routes.size()) + ", " + std::to_string(off) +
					   " m of colonists' off detailed ground, " + std::to_string(tightWalks) + " that cut a corner, the nearest at " +
					   std::to_string(nearest) + " m" + (walkFault.empty() ? "" : "; " + walkFault)}
		);
		results.push_back(
			{.name = "answers are to the bit what the same search gives again",
			 .isPassed = answerFault.empty(),
			 .detail = std::to_string(searchedAgain) + " searched again" + (answerFault.empty() ? "" : "; " + answerFault)}
		);
		if (!play.crossings.empty()) {
			results.push_back(wallsTellVersionsApart(map, play, wallLengths));
		}
		results.push_back(game.result());
		if (entry.hasSparseGround) {
			if (entry.keepsKindsApart) {
				results.push_back(colonists.result());
			}
			if (ways) {
				std::ranges::move(ways->results(), std::back_inserter(results));
			} else {
				results.push_back(animals.result());
			}
			// Else a twin that leaves something out would agree with itself about it.
			const auto groundsOf = [](const Settled& each) {
				std::vector<std::uint32_t> in = each.mesh().groundsIn();
				std::ranges::sort(in);
				return in;
			};
			const auto ours = groundsOf(tested);
			for (const auto& [other, name] : {std::pair{&*detailed, "detailed"}, std::pair{&*twin, "the twin"}}) {
				const auto				   theirs = groundsOf(*other);
				std::vector<std::uint32_t> apart;
				std::ranges::set_symmetric_difference(ours, theirs, std::back_inserter(apart));
				results.push_back(
					{.name = std::string("the same colonists' ground is in as in ") + name,
					 .isPassed = apart.empty(),
					 .detail = std::to_string(ours.size()) + " and " + std::to_string(theirs.size()) +
							   (apart.empty() ? "" : ", ground " + std::to_string(apart.front()) + " in one alone")}
				);
			}
		}

		tested.letGoOfChunks();
		compareMesh(ticks);
		const DetailedGround alone = detailedAlone(map, play, tested.mesh().groundsIn(), ticks);
		results.push_back(compareFacts("all chunks gone, as detailed ground alone in the game's own mesh", map, tested.mesh().facts(), alone.facts));
		const std::int64_t outlines = tested.mesh().size().outlines;
		results.push_back(
			{.name = "all chunks gone, nothing left of them",
			 .isPassed = outlines == alone.outlines,
			 .detail = std::to_string(outlines) + " outlines of " + std::to_string(alone.outlines)}
		);
		return results;
	}

	std::vector<CheckResult> checkUnsettled(const VariantEntry& entry, const CountryMap& map, const Play& play, const Budgets& budgets) {
		const std::string		 load = "under load, " + std::to_string(budgets.search) + " of search a step: ";
		std::vector<CheckResult> results;
		WaitClock				 waits;
		const auto make = [&](Kept keeps) {
			return entry.make({.map = map, .play = play, .waits = waits, .budgets = budgets, .keeps = keeps});
		};
		const auto	 first = make(Kept::Few);
		const Played played = playCounted(*first, entry.changesInPlace, map, play, budgets, true, 0.0, "under load, old versions kept");
		results.push_back(resultOf(
			(load + "each answer is exact on the version it names and open on the newest, and each ground lands once").c_str(), played.faults,
			std::to_string(played.answered) + " answers, " + std::to_string(played.stops) + " stops, " + std::to_string(played.restarts) +
				" restarts, " + std::to_string(played.overtaken) + " on an older version, " + std::to_string(played.stale) + " stale; " +
				workText(played.work)
		));
		if (entry.waysWithin > 0.0) {
			results.push_back(
				{.name = load + "no animal's way goes through a gap narrower than its walker",
				 .isPassed = played.gaps == 0,
				 .detail = std::to_string(played.gaps) + " gaps" + played.gapsList}
			);
		}
		if (!play.crossings.empty() && budgets.search < Budgets::ofPlay().search) {
			results.push_back(wallsMovedUnderSearches(load, play, played));
		}
		results.push_back(compareFacts((load + "the mesh as made fresh").c_str(), map, first->facts(), first->factsMadeFresh()));
		const std::string wrong = first->validate();
		results.push_back({.name = load + "the mesh is sound", .isPassed = wrong.empty(), .detail = wrong});

		const auto		  second = make(Kept::None);
		const Played	  shaken = playCounted(*second, entry.changesInPlace, map, play, budgets, false, 16.0, "under load, shaken, no old versions kept");
		const std::size_t same = static_cast<std::size_t>(std::ranges::mismatch(played.log, shaken.log).in1 - played.log.begin());
		CheckResult		  steady{
				  .name = load + "the same lands at the same steps however fast it runs",
				  .isPassed = played.log == shaken.log,
				  .detail = std::to_string(played.log.size()) + " landings and answers"
		  };
		if (!steady.isPassed) {
			steady.detail += ", the first that differs is number " + std::to_string(same) +
							 (same < played.log.size() ? " at step " + std::to_string(std::get<0>(played.log[same])) : "");
		}
		results.push_back(steady);
		return results;
	}

	std::vector<CheckResult> checkInterface(const CountryMap& map, const Play& play) {
		// Little enough that both areas want all of it at once, and that trees are left for a later batch.
		Budgets budgets = Budgets::ofPlay();
		budgets.grounds = 1;
		budgets.solids = 8;
		budgets.removals = 4;
		WaitClock				 waits;
		FakeMesh				 fake({.map = map, .play = play, .waits = waits, .budgets = budgets});
		const Played			 played = playCounted(fake, false, map, play, budgets, false, 0.0, "the interface check");
		const FakeMesh::Seen&	 seen = fake.seen();
		std::vector<CheckResult> results;
		results.push_back(resultOf(
			"every ask lands once and every route is answered once", played.faults,
			std::to_string(seen.landed) + " batches, " + std::to_string(played.answered) + " answers; " + workText(played.work)
		));
		const auto atLeast = [&](const char* name, std::int64_t has, std::int64_t wanted) {
			results.push_back({.name = name, .isPassed = has >= wanted, .detail = std::to_string(has)});
		};
		results.push_back(
			{.name = "walls and felled trees only in batches of their own area", .isPassed = seen.strays == 0, .detail = std::to_string(seen.strays) + " strays"}
		);
		if (!play.crossings.empty()) {
			// The one with trees to fell, and too little ground for the rest.
			atLeast("felled trees taken out", seen.removals, 1);
			return results;
		}
		atLeast("batches out at once", seen.mostOut, 3);
		atLeast("batches out at once in one area", seen.mostOutInArea, 2);
		atLeast("areas with a batch out at once", seen.mostAreas, 2);
		atLeast("batches that landed before an older one", seen.landedEarly, 1);
		atLeast("batches that rested on one still out", seen.rested, 1);
		atLeast("answers on a version older than the newest", seen.oldAnswers, 1);
		const std::string wrong = fake.validate();
		results.push_back({.name = "what landed is what the queue says is in", .isPassed = wrong.empty(), .detail = wrong});

		const VariantEntry entry{
			"fake", "", false, true, false, [](const VariantArgs& args) -> std::unique_ptr<MeshVariant> { return std::make_unique<FakeMesh>(args); }
		};
		const Row  row = prototype::play(entry, map, play, {.budgets = budgets}, {});
		const auto number = [&row](const char* name) {
			return std::ranges::find_if(row, [name](const auto& each) { return each.first == name; })->second;
		};
		results.push_back(
			{.name = "a timed run of it loses nothing",
			 .isPassed = number("grounds_never_in") == "0" && number("colonist_never") == "0" && number("animal_never") == "0" &&
						 number("misses") == "0" && number("patches") != "0" && number("rule_faults") == "0" &&
						 std::stod(number("old_versions_peak_mb")) >= 1.0,
			 .detail = number("patches") + " patches, " + number("rule_faults") + " outside the rules, " + number("old_versions_peak_mb") + " MB made up for old versions"}
		);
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
		RingBook	  rings;
		Stage		  stage(play, true);
		std::size_t	  waiting = 0;
		std::size_t	  mostWaiting = 0;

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
		for (Tick tick = 0; tick <= play.world.size(); ++tick) {
			Requests requests;
			if (tick == 0) {
				for (const std::uint32_t ground : play.groundsBefore) {
					if (play.grounds[ground].mover >= 0) {
						requests.grounds.push_back(ground);
						requests.movers.push_back(play.grounds[ground].centre);
					}
				}
			} else {
				stage.advance(tick - 1, requests);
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
			const Batch batch = asks.gather(
				{.grounds = 1,
				 .solids = 32,
				 .removals = 128,
				 .holdGrounds = isHeld,
				 .isCovered = [&](const GroundAsk& ask) { return ourMesh.groundCovers(ask.outline.ring); },
				 .coverVersion = ourMesh.epoch()}
			);
			PatchEdits ours;
			rings.appendEdits(batch, ours);
			waiting += requests.grounds.size();
			waiting -= std::min(waiting, batch.grounds.size() + batch.done.size());
			mostWaiting = std::max(mostWaiting, waiting);
			feed.landed(itsMesh.applyPatch(its));
			rings.landed(batch, ourMesh.applyPatch(ours));
			if (batch.token != 0) {
				asks.landed(batch.token);
			}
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
			.detail = std::to_string(patches) + " patches of " + std::to_string(outlines) + " outlines in all, at most " + std::to_string(mostWaiting) +
					  " grounds waiting"
		};
	}

} // namespace prototype
