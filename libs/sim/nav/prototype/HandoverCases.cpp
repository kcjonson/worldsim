#include "HandoverCases.h"

#include "JoinedSearch.h"
#include "KindMesh.h"
#include "KindSearch.h"
#include "Seam.h"
#include "SeparateMesh.h"
#include "Solids.h"
#include "WalkCheck.h"

#include <globe/Frame.h>
#include <globe/Spots.h>
#include <nav/NavInputBuilder.h>
#include <nav/RouteQueue.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace prototype {

	using geometry::globe::Frame;
	using geometry::globe::KindMesh;
	using geometry::globe::NavOutline;
	using geometry::globe::PatchEdits;
	using geometry::globe::PatchReport;
	using geometry::globe::PlainVector3;
	using geometry::globe::Place;
	using geometry::globe::Planet;
	using geometry::globe::SpaceBox;

	namespace {

		constexpr std::int64_t kPlacedProvenance = -2;
		constexpr double	   kSameMeters = 0.05;
		constexpr double	   kWithin = 1.1;

		using Corners = std::vector<glm::dvec2>; // metres east and south

		Corners box(const glm::dvec2& low, const glm::dvec2& high) {
			return {low, {high.x, low.y}, high, {low.x, high.y}};
		}

		// Both meshes with their seam, and one mesh with all that is in either.
		class Field {
		  public:
			Field()
				: frame(planet, placeToward(planet, glm::dvec3(1.0, 0.0, 0.0))),
				  sparse(planet),
				  detailed(planet),
				  one(planet),
				  solids(planet) {}

			NavOutline ground(const Corners& corners) const { return outline(corners, false, nav::kProvenanceBorder); }
			NavOutline water(const Corners& corners) const { return outline(corners, true, nav::kProvenanceWater); }
			NavOutline tree(const Corners& corners) const { return outline(corners, true, kPlacedProvenance); }

			bool isCrossed(const JoinedSearch& search, const GroundChanges& changes) const { return search.isCrossedBy(changes, planet); }

			// Puts them in a mesh and makes the seam anew there. Returns what changed.
			GroundChanges put(Layer layer, const std::vector<NavOutline>& outlines) {
				PatchEdits edits;
				edits.adds = outlines;
				GroundChanges		   changes;
				std::vector<SpaceBox>& changed = changes.on[layer];
				seam.takeMoved();
				KindMesh&			   mesh = layer == kDetailed ? detailed : sparse;
				const PatchReport	   patched = mesh.applyPatch(edits);
				const PatchReport	   widths = mesh.refreshWidths();
				if (patched.added.size() != outlines.size() || one.applyPatch(edits).added.size() != outlines.size()) {
					throw std::logic_error("a made-up outline was refused");
				}
				one.refreshWidths();
				for (const PatchReport* report : {&patched, &widths}) {
					changed.insert(changed.end(), report->changedGround.begin(), report->changedGround.end());
				}
				if (layer == kDetailed) {
					Batch batch;
					for (const NavOutline& each : outlines) {
						kept.push_back(each);
						batch.adds.push_back({.id = nextOutline++, .outline = &kept.back()});
					}
					std::vector<SpaceBox> solidsChanged;
					solids.apply(batch, solidsChanged);
					for (const SpaceBox& each : solidsChanged) {
						changed.push_back(each.grown(kMoverRadiusMillimeters + 100));
					}
				}
				for (const SpaceBox& each : changed) {
					seam.note(each);
				}
				seam.refresh(meshes(), {});
				moved = seam.takeMoved();
				++version;
				return changes;
			}

			TwoMeshes	 meshes() const { return {.sparse = sparse, .detailed = detailed, .solids = solids}; }
			JoinedGround ground() const { return {.version = version, .meshes = meshes(), .seam = seam, .belief = {}}; }
			Place		 at(const glm::dvec2& meters) const { return frame.toPlace(meters); }

			JoinedSearch searchFor(const glm::dvec2& start, const glm::dvec2& goal) const {
				return JoinedSearch(
					{.start = at(start), .goal = at(goal), .radiusMillimeters = kMoverRadiusMillimeters, .within = SeparateOptions{}.within}
				);
			}
			void finish(JoinedSearch& search) const {
				while (!search.isEnded()) {
					search.step(ground(), nav::kRouteWorkPerSlice);
				}
			}
			std::optional<FoundWay> wayOnOne(const glm::dvec2& start, const glm::dvec2& goal) const {
				auto found = pathThrough(one.view(), at(start), at(goal), kMoverRadiusMillimeters);
				return found.reachable ? std::optional(FoundWay{.lengthMeters = found.cost / 1000.0, .waypoints = std::move(found.points), .onSparse = {}})
									   : std::nullopt;
			}
			std::optional<double> metersOnOne(const glm::dvec2& start, const glm::dvec2& goal) const {
				const auto found = wayOnOne(start, goal);
				return found ? std::optional(found->lengthMeters) : std::nullopt;
			}

			std::size_t gatesWithin(double meters, const glm::dvec2& of) const {
				std::size_t count = 0;
				seam.each([&](const Gate& gate) { count += glm::length(frame.toMeters(gate.place) - of) < meters ? 1 : 0; });
				return count;
			}
			std::size_t detailedWaterCount() const {
				std::size_t count = 0;
				for (std::size_t at = 0; at < detailed.triangles().size(); ++at) {
					count += detailed.triangleLive(static_cast<std::int32_t>(at)) && detailed.triangles()[at].faceBlocker == nav::kProvenanceWater ? 1 : 0;
				}
				return count;
			}
			std::size_t gateCount() const { return seam.gateCount(); }
			// The gates that came or went as something was last put in.
			const std::vector<PlainVector3>& gatesMoved() const { return moved; }

			std::vector<Gap> gapsOn(const std::vector<Place>& way) const {
				std::vector<const NavOutline*> trees;
				for (const NavOutline& each : kept) {
					if (each.blocked && each.provenanceId != nav::kProvenanceWater) {
						trees.push_back(&each);
					}
				}
				return prototype::gapsOn(sparse, detailed, trees, way, kMoverRadiusMillimeters);
			}

			double nearestTo(const glm::dvec2& spot, const std::vector<Place>& way) const {
				double least = std::numeric_limits<double>::infinity();
				for (std::size_t at = 1; at < way.size(); ++at) {
					const glm::dvec2 from = frame.toMeters(way[at - 1]);
					const glm::dvec2 leg = frame.toMeters(way[at]) - from;
					const double	 share = glm::clamp(glm::dot(spot - from, leg) / glm::dot(leg, leg), 0.0, 1.0);
					least = std::min(least, glm::length(from + leg * share - spot));
				}
				return least;
			}

		  private:
			NavOutline outline(const Corners& corners, bool isBlocked, std::int64_t provenance) const {
				NavOutline made{.ring = {}, .blocked = isBlocked, .provenanceId = provenance};
				for (const glm::dvec2& corner : corners) {
					made.ring.push_back(at(corner));
				}
				return made;
			}

			Planet				   planet{6'371'000'000};
			Frame				   frame;
			KindMesh			   sparse;
			KindMesh			   detailed;
			KindMesh			   one;
			Solids				   solids;
			Seam				   seam{kMoverRadiusMillimeters};
			std::deque<NavOutline> kept; // that the solids point at
			OutlineId			   nextOutline = 1;
			std::vector<PlainVector3> moved;
			std::uint64_t		   version = 1;
		};

		std::optional<double> metersOf(const JoinedSearch& search) {
			return search.waypoints().empty() ? std::nullopt : std::optional(search.lengthMeters());
		}
		std::string text(const std::optional<double>& meters) {
			return meters ? std::to_string(*meters) + " m" : "no way";
		}

		// That there is a way where one mesh has one, no shorter, and no longer than it is let off with and so many metres. And that it
		// goes through no gap too narrow but what one mesh's goes through too, and only where that is to be seen.
		CheckResult likeOnOne(
			const char* name, const Field& field, const glm::dvec2& start, const glm::dvec2& goal, double over, bool isThroughGapOfBoth = false
		) {
			JoinedSearch search = field.searchFor(start, goal);
			field.finish(search);
			const auto has = metersOf(search);
			const auto onOne = field.wayOnOne(start, goal);
			const auto wanted = onOne ? std::optional(onOne->lengthMeters) : std::nullopt;
			const bool isRight = has.has_value() == wanted.has_value() &&
								 (!has || (*has > *wanted - kSameMeters && *has < kWithin * *wanted + over + kSameMeters));
			const std::vector<Gap> gaps = field.gapsOn(search.waypoints());
			const std::vector<Gap> gapsOnOne = onOne ? field.gapsOn(onOne->waypoints) : std::vector<Gap>{};
			const auto			   shared = static_cast<std::size_t>(std::ranges::count_if(gaps, [&](const Gap& each) {
				return std::ranges::find(gapsOnOne, each.between, &Gap::between) != gapsOnOne.end();
			}));
			return {
				.name = name,
				.isPassed = isRight && shared == gaps.size() && (shared > 0) == isThroughGapOfBoth,
				.detail = text(has) + ", and on one mesh " + text(wanted) + ", " + std::to_string(field.gateCount()) + " gates" +
						  (gaps.empty() ? ""
										: ", through " + std::to_string(gaps.size()) + " gaps, the first " + text(gaps.front().meters) + ", and " +
											  std::to_string(shared) + " of them one mesh's too")
			};
		}

		// The goal is between the edge of detailed ground and a log 40 cm in from it, with a post by each end of the log that sticks out
		// past the edge, and a slit between them that joins the two sides. The log is in the straight way. On the detailed mesh he can't
		// leave there, and there is no gate: the links of the edge are too short for one. Over sparse ground he steps straight out.
		//
		// Undo in JoinedSearch::isShutIn: `&& (at(node).on[kSparse] < 0 || !comesByRim(...))`.
		CheckResult goalBehindLog() {
			Field field;
			field.put(kSparse, {field.ground(box({-60.0, -60.0}, {60.0, 60.0}))});
			constexpr int	 kLinks = 44;
			constexpr double kLink = 0.28;
			Corners			 rim{{-20.0, 20.0}, {-20.0, -20.0}};
			for (int link = 0; link <= kLinks; ++link) {
				// Not quite straight, so that they stay links of their own.
				rim.emplace_back((link - kLinks / 2) * kLink, link % 2 == 0 ? -20.0 : -20.02);
			}
			rim.emplace_back(20.0, -20.0);
			rim.emplace_back(20.0, 20.0);
			field.put(
				kDetailed,
				{field.ground(rim),
				 field.tree(box({-3.0, -19.6}, {3.0, -18.6})),
				 field.tree(box({-3.4, -20.6}, {-3.15, -18.6})),
				 field.tree(box({3.15, -20.6}, {3.4, -18.6}))}
			);
			// The nearest gates may be past the short links, on either side of it.
			return likeOnOne("a goal between the edge and a log can be got to over sparse ground", field, {0.0, -10.0}, {0.0, -19.94}, 8.0);
		}

		// Old detailed ground runs round three sides of a hollow, and sparse ground comes into the hollow while a search that has its
		// gates is under way. That is nowhere near what its legs read. The way across is less than half as long.
		//
		// Undo in JoinedSearch::hasTaken: `isWithinReach(spot) ||`.
		CheckResult chunkUnderSearch() {
			const glm::dvec2 start(-20.0, 0.0);
			const glm::dvec2 goal(10.0, 60.0);
			Field			 field;
			field.put(kSparse, {field.ground(box({-30.0, -10.0}, {5.0, 10.0}))});
			field.put(
				kDetailed,
				{field.ground({{0.0, -5.0}, {80.0, -5.0}, {80.0, 65.0}, {0.0, 65.0}, {0.0, 55.0}, {70.0, 55.0}, {70.0, 5.0}, {0.0, 5.0}})}
			);
			JoinedSearch old = field.searchFor(start, goal);
			field.finish(old);
			JoinedSearch search = field.searchFor(start, goal);
			search.step(field.ground(), 1); // it begins, and takes in the gates
			const bool wasDone = search.isDone();

			const GroundChanges changes = field.put(kSparse, {field.ground(box({20.0, 0.0}, {60.0, 60.0}))});
			const bool			isHeard = search.hasRead(changes) || search.hasTaken(field.gatesMoved());
			if (isHeard) {
				search.restart();
			}
			field.finish(search);
			JoinedSearch fresh = field.searchFor(start, goal);
			field.finish(fresh);
			const auto before = metersOf(old);
			const auto now = metersOf(fresh);
			return {
				.name = "a search hears of a chunk that comes where it took its gates",
				.isPassed = !wasDone && isHeard && before && now && *now < 0.75 * *before && search.waypoints() == fresh.waypoints(),
				.detail = std::string(isHeard ? "heard" : "not heard") + (wasDone ? ", but it was done before" : "") + ", " +
						  text(metersOf(search)) + ", a fresh one " + text(now) + ", and before the chunk came " + text(before)
			};
		}

		// A leg goes round three sides of a hollow over sparse ground, and more comes into the hollow while it is searched for. There is
		// no gate to hear of it by. The way across is a third as long.
		//
		// Undo in JoinedSearch::hasRead: what it does for the sparse mesh.
		CheckResult chunkUnderLeg() {
			const glm::dvec2 start(-25.0, 55.0);
			const glm::dvec2 goal(25.0, 55.0);
			Field			 field;
			field.put(
				kSparse,
				{field.ground({{-30.0, -10.0}, {30.0, -10.0}, {30.0, 60.0}, {20.0, 60.0}, {20.0, 0.0}, {-20.0, 0.0}, {-20.0, 60.0}, {-30.0, 60.0}})}
			);
			JoinedSearch old = field.searchFor(start, goal);
			field.finish(old);
			JoinedSearch search = field.searchFor(start, goal);
			while (search.expansions() == 0 && search.takeTally().legs == 0) {
				search.step(field.ground(), 1);
			}
			search.step(field.ground(), 2);
			const bool			wasDone = search.isDone();
			const GroundChanges changes = field.put(kSparse, {field.ground(box({-20.0, 0.0}, {20.0, 60.0}))});
			const bool			isHeard = search.hasRead(changes);
			const bool			isByGates = search.hasTaken(field.gatesMoved());
			if (isHeard) {
				search.restart();
			}
			field.finish(search);
			JoinedSearch fresh = field.searchFor(start, goal);
			field.finish(fresh);
			const auto before = metersOf(old);
			const auto now = metersOf(fresh);
			return {
				.name = "a search hears of a chunk that comes where its leg has read",
				.isPassed = !wasDone && isHeard && !isByGates && before && now && *now < 0.5 * *before && search.waypoints() == fresh.waypoints(),
				.detail = std::string(isHeard ? "heard" : "not heard") + (wasDone ? ", but it was done before" : "") +
						  (isByGates ? ", and by its gates too" : "") + ", " + text(metersOf(search)) + ", a fresh one " + text(now) +
						  ", and before the chunk came " + text(before)
			};
		}

		// Its answer is settled, and it still pays for its work while ground comes far from all it has read.
		//
		// Undo in JoinedSearch::doneOn: `state.doneOn`, for the version it saw last.
		CheckResult settledBeforeChange() {
			Field field;
			field.put(kSparse, {field.ground(box({-60.0, -10.0}, {-40.0, 10.0})), field.ground(box({40.0, -10.0}, {60.0, 10.0}))});
			JoinedSearch search = field.searchFor({-50.0, 0.0}, {50.0, 0.0});
			search.step(field.ground(), 1);
			const bool			isPaying = search.isDone() && !search.isEnded();
			const std::uint64_t settledOn = field.ground().version;
			const GroundChanges changes = field.put(kSparse, {field.ground(box({-10.0, 400.0}, {10.0, 420.0}))});
			const bool			isHeard = search.hasRead(changes);
			field.finish(search);
			return {
				.name = "an answer names the version that settled it, and not one that came as it paid for its work",
				.isPassed = isPaying && !isHeard && search.doneOn() == settledOn && search.doneOn() < field.ground().version,
				.detail = std::string(isPaying ? "paying" : "not paying") + (isHeard ? ", and it was in its way" : "") + ", names " +
						  std::to_string(search.doneOn()) + ", settled on " + std::to_string(settledOn) + " of " +
						  std::to_string(field.ground().version)
			};
		}

		// Its answer waits to be taken while ground comes far from its way, and then a tree across it.
		//
		// Undo in JoinedSearch::isCrossedBy: what it does for an answer with a way.
		CheckResult treeAcrossAnswer() {
			const glm::dvec2 start(-15.0, 0.0);
			const glm::dvec2 goal(15.0, 0.0);
			Field			 field;
			field.put(kSparse, {field.ground(box({-60.0, -60.0}, {60.0, 60.0}))});
			field.put(kDetailed, {field.ground(box({-20.0, -20.0}, {20.0, 20.0}))});
			JoinedSearch search = field.searchFor(start, goal);
			field.finish(search);
			const auto	 before = metersOf(search);
			const bool	 isFarHeard = field.isCrossed(search, field.put(kSparse, {field.ground(box({-10.0, 400.0}, {10.0, 420.0}))}));
			const bool	 isCrossed = field.isCrossed(search, field.put(kDetailed, {field.tree(box({-1.0, -4.0}, {1.0, 4.0}))}));
			JoinedSearch fresh = field.searchFor(start, goal);
			field.finish(fresh);
			const auto now = metersOf(fresh);
			return {
				.name = "an answer hears of a tree that comes across its way, and not of ground far off",
				.isPassed = !isFarHeard && isCrossed && before && now && *now > *before + 0.5,
				.detail = std::string(isCrossed ? "heard" : "not heard") + (isFarHeard ? ", and of the ground far off too" : "") + ", " +
						  text(before) + ", and round the tree " + text(now)
			};
		}

		// Of the check itself: a comb over a log is 30 cm off it at one tooth and 50 at the other, and a second comb has 50 cm between
		// its own teeth. A way goes through the wider place by the log, and one between the teeth.
		//
		// Undo in gapsOn: one line for each two solids, the shortest, and none for one with itself.
		CheckResult everyGapOfTwo() {
			Field field;
			field.put(kSparse, {field.ground(box({-30.0, -30.0}, {30.0, 30.0}))});
			field.put(
				kDetailed,
				{field.ground(box({-20.0, -20.0}, {20.0, 20.0})),
				 field.tree(box({-5.0, 0.0}, {5.0, 1.0})),
				 field.tree({{-4.0, 1.3}, {-3.0, 1.3}, {-3.0, 4.0}, {3.0, 4.0}, {3.0, 1.5}, {4.0, 1.5}, {4.0, 5.0}, {-4.0, 5.0}}),
				 field.tree({{10.0, 0.0}, {11.0, 0.0}, {10.9, 3.0}, {11.6, 3.0}, {11.5, 0.0}, {12.5, 0.0}, {12.5, 4.0}, {10.0, 4.0}})}
			);
			const std::vector<Gap> byLog = field.gapsOn({field.at({2.0, 1.25}), field.at({5.5, 1.25})});
			const std::vector<Gap> between = field.gapsOn({field.at({11.25, -2.0}), field.at({11.25, 2.0})});
			return {
				.name = "the check finds the wider of two gaps between the same two, and one between the teeth of one",
				.isPassed = byLog.size() == 1 && between.size() == 1 && std::abs(byLog.front().meters - 0.5) < 0.01 &&
							std::abs(between.front().meters - 0.5) < 0.01,
				.detail = std::to_string(byLog.size()) + " and " + std::to_string(between.size())
			};
		}

		// The way on goes by the left end of a wall, which looks shorter and leads into a corner, or by the right one.
		//
		// Undo in SeparateMesh.h: `within = 1.1`, for 2.
		CheckResult pastCorner() {
			Field field;
			field.put(kSparse, {field.ground(box({-30.0, -20.0}, {30.0, 40.0}))});
			field.put(
				kDetailed,
				{field.tree(box({-3.0, 10.0}, {4.0, 10.5})), field.tree(box({0.0, 10.55}, {0.5, 13.95})), field.tree(box({-7.0, 14.0}, {0.5, 14.5}))}
			);
			return likeOnOne("a way that looks shorter and isn't is no longer than it is let off with", field, {0.0, 0.0}, {0.0, 20.0}, 0.0);
		}

		// Trees stand all over a small piece of detailed ground and out past its edge on every side, 40 cm apart. It has no gate, and
		// the way is round the lot over sparse ground, which knows of no tree.
		//
		// Undo in Seam::makeNext: the `put` with `turnsRound`.
		CheckResult roundThicket() {
			Field field;
			field.put(kSparse, {field.ground(box({-60.0, -60.0}, {80.0, 60.0}))});
			std::vector<NavOutline>						 outlines{field.ground(box({0.0, -10.0}, {20.0, 10.0}))};
			const std::vector<std::pair<double, double>> columns{{-4.0, 5.2}, {5.6, 14.4}, {14.8, 24.0}};
			const std::vector<std::pair<double, double>> rows{{-14.0, -5.0}, {-4.6, 4.6}, {5.0, 14.0}};
			for (const auto& [west, east] : columns) {
				for (const auto& [north, south] : rows) {
					outlines.push_back(field.tree(box({west, north}, {east, south})));
				}
			}
			field.put(kDetailed, outlines);
			return likeOnOne("a way goes round a shut thicket that sticks out past the edge", field, {10.0, -30.0}, {10.0, 30.0}, 0.0);
		}

		// The goal is 5 cm off a long wall that sticks out of detailed ground, and the way there goes round an end of it. That near he
		// may be to the wall only by the goal.
		//
		// Undo for the goal by an end of the wall, in Solids.cpp's piecesOf: `.isBy = {true, true}`, and the way cuts the corner at the
		// other end. For the one by its middle, in JoinedSearch::begin: `addStepOff(ground, kGoal)`, and there is no way.
		CheckResult alongWall(const char* name, const glm::dvec2& start, const glm::dvec2& goal, const glm::dvec2& corner) {
			constexpr double kNearest = kMoverRadiusMillimeters / 1000.0 - 0.01;
			Field			 field;
			field.put(kSparse, {field.ground(box({-60.0, -60.0}, {80.0, 60.0}))});
			field.put(kDetailed, {field.ground(box({4.0, 0.15}, {16.0, 10.0})), field.tree(box({0.0, 0.0}, {20.0, 0.3}))});
			CheckResult	 result = likeOnOne(name, field, start, goal, 0.6);
			JoinedSearch search = field.searchFor(start, goal);
			field.finish(search);
			const double nearest = field.nearestTo(corner, search.waypoints());
			result.isPassed = result.isPassed && !search.waypoints().empty() && nearest >= kNearest;
			result.detail += ", " + std::to_string(nearest) + " m from the corner";
			return result;
		}

		// The one link of the edge there is ground on both sides of has a pond by its middle. Nothing solid is near it, so there is no place
		// to turn either, and the goal is behind a wall that only a leg over detailed ground goes round.
		//
		// Undo in Seam.cpp: all of `kTries` but the first.
		CheckResult pondByMiddle() {
			Field							 field;
			const NavOutline				 pond = field.water(box({0.1, -0.2}, {0.5, 0.2}));
			const std::vector<NavOutline> waters{
				field.water(box({-10.0, -31.0}, {10.0, -1.9})), field.water(box({-10.0, 1.9}, {10.0, 31.0})), pond
			};
			std::vector<NavOutline> sparse = waters;
			sparse.insert(sparse.begin(), field.ground(box({-40.0, -30.0}, {40.0, 30.0})));
			field.put(kSparse, sparse);
			std::vector<NavOutline> detailed = waters;
			detailed.insert(detailed.begin(), field.ground(box({0.0, -40.0}, {50.0, 40.0})));
			detailed.push_back(field.tree(box({20.0, -28.0}, {21.0, 20.0})));
			field.put(kDetailed, detailed);
			return likeOnOne("a gate stands by the edge where its middle is taken by a pond", field, {-30.0, 0.0}, {30.0, 0.0}, 0.0);
		}

		// Land between two waters, with the edge of detailed ground across it.
		void addNeck(Field& field, const std::vector<NavOutline>& waters, const Corners& detailedGround) {
			std::vector<NavOutline> sparse = waters;
			sparse.insert(sparse.begin(), field.ground(box({-40.0, -30.0}, {40.0, 30.0})));
			field.put(kSparse, sparse);
			std::vector<NavOutline> detailed = waters;
			detailed.insert(detailed.begin(), field.ground(detailedGround));
			field.put(kDetailed, detailed);
		}
		void addStrip(Field& field, double meters) {
			const double half = meters / 2.0;
			addNeck(
				field,
				{field.water(box({-10.0, -31.0}, {10.0, -half})), field.water(box({-10.0, half}, {10.0, 31.0}))},
				box({0.0, -20.0}, {35.0, 20.0})
			);
		}

		// The search tests no width in the triangles a leg begins and ends in. The gate before the pinch is clear and in one of those
		// beside it, and the goal is in the other.
		//
		// Undo for the strip, in Seam::gateAt: `&& isClearOf(...)`. And for the pinch, in JoinedSearch::isUsable: `&& hasRoom(...)`.
		void addNecks(std::vector<CheckResult>& results) {
			const glm::dvec2 start(-30.0, 0.0);
			const glm::dvec2 goal(30.0, 0.0);
			Field			 narrow;
			addStrip(narrow, 0.4);
			const std::size_t gates = narrow.gatesWithin(1.0, {0.0, 0.0});
			results.push_back(
				{.name = "no gate stands in a strip of land too narrow to walk",
				 .isPassed = gates == 0,
				 .detail = std::to_string(gates) + " there"}
			);

			Field wide;
			addStrip(wide, 0.8);
			CheckResult open = likeOnOne("a way goes through a strip that is wide enough", wide, start, goal, 0.0);
			open.isPassed = open.isPassed && wide.metersOnOne(start, goal);
			results.push_back(std::move(open));

			const glm::dvec2 beyond(1.0, 0.75);
			Field			 pinch;
			addNeck(
				pinch,
				{pinch.water({{-10.0, -31.0}, {10.0, -31.0}, {0.0, -0.2}}), pinch.water({{-10.0, 31.0}, {10.0, 31.0}, {0.0, 0.2}})},
				{{-1.05, -20.0}, {35.0, -20.0}, {35.0, 20.0}, {-1.05, 20.0}, {-1.05, 1.5}, {-1.07, 0.0}}
			);
			const std::size_t before = pinch.gatesWithin(0.2, {-1.0, 0.75});
			CheckResult		  through = likeOnOne("no way goes through a pinch between two waters", pinch, start, beyond, 0.0);
			through.isPassed = through.isPassed && !pinch.metersOnOne(start, beyond) && before == 1;
			through.detail += ", " + std::to_string(before) + " before it";
			results.push_back(std::move(through));
		}

		// The way begins 25 cm from a trunk, and 3 m on is a gap between a tree and a pond, which neither mesh has the width of. It keeps
		// off the tree, and the sparse mesh is so low there that its search hardly pulls a way in from the pond.
		//
		// Undo in JoinedSearch::isUsable: `&& hasRoom(...)`.
		CheckResult gapByPond(const char* name, double meters) {
			const double	 half = meters / 2.0;
			const double	 off = half - 0.305;
			const glm::dvec2 start(-3.0, off);
			const glm::dvec2 goal(3.0, off);
			const Corners	 pond = box({-0.2, -31.0}, {0.2, -half});
			const Corners	 tree = box({-0.2, half}, {0.2, 3.0});
			const Corners	 trunk = box({-3.65, -0.2}, {-3.25, 0.2});
			Field			 field;
			field.put(kSparse, {field.ground(box({-20.0, -30.0}, {20.0, 2.0})), field.water(pond)});
			field.put(kDetailed, {field.tree(tree), field.tree(trunk)});
			CheckResult result = likeOnOne(name, field, start, goal, 0.0);
			const bool	isWide = meters >= 2.0 * kMoverRadiusMillimeters / 1000.0;
			// That the check sees the gap in the straight way, whoever goes it.
			const bool isSeen = !field.gapsOn({field.at(start), field.at(goal)}).empty();
			result.isPassed = result.isPassed && field.metersOnOne(start, goal).has_value() == isWide && isSeen != isWide;
			result.detail += isSeen ? ", and a gap by the check" : ", and no gap by the check";
			return result;
		}

		// The goal is 6 cm off the corner of a tree, and just beyond the gap of 45 cm between that and another. All of it is on
		// detailed ground, where the search goes round, and the straight way over the sparse ground under it goes through.
		//
		// Undo in Room.cpp's hasRoom: `goesThroughGap(...)`.
		CheckResult goalBeyondGap(const char* name, const glm::dvec2& goal) {
			Field field;
			field.put(kSparse, {field.ground(box({-20.0, -20.0}, {20.0, 20.0}))});
			field.put(
				kDetailed,
				{field.ground(box({-15.0, -15.0}, {15.0, 15.0})),
				 field.tree(box({-0.48, 0.0}, {0.0, 0.48})),
				 field.tree(box({0.221, -0.924}, {0.759, -0.386}))}
			);
			CheckResult result = likeOnOne(name, field, {-4.009, -4.428}, goal, 0.0);
			result.isPassed = result.isPassed && field.metersOnOne({-4.009, -4.428}, goal).has_value();
			return result;
		}

		// Straight from the start to the gate goes between a tree and the tip of a pond, 45 cm apart. The pond is off detailed ground,
		// so the mesh that leg is on has none of it, though it is given it, as detailed ground is given all water of its chunks.
		CheckResult pondPastEdge() {
			Field			 field;
			const NavOutline pond = field.water({{0.0, -0.1}, {-5.0, -8.0}, {5.0, -8.0}});
			field.put(kSparse, {field.ground(box({-30.0, -30.0}, {30.0, 30.0})), pond});
			field.put(
				kDetailed,
				{field.ground({{-20.0, 5.0}, {-1.0, 0.0}, {3.0, 0.0}, {20.0, 5.0}, {20.0, 20.0}, {-20.0, 20.0}}),
				 pond, field.tree({{0.0, 0.35}, {1.5, 2.5}, {-1.5, 2.5}})}
			);
			CheckResult result =
				likeOnOne("no way over detailed ground goes between a tree and a pond past its edge", field, {-3.0, 1.0}, {6.0, -3.0}, 0.0);
			const std::size_t waters = field.detailedWaterCount();
			result.isPassed = result.isPassed && waters == 0;
			result.detail += ", " + std::to_string(waters) + " triangles of the pond on detailed ground's mesh";
			return result;
		}

		// The start and the goal are each in a triangle beside the neck, where today's search tests no width, on one mesh or on two. So
		// both go through, and the check has to see it and tell it apart.
		CheckResult neckOfPonds() {
			const glm::dvec2 start(-3.0, 0.0);
			const glm::dvec2 goal(3.0, 0.0);
			Field			 field;
			field.put(
				kSparse,
				{field.ground({{-6.0, 0.0}, {-5.8, -30.0}, {5.8, -30.0}, {6.0, 0.0}, {5.8, 30.0}, {-5.8, 30.0}}),
				 field.water({{-5.0, -29.0}, {5.0, -29.0}, {0.0, -0.2}}), field.water({{-5.0, 29.0}, {5.0, 29.0}, {0.0, 0.2}})}
			);
			return likeOnOne("a neck between two ponds beside start and goal is gone through as on one mesh, and seen", field, start, goal, 0.0, true);
		}

	} // namespace

	std::vector<CheckResult> checkHandover() {
		std::vector<CheckResult> results{
			pondPastEdge(),
			neckOfPonds(),
			goalBehindLog(),
			chunkUnderSearch(),
			chunkUnderLeg(),
			settledBeforeChange(),
			treeAcrossAnswer(),
			everyGapOfTwo(),
			pastCorner(),
			pondByMiddle(),
			roundThicket(),
			alongWall("a way to a goal close by one end of a wall keeps off the other end", {40.0, -0.2}, {1.0, -0.05}, {20.0, 0.0}),
			alongWall("a goal close by the middle of a wall can be got to", {-20.0, -0.4}, {10.0, -0.05}, {0.0, 0.0}),
			gapByPond("no way goes through a gap of 45 cm between a tree and a pond", 0.45),
			gapByPond("a way goes through one of 65 cm", 0.65),
			goalBeyondGap("a goal close by a tree is not come to through a gap too narrow", {0.048, -0.035}),
			goalBeyondGap("and one on the near side of the gap is come to straight", {-0.04, -0.08})
		};
		addNecks(results);
		return results;
	}

} // namespace prototype
