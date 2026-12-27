#include "HandoverCases.h"

#include "JoinedSearch.h"
#include "KindMesh.h"
#include "KindSearch.h"
#include "Seam.h"
#include "Solids.h"

#include <globe/Frame.h>
#include <globe/Spots.h>
#include <nav/NavInputBuilder.h>
#include <nav/RouteQueue.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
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

			// Puts them in a mesh and makes the seam anew there. Returns what changed.
			GroundChanges put(Layer layer, const std::vector<NavOutline>& outlines) {
				PatchEdits edits;
				edits.adds = outlines;
				GroundChanges		   changes;
				std::vector<SpaceBox>& changed = changes.on[layer];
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
				++version;
				return changes;
			}

			TwoMeshes	 meshes() const { return {.sparse = sparse, .detailed = detailed, .solids = solids}; }
			JoinedGround ground() const { return {.version = version, .meshes = meshes(), .seam = seam, .belief = {}}; }
			Place		 at(const glm::dvec2& meters) const { return frame.toPlace(meters); }

			JoinedSearch searchFor(const glm::dvec2& start, const glm::dvec2& goal) const {
				return JoinedSearch(
					{.start = at(start), .goal = at(goal), .radiusMillimeters = kMoverRadiusMillimeters, .within = kWithin}
				);
			}
			void finish(JoinedSearch& search) const {
				while (!search.isEnded()) {
					search.step(ground(), nav::kRouteWorkPerSlice);
				}
			}
			std::optional<double> metersOnOne(const glm::dvec2& start, const glm::dvec2& goal) const {
				const auto found = pathThrough(one.view(), at(start), at(goal), kMoverRadiusMillimeters);
				return found.reachable ? std::optional(found.cost / 1000.0) : std::nullopt;
			}

			std::size_t gatesWithin(double meters, const glm::dvec2& of) const {
				std::size_t count = 0;
				seam.each([&](const Gate& gate) { count += glm::length(frame.toMeters(gate.place) - of) < meters ? 1 : 0; });
				return count;
			}
			std::size_t gateCount() const { return seam.gateCount(); }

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
			std::uint64_t		   version = 1;
		};

		std::optional<double> metersOf(const JoinedSearch& search) {
			return search.waypoints().empty() ? std::nullopt : std::optional(search.lengthMeters());
		}
		std::string text(const std::optional<double>& meters) {
			return meters ? std::to_string(*meters) + " m" : "no way";
		}

		// That there is a way where one mesh has one, no shorter, and no longer than it is let off with and so many metres.
		CheckResult likeOnOne(const char* name, const Field& field, const glm::dvec2& start, const glm::dvec2& goal, double over) {
			JoinedSearch search = field.searchFor(start, goal);
			field.finish(search);
			const auto has = metersOf(search);
			const auto wanted = field.metersOnOne(start, goal);
			const bool isRight = has.has_value() == wanted.has_value() &&
								 (!has || (*has > *wanted - kSameMeters && *has < kWithin * *wanted + over + kSameMeters));
			return {
				.name = name,
				.isPassed = isRight,
				.detail = text(has) + ", and on one mesh " + text(wanted) + ", " + std::to_string(field.gateCount()) + " gates"
			};
		}

		// The goal is between the edge of detailed ground and a log 40 cm in from it, and the log is in the straight way. On the
		// detailed mesh he can't leave there, and there is no gate: the links of the edge are too short for one. Over sparse ground he
		// steps straight out.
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
			field.put(kDetailed, {field.ground(rim), field.tree(box({-3.0, -19.6}, {3.0, -18.6}))});
			// The nearest gates may be past the short links, on either side of it.
			return likeOnOne("a goal between the edge and a log can be got to over sparse ground", field, {0.0, -10.0}, {0.0, -19.94}, 8.0);
		}

		// Old detailed ground runs round three sides of a hollow, and sparse ground comes into the hollow while a search that has its
		// gates is under way. That is nowhere near what its legs read. The way across is less than half as long.
		//
		// Undo in JoinedSearch::widen: `readBox(kSparse, box)`.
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
			const bool			isHeard = search.hasRead(changes);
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

		// Trees stand all over a small piece of detailed ground and out past its edge on every side, 40 cm apart. It has no gate, and
		// the way is round the lot over sparse ground, which knows of no tree.
		//
		// Undo in Seam::refresh: the loop over `solids` that puts in `turnsRound`.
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

		// Land so wide between two waters, with the edge of detailed ground across the middle of it.
		void addStrip(Field& field, double meters) {
			const double			half = meters / 2.0;
			std::vector<NavOutline> waters{field.water(box({-10.0, -31.0}, {10.0, -half})), field.water(box({-10.0, half}, {10.0, 31.0}))};
			std::vector<NavOutline> sparse = waters;
			sparse.insert(sparse.begin(), field.ground(box({-40.0, -30.0}, {40.0, 30.0})));
			field.put(kSparse, sparse);
			std::vector<NavOutline> detailed = std::move(waters);
			detailed.insert(detailed.begin(), field.ground(box({0.0, -20.0}, {35.0, 20.0})));
			field.put(kDetailed, detailed);
		}

		// Legs that end at a gate in a narrow strip are tested for width on neither side of it.
		//
		// Undo in Seam::gateAt: `&& isClearOf(...)`, and the first fails. For the second, `&& hasRoom(...)` in
		// JoinedSearch::isUsable has to go as well: either of them is enough to stop the way.
		void addStrips(std::vector<CheckResult>& results) {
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
			CheckResult through = likeOnOne("no way goes through a strip of land too narrow to walk", narrow, start, goal, 0.0);
			through.isPassed = through.isPassed && !narrow.metersOnOne(start, goal);
			results.push_back(std::move(through));

			Field wide;
			addStrip(wide, 0.8);
			CheckResult open = likeOnOne("and one goes through a strip that is wide enough", wide, start, goal, 0.0);
			open.isPassed = open.isPassed && wide.metersOnOne(start, goal);
			results.push_back(std::move(open));
		}

	} // namespace

	std::vector<CheckResult> checkHandover() {
		std::vector<CheckResult> results{goalBehindLog(), chunkUnderSearch(), roundThicket()};
		addStrips(results);
		return results;
	}

} // namespace prototype
