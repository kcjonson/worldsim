// Built floors that touch become one floor, and the walls on them one graph, whichever was drawn or built first.

#include "ConstructionWorld.h"
#include <construction/ConstructionPoints.test.h>

#include "ConstructionValidator.h"
#include "CourtyardFloor.test.h"
#include "MergeCheck.h"
#include "OpeningGeometry.h"
#include "RectangleSnap.h"
#include "RoomDetection.h"
#include "SeamClosure.h"
#include "SnapEngine.h"
#include "SnapGuidesDetail.h"
#include "SnapTestFixtures.h"
#include "StructureFrame.h"

#include <assets/ConstructionRegistry.h>
#include <polygon/Polygon.h>
#include <ecs/PlaceRounding.test.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <map>
#include <numbers>
#include <numeric>
#include <random>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

using namespace construction;
using assets::ConstructionRegistry;
using geometry::Ring;
using geometry::Vec2d;
using geometry::Vec2i64;

namespace {

	// A floor as drawn: its corners in millimetres, unrounded, counter-clockwise, and which of its edges have a wall flush
	// along them.
	struct Plan {
		std::vector<Vec2d> corners;
		std::vector<bool>  walled;
	};

	Vec2i64 rounded(const Vec2d& point) {
		return {geometry::roundHalfUp(point.x), geometry::roundHalfUp(point.y)};
	}

	Vec2d turned(const Vec2d& point, double degrees) {
		const double radians = degrees * std::numbers::pi / 180.0;
		return {point.x * std::cos(radians) - point.y * std::sin(radians), point.x * std::sin(radians) + point.y * std::cos(radians)};
	}

	Plan rectangle(double lowX, double lowY, double highX, double highY, std::vector<bool> walled = {false, false, false, false}) {
		return {{{lowX, lowY}, {highX, lowY}, {highX, highY}, {lowX, highY}}, std::move(walled)};
	}

	class FloorMergeTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			ConstructionRegistry::Get().clear();
			const std::filesystem::path folder = test_support::repoRoot() / "assets" / "config" / "construction";
			ASSERT_TRUE(ConstructionRegistry::Get().load(folder.string()));
			inset = static_cast<double>(
				ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard")->halfThicknessMm + snap_guides::kFlushInsetSafetyMm
			);
		}
		void TearDown() override { ConstructionRegistry::Get().clear(); }

		static const assets::ConstraintConfig& rules() { return ConstructionRegistry::Get().constraints(); }

		static Ring millimetersOf(const Plan& plan) {
			Ring ring;
			for (const Vec2d& corner : plan.corners) {
				ring.push_back(rounded(corner));
			}
			return ring;
		}

		// `plan` as the tools hand it over: in the frame its first corner is drawn in, fitted to the floors there.
		static std::pair<world::Frame, Ring> drawn(const ConstructionWorld& store, const Plan& plan) {
			const world::PointRing points = construction::test::drawing::landingFrame().ring(millimetersOf(plan));
			const world::Frame	   frame = store.frameAt(points.front());
			return {frame, store.fitted(frame, frame.millimeters(points))};
		}

		// `plan`'s rectangle as its tool draws it, from two opposite corners: square in the frame the first is drawn in.
		static std::pair<world::Frame, Ring> drawnRectangle(const ConstructionWorld& store, const Plan& plan) {
			const world::PointRing points = construction::test::drawing::landingFrame().ring(millimetersOf(plan));
			const world::Frame	   frame = store.frameAt(points.front());
			return {frame, rectangleFromCorners(frame.millimeters(points[0]), frame.millimeters(points[2]))->ring};
		}

		// What the tools would say of a floor of `plan`.
		static ValidationCode verdict(const ConstructionWorld& store, const Plan& plan) {
			const auto [frame, ring] = drawn(store, plan);
			return ConstructionValidator(rules(), store, frame).validateRing(ring, "Wood").code;
		}

		static FoundationId floorOf(ConstructionWorld& store, const Plan& plan) {
			const auto [frame, ring] = drawn(store, plan);
			const CommitResult result = store.commitFoundation(frame, ring, "Wood");
			EXPECT_TRUE(result.ok()) << static_cast<int>(result.status);
			return result.id;
		}

		// Where the flush walls along the edges before and after `corner` meet.
		[[nodiscard]] Vec2d insetCorner(const Plan& plan, std::size_t corner) const {
			const std::size_t count = plan.corners.size();
			const Vec2d&	  at = plan.corners[corner % count];
			const auto		  way = [&](const Vec2d& from, const Vec2d& to) {
				   const Vec2d run = to - from;
				   return run * (1.0 / geometry::length(run));
			};
			const Vec2d	 before = way(plan.corners[(corner + count - 1) % count], at);
			const Vec2d	 after = way(at, plan.corners[(corner + 1) % count]);
			const double sine = before.x * after.y - before.y * after.x;
			// Off both edges by the inset, to their left.
			return at + (after - before) * (inset / sine);
		}

		static void wallAt(ConstructionWorld& store, FoundationId host, const Vec2d& from, const Vec2d& to, const char* thickness = "Standard") {
			const world::Frame& frame = construction::test::drawing::landingFrame();
			EXPECT_TRUE(store.commitSegment(frame, rounded(from), rounded(to), "Wood", thickness, host, store.version()).ok());
		}

		void wallsOf(ConstructionWorld& store, const Plan& plan, FoundationId host, const char* thickness = "Standard") const {
			for (std::size_t edge = 0; edge < plan.corners.size(); ++edge) {
				if (plan.walled[edge]) {
					const SegmentCommitResult wall = store.commitSegment(
						construction::test::drawing::landingFrame(), rounded(insetCorner(plan, edge)), rounded(insetCorner(plan, edge + 1)), "Wood",
						thickness, host, store.version()
					);
					EXPECT_TRUE(wall.ok()) << static_cast<int>(wall.status) << " edge " << edge << " on " << host << describe(store);
				}
			}
		}

		static void buildWalls(ConstructionWorld& store) {
			std::vector<SegmentId> walls;
			for (const WallSegment& wall : store.segments()) {
				walls.push_back(wall.id);
			}
			for (const SegmentId wall : walls) {
				store.setSegmentState(wall, FoundationState::Built);
			}
		}

		// Builds everything at once, and merges.
		static Merged allBuilt(ConstructionWorld& store) {
			buildWalls(store);
			std::vector<FoundationId> floors;
			for (const Foundation& floor : store.foundations()) {
				floors.push_back(floor.id);
			}
			for (const FoundationId floor : floors) {
				store.setState(floor, FoundationState::Built);
			}
			return store.mergeTouching({});
		}

		// Builds `floor`, then the walls on it, the foundations merged after each, as a crew's work comes in.
		static void buildHouse(ConstructionWorld& store, FoundationId floor, const SiteStates& sites = {}) {
			store.setState(floor, FoundationState::Built);
			(void)store.mergeTouching(sites);
			std::vector<SegmentId> walls;
			for (const WallSegment& wall : store.segments()) {
				if (!wall.madeByMerge && store.get(wall.hostFoundation)->state == FoundationState::Built) {
					walls.push_back(wall.id);
				}
			}
			for (const SegmentId wall : walls) {
				store.setSegmentState(wall, FoundationState::Built);
			}
			(void)store.mergeTouching(sites);
		}

		static double wallLength(const ConstructionWorld& store) {
			double length = 0.0;
			for (const WallSegment& wall : store.segments()) {
				const Vec2i64 run = store.getVertex(wall.v1)->millimeters - store.getVertex(wall.v0)->millimeters;
				length += std::hypot(static_cast<double>(run.x), static_cast<double>(run.y));
			}
			return length;
		}

		static bool alongSharedEdge(const ConstructionWorld& store, const WallSegment& wall) {
			const Vec2i64& start = store.getVertex(wall.v0)->millimeters;
			const Vec2i64& end = store.getVertex(wall.v1)->millimeters;
			return std::ranges::any_of(store.foundations(), [&](const Foundation& floor) {
				if (floor.id == wall.hostFoundation) {
					return false;
				}
				// Past the wall's ends by more than its neighbour's inset, so a corner beside an end doesn't count.
				const auto inside = [&](const Vec2i64& corner) {
					const Vec2i64 run = end - start;
					const double  along = static_cast<double>((corner - start).x) * static_cast<double>(run.x) +
										 static_cast<double>((corner - start).y) * static_cast<double>(run.y);
					const double length = std::hypot(static_cast<double>(run.x), static_cast<double>(run.y));
					return geometry::withinDistanceOfSegment(corner, start, end, 120) && along > 300.0 * length && along < (length - 300.0) * length;
				};
				return (geometry::vertexTouchesRing(start, floor.ringMillimeters, 120) && geometry::vertexTouchesRing(end, floor.ringMillimeters, 120)) ||
					   std::ranges::any_of(floor.ringMillimeters, inside);
			});
		}

		static world::WorldPoint middleOf(const ConstructionWorld& store, const Opening& opening) {
			const WallSegment& wall = *store.getSegment(opening.segment);
			const world::Frame frame = store.structureFrame(wall.structure);
			const glm::dvec2   from = frame.metersExact(store.getVertex(wall.v0)->point);
			const glm::dvec2   to = frame.metersExact(store.getVertex(wall.v1)->point);
			return frame.point(from + (to - from) * static_cast<double>(opening.t));
		}

		// The pairs of walls with a gap between them too narrow for the wall tool to have left.
		static auto gapsIn(const ConstructionWorld& store) {
			std::vector<AddedWall> every;
			for (const WallSegment& wall : store.segments()) {
				every.push_back({store.getVertex(wall.v0)->millimeters, store.getVertex(wall.v1)->millimeters, halfThicknessMm(wall), wall.hostFoundation});
			}
			const ConstructionValidator judge(rules(), store, store.structures().front().frame);
			auto						gaps = judge.checkWallClearance(store, every).gaps;
			std::ranges::copy(judge.checkClearanceAcrossSeams(store, every).gaps, std::back_inserter(gaps));
			return gaps;
		}

		// Everything that must hold of a store whose floors are all one: sound walls, nothing left at a seam, each wall on
		// its floor, and unless a wall was drawn that near one across the join, no gap that nobody could walk through.
		static void expectOneSoundFloor(const ConstructionWorld& store, bool gapsDrawn = false) {
			ASSERT_EQ(store.foundations().size(), 1U);
			ASSERT_EQ(store.structures().size(), 1U);
			const Foundation&	  floor = store.foundations().front();
			const StructureGroup& structure = store.structures().front();
			EXPECT_TRUE(geometry::isSimple(floor.ringMillimeters).pass);
			for (const Ring& hole : floor.holesMillimeters) {
				EXPECT_TRUE(geometry::isSimple(hole).pass);
				EXPECT_LT(geometry::signedAreaSquareMeters(hole), 0.0) << "wound the other way";
			}
			EXPECT_TRUE(seamClosures(store, structure, SeamWalls::Every).empty());
			for (const WallSegment& wall : store.segments()) {
				EXPECT_EQ(wall.hostFoundation, floor.id);
				const Vec2i64& start = store.getVertex(wall.v0)->millimeters;
				const Vec2i64& end = store.getVertex(wall.v1)->millimeters;
				EXPECT_NE(start, end);
				EXPECT_TRUE(bandContainedInRing(start, end, halfThicknessMm(wall), floor.region())) << "wall " << wall.id;
				for (const WallSegment& other : store.segments()) {
					if (other.id > wall.id) {
						const auto relation = geometry::intersectSegments(
							start, end, store.getVertex(other.v0)->millimeters, store.getVertex(other.v1)->millimeters
						).relation;
						EXPECT_NE(relation, geometry::SegmentRelation::ProperCrossing) << wall.id << " and " << other.id;
						EXPECT_NE(relation, geometry::SegmentRelation::CollinearOverlap) << wall.id << " and " << other.id;
					}
				}
			}
			for (const auto& [first, second] : gapsDrawn ? decltype(gapsIn(store)){} : gapsIn(store)) {
				ADD_FAILURE() << "a gap between walls " << first << " and " << second;
			}
		}

		struct WallLine {
			SegmentId  id = kInvalidSegment;
			glm::dvec2 from;
			glm::dvec2 to;

			[[nodiscard]] double length() const { return std::hypot(to.x - from.x, to.y - from.y); }
			// Metres along it and off it.
			[[nodiscard]] glm::dvec2 place(const glm::dvec2& point) const {
				const glm::dvec2 way = (to - from) / length();
				const glm::dvec2 out = point - from;
				return {out.x * way.x + out.y * way.y, std::abs(out.x * way.y - out.y * way.x)};
			}
			[[nodiscard]] glm::dvec2 at(double share) const { return from + (to - from) * share; }
		};
		static std::vector<WallLine> linesOf(const ConstructionWorld& store) {
			const world::Frame	  frame = construction::test::drawing::landingFrame();
			std::vector<WallLine> lines;
			for (const WallSegment& wall : store.segments()) {
				lines.push_back({wall.id, frame.metersExact(store.getVertex(wall.v0)->point), frame.metersExact(store.getVertex(wall.v1)->point)});
			}
			return lines;
		}

		// That a merge moved no wall and lost none. A wall stands where one stood, every point of it within the closing
		// tolerance of that one's line, and runs on past its end by no more than a join between two walls takes; only the
		// short pieces the merge puts in are new. And where a wall stood, one stands: itself, or its twin beside it.
		static void expectWallsKept(const ConstructionWorld& before, const ConstructionWorld& after, const Merged& merged, double halfThickness) {
			const double				close = static_cast<double>(kFloorGapClosedMm + 2) / 1000.0;
			const double				join = 2.0 * halfThickness / 1000.0 + 0.008;
			const std::vector<WallLine> stood = linesOf(before);
			const std::vector<WallLine> stands = linesOf(after);
			for (const WallLine& wall : stands) {
				if (std::ranges::find(merged.links, wall.id) != merged.links.end()) {
					EXPECT_LE(wall.length(), 2.0 * join) << "link " << wall.id;
					continue;
				}
				for (int step = 0; step <= 16; ++step) {
					const glm::dvec2 point = wall.at(step / 16.0);
					EXPECT_TRUE(std::ranges::any_of(stood, [&](const WallLine& was) {
						const glm::dvec2 place = was.place(point);
						return place.y <= close && place.x >= -join - close && place.x <= was.length() + join + close;
					})) << "wall " << wall.id << " stands where none did, " << step << " of 16 along";
				}
			}
			for (const WallLine& was : stood) {
				for (int step = 0; step <= 16; ++step) {
					const glm::dvec2 point = was.at(step / 16.0);
					EXPECT_TRUE(std::ranges::any_of(stands, [&](const WallLine& wall) {
						const glm::dvec2 place = wall.place(point);
						return place.y <= join + close && place.x >= -join - close && place.x <= wall.length() + join + close;
					})) << "wall " << was.id << " is gone, " << step << " of 16 along";
				}
			}
		}

		// The farthest corner of either outline from the other's, in millimetres.
		static double apart(const Ring& first, const Ring& second) {
			double farthest = 0.0;
			for (const auto& [from, to] : {std::pair{&first, &second}, std::pair{&second, &first}}) {
				for (const Vec2i64& corner : *from) {
					std::int64_t off = 0;
					while (off < 1000 && !geometry::vertexTouchesRing(corner, *to, off)) {
						++off;
					}
					farthest = std::max(farthest, static_cast<double>(off));
				}
			}
			return farthest;
		}

		// That the searches by place, asked just before and after a change, see the store as it stands.
		static void expectFoundByPlace(const ConstructionWorld& store, const std::vector<Plan>& plans) {
			for (const Plan& plan : plans) {
				const Vec2d			 across = (plan.corners[0] + plan.corners[2]) * 0.5;
				const world::WorldPoint middle = construction::test::drawing::landingFrame().point(rounded(across));
				const auto			 under = std::ranges::find_if(store.foundations(), [&](const Foundation& floor) {
					const Vec2i64 at = store.structureFrame(floor.structure).millimeters(middle);
					return geometry::pointInPolygon(at, floor.ringMillimeters) != geometry::PointInPolygon::Outside;
				});
				const bool none = under == store.foundations().end();
				EXPECT_EQ(store.lowestFoundationAt(middle), none ? construction::kInvalidFoundation : under->id);
				if (!none) {
					EXPECT_EQ(store.structuresAbout(middle, 0.0), std::vector{under->structure});
					EXPECT_EQ(store.frameAt(middle), store.structureFrame(under->structure));
				}
			}
		}

		static std::string describe(const std::vector<Plan>& plans) {
			std::string text;
			for (const Plan& plan : plans) {
				text += "[";
				for (std::size_t corner = 0; corner < plan.corners.size(); ++corner) {
					const Vec2i64 at = rounded(plan.corners[corner]);
					text += "(" + std::to_string(at.x) + "," + std::to_string(at.y) + ")" + (plan.walled[corner] ? "w" : "");
				}
				text += "] ";
			}
			return text;
		}

		static std::string describe(const ConstructionWorld& store) {
			std::string text;
			for (const Foundation& floor : store.foundations()) {
				text += "\n  floor " + std::to_string(floor.id);
				for (const Ring& ring : floor.region()) {
					text += ":";
					for (const Vec2i64& corner : ring) {
						text += " (" + std::to_string(corner.x) + "," + std::to_string(corner.y) + ")";
					}
				}
			}
			for (const WallSegment& wall : store.segments()) {
				const Vec2i64& start = store.getVertex(wall.v0)->millimeters;
				const Vec2i64& end = store.getVertex(wall.v1)->millimeters;
				text += "\n  wall " + std::to_string(wall.id) + ": " + std::to_string(wall.v0) + " (" + std::to_string(start.x) + "," + std::to_string(start.y) +
						") to " + std::to_string(wall.v1) + " (" + std::to_string(end.x) + "," + std::to_string(end.y) + ") on " +
						std::to_string(wall.hostFoundation);
			}
			return text;
		}

		double inset = 0.0;
	};

	// Pairs and rows of three beside or above one another, walled every way, the whole turned any way and each floor after
	// the first turned from it by up to five degrees, as the wings of two buildings begun far apart are on the round planet.
	// Whatever order they are drawn and built in, they end as the same one floor with the same rooms.
	TEST_F(FloorMergeTest, FloorsThatTouchBecomeOneInEveryOrder) {
		std::mt19937_64 random(1719);
		const auto		pick = [&random](double low, double high) { return std::uniform_real_distribution<double>(low, high)(random); };
		const auto		heads = [&random] { return (random() & 1U) != 0; };
		int				merged = 0;
		int				withWalls = 0;
		for (int attempt = 0; attempt < 120 && !HasFailure(); ++attempt) {
			random.seed(1719 + static_cast<std::uint64_t>(attempt));
			const std::size_t count = 2 + random() % 2;
			const double	  whole = (random() % 4 == 0) ? 0.0 : pick(-180.0, 180.0);
			// Near the corner of four chunks, where structures begun apart have frames of their own.
			const Vec2d		  offset{pick(-60000.0, 60000.0), pick(-60000.0, 60000.0)};
			std::vector<Plan> plans;
			double			  edge = 0.0;
			double			  low = 0.0;
			double			  high = pick(3000.0, 9000.0);
			for (std::size_t index = 0; index < count; ++index) {
				// A long one between two begun over 64 m apart, two structures until it is placed.
				const double width = index == 1 && count == 3 && random() % 3 == 0 ? pick(66000.0, 90000.0) : pick(3000.0, 8000.0);
				const double turn = index == 0 || heads() ? 0.0 : std::copysign(std::pow(10.0, pick(-2.0, std::log10(5.0))), pick(-1.0, 1.0));
				const double lean = width * std::tan(turn * std::numbers::pi / 180.0);
				Plan		 plan;
				// On the line x = edge both corners are snapped to it, and the far side leans by the turn.
				plan.corners = {{edge, low}, {edge + width, low + lean}, {edge + width - (index + 1 < count ? 0.0 : lean), high + lean}, {edge, high}};
				for (std::size_t side = 0; side < 4; ++side) {
					plan.walled.push_back(random() % 4 != 0);
				}
				edge += width;
				low += lean;
				high += lean;
				if (heads()) {
					low += std::copysign(pick(600.0, 1500.0), pick(-1.0, 1.0));
					high += std::copysign(pick(600.0, 1500.0), pick(-1.0, 1.0));
				}
				for (Vec2d& corner : plan.corners) {
					corner = turned(corner, whole) + offset;
				}
				plans.push_back(std::move(plan));
			}

			std::vector<std::size_t> order(count);
			std::iota(order.begin(), order.end(), std::size_t{0});
			std::vector<ConstructionWorld> ends;
			std::vector<RoomFace>		   roomsBefore;
			bool						   placed = true;
			do {
				ConstructionWorld		  store;
				std::vector<FoundationId> floors(count);
				for (const std::size_t index : order) {
					placed = placed && verdict(store, plans[index]) == ValidationCode::Ok;
					if (placed) {
						floors[index] = floorOf(store, plans[index]);
						expectFoundByPlace(store, plans);
					}
				}
				if (!placed) {
					break;
				}
				for (const std::size_t index : order) {
					wallsOf(store, plans[index], floors[index]);
				}
				buildWalls(store);
				// A door in the middle of every wall that is not along a shared edge, whose wall may give way to the neighbour's.
				std::vector<world::WorldPoint> doors;
				for (std::size_t wall = 0; wall < store.segments().size(); ++wall) {
					const WallSegment& on = store.segments()[wall];
					if (!alongSharedEdge(store, on)) {
						const OpeningId door = store.addOpening(on.id, 0.5F, "Door", "Wood", ConstructionRegistry::Get().defaultOpeningThickness());
						ASSERT_TRUE(store.setDoorSetting(door, doors.size() % 2 == 0 ? DoorSetting::LockedClosed : DoorSetting::AlwaysOpen));
						doors.push_back(middleOf(store, *store.getOpening(door)));
					}
				}
				// Only what the wall tool would have placed.
				if (!seamState(store, store.structures().front(), SeamWalls::Every, rules().minParallelClearanceMm).unclosed.empty() ||
					!gapsIn(store).empty()) {
					placed = false;
					break;
				}
				const ConstructionWorld drawn = store;
				roomsBefore = detectRooms(store);
				const double area = std::accumulate(floors.begin(), floors.end(), 0.0, [&store](double sum, FoundationId floor) {
					return sum + static_cast<double>(store.areaSquareMeters(floor));
				});
				// Built in the order drawn or the other way round, merging after each or once at the end.
				std::vector<std::size_t> building = order;
				if (heads()) {
					std::ranges::reverse(building);
				}
				const bool eachTime = heads();
				for (const std::size_t index : building) {
					store.setState(floors[index], FoundationState::Built);
					if (eachTime) {
						const ConstructionWorld before = store;
						expectWallsKept(before, store, store.mergeTouching({}), inset);
						expectFoundByPlace(store, plans);
					}
				}
				const ConstructionWorld copy = store;
				expectWallsKept(copy, store, store.mergeTouching({}), inset);
				EXPECT_EQ(store.doorSettingVersion(), doors.size());
				EXPECT_EQ(store.excerpt({store.foundations().front().id}).doorSettingVersion(), doors.size());
				expectFoundByPlace(store, plans);
				ConstructionWorld again = copy;
				(void)again.mergeTouching({});
				ASSERT_EQ(store.foundations().size(), 1U) << "attempt " << attempt << ": " << describe(plans) << describe(store);
				EXPECT_EQ(again.foundations().front().ringMillimeters, store.foundations().front().ringMillimeters);
				EXPECT_EQ(store.foundations().front().id, *std::ranges::min_element(floors)) << "the oldest stays";
				// A corner left on a straight run goes, and with it 2 mm of floor at most along up to 100 m.
				EXPECT_NEAR(static_cast<double>(store.areaSquareMeters(store.foundations().front().id)), area, 0.4);
				const std::uint64_t version = store.version();
				EXPECT_TRUE(store.mergeTouching({}).empty());
				EXPECT_EQ(store.version(), version);
				expectOneSoundFloor(store);
				const std::vector<RoomFace> rooms = detectRooms(store);
				EXPECT_EQ(rooms.size(), roomsBefore.size());
				ASSERT_EQ(store.openings().size(), doors.size()) << describe(plans);
				for (std::size_t door = 0; door < doors.size(); ++door) {
					const world::Frame& frame = store.structures().front().frame;
					const glm::dvec2	off = frame.metersExact(middleOf(store, store.openings()[door])) - frame.metersExact(doors[door]);
					// Exact but where a turned neighbour's wall draws the end it is joined to off its line.
					EXPECT_LE(std::hypot(off.x, off.y), 0.015) << "door " << door;
					EXPECT_EQ(store.openings()[door].setting, door % 2 == 0 ? DoorSetting::LockedClosed : DoorSetting::AlwaysOpen) << "door " << door;
				}
				if (HasFailure()) {
					ADD_FAILURE() << "attempt " << attempt << ": " << describe(plans) << describe(drawn) << "\nbecame" << describe(store);
					return;
				}
				ends.push_back(std::move(store));
			} while (std::ranges::next_permutation(order).found);
			if (!placed) {
				continue;
			}
			++merged;
			withWalls += ends.front().segments().empty() ? 0 : 1;
			for (const ConstructionWorld& end : ends) {
				// Rounded once more here, into one frame.
				const world::Frame& frame = end.structures().front().frame;
				EXPECT_LE(apart(end.foundations().front().ringMillimeters, frame.millimeters(ends.front().foundations().front().ring)), 4.0) << describe(plans);
				EXPECT_NEAR(wallLength(end), wallLength(ends.front()), 500.0) << describe(plans);
			}
		}
		EXPECT_GT(merged, 39);
		EXPECT_GT(withWalls, 19);
	}

	// Three or four floors round one corner, walled along the edge or further in, some sides open, with doors in any wall,
	// built and merged one by one or together: each room, wall, and door is still there and none has moved.
	TEST_F(FloorMergeTest, FloorsRoundACornerKeepTheirRoomsWallsAndDoors) {
		std::mt19937_64 random(1720);
		const auto		pick = [&random](double low, double high) { return std::uniform_real_distribution<double>(low, high)(random); };
		const auto		heads = [&random] { return (random() & 1U) != 0; };
		const double	flush = inset;
		int				merged = 0;
		std::size_t		rooms = 0;
		std::size_t		doors = 0;
		for (int attempt = 0; attempt < 120 && !HasFailure(); ++attempt) {
			random.seed(1720 + static_cast<std::uint64_t>(attempt));
			const double	  west = std::round(pick(3.0, 7.0)) * 1000.0;
			const double	  east = std::round(pick(3.0, 7.0)) * 1000.0;
			const double	  north = std::round(pick(3.0, 7.0)) * 1000.0;
			const double	  south = std::round(pick(3.0, 7.0)) * 1000.0;
			std::vector<Plan> plans{rectangle(-west, -north, 0, 0), rectangle(0, -north, east, 0), rectangle(-west, 0, 0, south), rectangle(0, 0, east, south)};
			switch (random() % 3) {
				case 0: // three in an L
					plans.erase(plans.begin() + static_cast<std::ptrdiff_t>(random() % 4));
					break;
				case 1: // two above one
					plans = {plans[0], plans[1], rectangle(-west, 0, east, south)};
					break;
				default:
					break;
			}
			const double whole = heads() ? 0.0 : pick(-180.0, 180.0);
			const bool	 openSides = heads();
			for (Plan& plan : plans) {
				for (std::size_t side = 0; side < plan.corners.size(); ++side) {
					plan.corners[side] = turned(plan.corners[side], whole);
					plan.walled[side] = !openSides || random() % 4 != 0;
				}
			}
			std::ranges::shuffle(plans, random);
			ConstructionWorld		  store;
			std::vector<FoundationId> floors;
			const bool				  allFlush = heads();
			for (const Plan& plan : plans) {
				floors.push_back(floorOf(store, plan));
				inset = allFlush || heads() ? flush : flush + pick(400.0, 900.0);
				wallsOf(store, plan, floors.back());
			}
			inset = flush;
			const bool someLater = random() % 3 == 0;
			std::vector<SegmentId> later;
			for (const WallSegment& wall : store.segments()) {
				if (someLater && heads()) {
					later.push_back(wall.id);
				}
			}
			buildWalls(store);
			for (std::size_t wall = 0; wall < store.segments().size(); ++wall) {
				if (heads()) {
					(void)store.addOpening(store.segments()[wall].id, static_cast<float>(pick(0.35, 0.65)), "Door", "Wood", ConstructionRegistry::Get().defaultOpeningThickness());
				}
			}
			if (!gapsIn(store).empty()) {
				continue; // the wall tool would have refused one
			}
			const std::string	  drawn = describe(plans) + describe(store);
			const std::size_t	  roomsBefore = detectRooms(store).size();
			for (const SegmentId wall : later) {
				store.setSegmentState(wall, FoundationState::Blueprint);
			}
			const auto			  doorsIn = [](const ConstructionWorld& world) {
				   std::vector<glm::dvec2> places;
				   for (const Opening& door : world.openings()) {
					   places.push_back(construction::test::drawing::landingFrame().metersExact(middleOf(world, door)));
				   }
				   return places;
			};
			const bool eachTime = heads();
			for (std::size_t index = 0; index < plans.size(); ++index) {
				const FoundationId floor = store.lowestFoundationAt(construction::test::drawing::landingFrame().point(rounded((plans[index].corners[0] + plans[index].corners[2]) * 0.5)));
				store.setState(floor, FoundationState::Built);
				if (!eachTime && index + 1 < plans.size()) {
					continue;
				}
				const ConstructionWorld before = store;
				expectWallsKept(before, store, store.mergeTouching({}), flush);
				if (someLater) {
					EXPECT_GE(detectRooms(store).size(), detectRooms(before).size());
				} else {
					EXPECT_EQ(detectRooms(store).size(), roomsBefore);
				}
				const std::vector<glm::dvec2> were = doorsIn(before);
				const std::vector<glm::dvec2> are = doorsIn(store);
				ASSERT_EQ(are.size(), were.size());
				for (std::size_t door = 0; door < are.size(); ++door) {
					// One in a wall that gave way is in its twin, a wall's thickness and its insets over.
					const glm::dvec2 off = are[door] - were[door];
					EXPECT_LE(std::hypot(off.x, off.y), 2.0 * flush / 1000.0 + 0.01) << "door " << door << " from " << were[door].x << ", " << were[door].y << " to " << are[door].x << ", " << are[door].y << " on " << store.openings()[door].segment << " was " << before.openings()[door].segment;
				}
			}
			if (someLater) {
				// The walls the merges put in are built with those they join.
				std::vector<SegmentId> planned;
				for (const WallSegment& wall : store.segments()) {
					if (!isBuilt(wall) && !wall.madeByMerge) {
						planned.push_back(wall.id);
					}
				}
				for (const SegmentId wall : planned) {
					store.setSegmentState(wall, FoundationState::Built);
				}
				(void)store.mergeTouching({});
				EXPECT_EQ(detectRooms(store).size(), roomsBefore);
			}
			expectOneSoundFloor(store, openSides || !allFlush || someLater);
			++merged;
			rooms += roomsBefore;
			doors += store.openings().size();
			if (HasFailure()) {
				ADD_FAILURE() << "attempt " << attempt << ": " << drawn << "\nbecame" << describe(store);
				return;
			}
		}
		EXPECT_GT(merged, 45);
		EXPECT_GT(rooms, 160U);
		EXPECT_GT(doors, 200U);
	}

	// Two walls in one line, each drawn to its own floor's end of it, are one wall, and the line itself has no corner.
	TEST_F(FloorMergeTest, WhatRunsStraightAcrossTheJoinIsOnePiece) {
		for (const double degrees : {0.0, 7.0, 19.0, 33.0, 52.0}) {
			SCOPED_TRACE(degrees);
			ConstructionWorld store;
			for (Plan plan : {rectangle(0, 0, 5000, 4000, {true, false, true, false}), rectangle(5000, 0, 9000, 4000, {true, false, false, false})}) {
				for (Vec2d& corner : plan.corners) {
					corner = turned(corner, degrees);
				}
				const FoundationId floor = floorOf(store, plan);
				wallsOf(store, plan, floor);
				store.setState(floor, FoundationState::Built);
			}
			buildWalls(store);
			(void)store.mergeTouching({});
			ASSERT_EQ(store.foundations().size(), 1U);
			EXPECT_EQ(store.foundations().front().ringMillimeters.size(), 4U);
			EXPECT_EQ(store.segments().size(), 2U) << describe(store);
		}
	}

	// Two floors that lean on one corner of a house, one of them built later. The wall closed against the house's corner gives
	// way to the one beside it, whose end stands further off, and that one is joined to the corner all the same.
	TEST_F(FloorMergeTest, AWallThatClosedAgainstOneNowGoneIsStillJoined) {
		ConstructionWorld  store;
		const FoundationId house = floorOf(store, rectangle(-3000, -2500, 900, 4700));
		const FoundationId east = floorOf(store, {{{900, -2500}, {3900, -2500}, {3900, 3500}, {900, 4700}}, {}});
		const FoundationId north = floorOf(store, {{{6228, 7419}, {2386, 8414}, {900, 4700}, {3900, 3500}}, {}});
		const auto		   walls = [&store](FoundationId floor, const std::vector<Vec2d>& points) {
			for (std::size_t point = 0; point + 1 < points.size(); ++point) {
				wallAt(store, floor, points[point], points[point + 1], "Light");
			}
		};
		walls(north, {{1000, 4743}, {2429, 4171}});
		walls(east, {{3823, -2423}, {3823, 3448}, {977, 4586}});
		walls(house, {{-2923, 4623}, {-2923, -2423}, {823, -2423}, {823, 4623}, {-2923, 4623}});
		buildWalls(store);
		for (const FoundationId floor : {house, east, north}) {
			store.setState(floor, FoundationState::Built);
		}
		EXPECT_TRUE(store.mergeTouching({}).keptApart.empty());
		expectOneSoundFloor(store);
		const world::WorldPoint cornerAt = construction::test::drawing::at({823, 4623});
		const auto corner = std::ranges::find_if(store.vertices(), [&](const Vertex& vertex) {
			return world::distanceMeters(vertex.point, cornerAt) <= world::test::kPlaceRoundingMeters;
		});
		ASSERT_NE(corner, store.vertices().end()) << describe(store);
		EXPECT_EQ(corner->segments.size(), 3U) << describe(store);
	}

	// Two walls that close the pinch where their foundations touch at one point, one of the foundations then joined to a third
	// that has a corner there too: the pinch stays closed, though the outline has the corner the wall stood at no more.
	TEST_F(FloorMergeTest, APinchStaysClosedWhenAMergeTakesItsCorner) {
		ConstructionWorld  store;
		const FoundationId west = floorOf(store, {{{4551, 1966}, {2551, 6983}, {-900, 6000}, {-900, 1300}}, {}});
		const FoundationId east = floorOf(store, {{{7506, 3977}, {7446, 6559}, {3588, 4381}, {4551, 1966}}, {}});
		const FoundationId south = floorOf(store, rectangle(4551, -1232, 11061, 1966));
		wallAt(store, east, {7428, 4017}, {3684, 4347}, "Light");
		wallAt(store, east, {3684, 4347}, {4587, 2084}, "Light");
		wallAt(store, south, {4628, 1889}, {4628, -1155}, "Light");
		const auto closed = [&store] {
			const StructureGroup& structure = store.structures().front();
			return seamClosures(store, structure, SeamWalls::Every).size() == 1 &&
				   seamState(store, structure, SeamWalls::Every, rules().minParallelClearanceMm).unclosed.empty();
		};
		ASSERT_TRUE(closed()) << describe(store);
		for (const FoundationId floor : {west, east, south}) {
			store.setState(floor, FoundationState::Built);
			EXPECT_TRUE(store.mergeTouching({}).keptApart.empty());
			EXPECT_TRUE(closed()) << describe(store);
		}
		EXPECT_EQ(store.foundations().size(), 2U);
	}

	// Four houses of thick walls round a corner, a side of three of them open, whatever order they are built in: the walls
	// one join puts in are not taken for new ones to join, so every merge ends.
	TEST_F(FloorMergeTest, AMergeEndsWhateverItsJoinsPutIn) {
		const std::vector<Plan> plans{
			{{{0, 0}, {3334, 1064}, {571, 4906}, {-2763, 3842}}, {true, true, true, true}},
			{{{3334, 1064}, {8574, 2735}, {5811, 6577}, {571, 4906}}, {false, true, true, false}},
			{{{-2763, 3842}, {571, 4906}, {-1885, 8321}, {-5219, 7257}}, {false, true, true, false}},
			{{{571, 4906}, {5811, 6577}, {3355, 9992}, {-1885, 8321}}, {false, true, true, false}},
		};
		inset = 152.0;
		std::vector<std::size_t> order{0, 1, 2, 3};
		do {
			ConstructionWorld		  store;
			std::vector<FoundationId> floors;
			for (const Plan& plan : plans) {
				floors.push_back(floorOf(store, plan));
				wallsOf(store, plan, floors.back(), "Heavy");
			}
			for (const std::size_t index : order) {
				buildHouse(store, floors[index]);
			}
			EXPECT_EQ(store.foundations().size(), 1U);
		} while (std::ranges::next_permutation(order).found);
	}

	// Four houses of three thicknesses round a corner, in every building order: no wall is run far along another to meet it,
	// and none of those the merge puts in crosses another.
	TEST_F(FloorMergeTest, NoWallAMergePutsInCrossesAnother) {
		const std::vector<std::pair<std::vector<Vec2d>, const char*>> houses{
			{{{0, 0}, {3500, 0}, {1579, 4500}, {-1921, 4500}}, "Heavy"},
			{{{3500, 0}, {7500, 0}, {5579, 4500}, {1579, 4500}}, "Heavy"},
			{{{-1921, 4500}, {1579, 4500}, {86, 8000}, {-3414, 8000}}, "Light"},
			{{{1579, 4500}, {5579, 4500}, {4086, 8000}, {86, 8000}}, "Standard"},
		};
		ConstructionWorld		  plans;
		std::vector<FoundationId> floors;
		for (const auto& [corners, thickness] : houses) {
			floors.push_back(floorOf(plans, {corners, {}}));
		}
		const auto walls = [&](std::size_t house, const std::vector<Vec2d>& points) {
			for (std::size_t point = 0; point + 1 < points.size(); ++point) {
				wallAt(plans, floors[house], points[point], points[point + 1], houses[house].second);
			}
		};
		walls(0, {{-1690, 4348}, {100, 152}, {3270, 152}, {1479, 4348}});
		walls(1, {{7270, 152}, {5479, 4348}, {1810, 4348}});
		walls(2, {{-1870, 4577}, {1463, 4577}, {35, 7923}, {-3298, 7923}});
		walls(3, {{1652, 4610}, {5413, 4610}, {4013, 7890}, {252, 7890}, {1652, 4610}});
		ConstructionWorld apart = plans;
		buildWalls(apart);
		const std::size_t		 rooms = detectRooms(apart).size();
		std::vector<std::size_t> order{0, 1, 2, 3};
		do {
			ConstructionWorld store = plans;
			for (const std::size_t index : order) {
				buildHouse(store, floors[index]);
			}
			EXPECT_GE(detectRooms(store).size(), rooms) << describe(store);
			const auto ends = [&store](const WallSegment& wall) {
				return std::pair{store.getVertex(wall.v0)->millimeters, store.getVertex(wall.v1)->millimeters};
			};
			for (const WallSegment& wall : store.segments()) {
				for (const WallSegment& other : store.segments()) {
					const auto [start, end] = ends(wall);
					const auto [from, to] = ends(other);
					const auto relation = geometry::intersectSegments(start, end, from, to).relation;
					EXPECT_FALSE(
						wall.id < other.id && (relation == geometry::SegmentRelation::ProperCrossing ||
											   relation == geometry::SegmentRelation::CollinearOverlap)
					) << "walls " << wall.id << " and " << other.id << describe(store);
				}
			}
		} while (std::ranges::next_permutation(order).found && !HasFailure());
	}

	// A house of thick walls beside one of thinner: their centre lines are 50 mm out of line with one another where both lie
	// flush with one edge, and each stays flush.
	TEST_F(FloorMergeTest, WallsOfTwoThicknessesStayFlush) {
		ConstructionWorld store;
		for (const auto& [plan, thickness, half] : {std::tuple{rectangle(0, 0, 5000, 4000), "Standard", 102.0}, std::tuple{rectangle(5000, 0, 9000, 4000), "Heavy", 152.0}}) {
			const FoundationId floor = floorOf(store, plan);
			const double	   left = plan.corners[0].x + half;
			const double	   right = plan.corners[2].x - half;
			for (const auto& [from, to] : std::vector<std::pair<Vec2d, Vec2d>>{
					 {{left, half}, {right, half}}, {{right, half}, {right, 4000.0 - half}}, {{right, 4000.0 - half}, {left, 4000.0 - half}}, {{left, 4000.0 - half}, {left, half}}
				 }) {
				wallAt(store, floor, from, to, thickness);
			}
			store.setState(floor, FoundationState::Built);
		}
		buildWalls(store);
		(void)store.mergeTouching({});
		EXPECT_EQ(store.foundations().size(), 1U);
		EXPECT_EQ(detectRooms(store).size(), 2U);
		for (const WallLine& wall : linesOf(store)) {
			const glm::dvec2 run = wall.to - wall.from;
			EXPECT_TRUE(wall.length() < 0.6 || std::min(std::abs(run.x), std::abs(run.y)) <= 0.003) << "wall " << wall.id << describe(store);
		}
	}

	// Houses of the three thicknesses side by side, some with a side open, the walls flush with the edge or set in: built and
	// merged one by one with their walls, in every order, each keeps its walls and its room.
	TEST_F(FloorMergeTest, HousesOfMixedThicknessKeepTheirRoomsAndWalls) {
		struct House {
			Plan		plan;
			const char* thickness;
		};
		const std::vector<std::vector<House>> streets{
			// A corner of the heavy house stands across from the corner of a lighter one, over a wall both others end on.
			{{rectangle(6000, 4500, 10000, 8000, {true, true, true, true}), "Heavy"},
			 {rectangle(0, 0, 6000, 4500, {true, true, true, false}), "Light"},
			 {rectangle(6000, 0, 10000, 4500, {true, true, true, false}), "Standard"}},
			// The same where two walls of different thickness run on past that corner.
			{{rectangle(3500, 3000, 10000, 8500, {false, true, false, true}), "Standard"},
			 {rectangle(3500, 0, 10000, 3000, {true, true, false, true}), "Light"},
			 {rectangle(0, 3000, 3500, 8500, {false, false, true, false}), "Standard"},
			 {rectangle(0, 0, 3500, 3000, {true, false, true, true}), "Heavy"}},
			// The short end of a wall, beside a long one, is cut at both of its own ends.
			{{rectangle(0, 3500, 5500, 6500, {true, true, true, false}), "Standard"},
			 {rectangle(0, 0, 5500, 3500, {false, true, false, false}), "Heavy"},
			 {rectangle(5500, 3500, 11000, 6500, {true, true, true, false}), "Standard"},
			 {rectangle(5500, 0, 11000, 3500, {true, true, true, false}), "Standard"}},
		};
		for (std::size_t street = 0; street < streets.size(); ++street) {
			const std::vector<House>& houses = streets[street];
			for (const double further : {0.0, 60.0}) {
				std::vector<std::size_t> order(houses.size());
				std::iota(order.begin(), order.end(), std::size_t{0});
				do {
					std::string trace = "street " + std::to_string(street) + ", " + std::to_string(further) + " mm in, order";
					for (const std::size_t index : order) {
						trace += " " + std::to_string(index);
					}
					SCOPED_TRACE(trace);
					ConstructionWorld		  store;
					std::vector<FoundationId> floors;
					for (const House& house : houses) {
						floors.push_back(floorOf(store, house.plan));
						inset = further + static_cast<double>(
							ConstructionRegistry::Get().getThicknessPreset("Wood", house.thickness)->halfThicknessMm + snap_guides::kFlushInsetSafetyMm
						);
						wallsOf(store, house.plan, floors.back(), house.thickness);
					}
					ConstructionWorld apart = store;
					buildWalls(apart);
					for (const std::size_t index : order) {
						store.setState(floors[index], FoundationState::Built);
						(void)store.mergeTouching({});
						// The walls on what is built, before the next foundation is.
						std::vector<SegmentId> walls;
						for (const WallSegment& wall : store.segments()) {
							if (store.get(wall.hostFoundation)->state == FoundationState::Built) {
								walls.push_back(wall.id);
							}
						}
						for (const SegmentId wall : walls) {
							store.setSegmentState(wall, FoundationState::Built);
						}
						(void)store.mergeTouching({});
					}
					ASSERT_EQ(store.foundations().size(), 1U);
					EXPECT_EQ(detectRooms(store).size(), detectRooms(apart).size()) << describe(apart) << describe(store);
					const std::vector<WallLine> stands = linesOf(store);
					for (const WallLine& was : linesOf(apart)) {
						EXPECT_TRUE(std::ranges::any_of(stands, [&](const WallLine& wall) {
							const glm::dvec2 place = wall.place(was.at(0.5));
							return place.y <= 0.45 && place.x >= 0.0 && place.x <= wall.length();
						})) << "wall " << was.id << " is gone" << describe(store);
					}
				} while (std::ranges::next_permutation(order).found && !HasFailure());
			}
		}
	}

	// A rectangle drawn beside a house that faces a little another way turns whole to face as it does, and one drawn a few
	// centimetres off it has that side slid onto it: either way it stays a rectangle, and the two become one.
	TEST_F(FloorMergeTest, ARectangleBesideAnotherStaysOne) {
		const auto length = [](const Ring& ring, std::size_t side) {
			const Vec2d run = world::differenceMillimeters(ring[side], ring[(side + 1) % 4]);
			return std::hypot(run.x, run.y);
		};
		for (const double degrees : {0.0, 0.01, 0.3, 1.2, 2.5, -0.4, -2.0}) {
			for (const double off : {0.0, 3.0, 20.0, 45.0, -20.0, -45.0}) {
				SCOPED_TRACE(std::to_string(degrees) + " degrees, " + std::to_string(off) + " mm off");
				ConstructionWorld store;
				Plan			  house = rectangle(-6000, 0, 0, 5000);
				for (Vec2d& corner : house.corners) {
					corner = turned(corner, degrees);
				}
				(void)floorOf(store, house);
				const auto [frame, drawnRing] = drawnRectangle(store, rectangle(0, 0, 4000, 5000 + off));
				const Ring placed = store.fittedRectangle(frame, drawnRing, true);
				ASSERT_EQ(placed.size(), 4U);
				for (std::size_t side = 0; side < 4; ++side) {
					const Vec2d run = world::differenceMillimeters(placed[side], placed[(side + 1) % 4]);
					const Vec2d next = world::differenceMillimeters(placed[(side + 1) % 4], placed[(side + 2) % 4]);
					EXPECT_LE(std::abs(run.x * next.x + run.y * next.y) / std::hypot(run.x, run.y), 2.0) << "square at " << side;
				}
				EXPECT_NEAR(length(placed, 0), length(drawnRing, 0), 1.0) << "the side away from the house keeps its place";
				EXPECT_NEAR(length(placed, 1), 5000.0, 2.0) << "as deep as the house";
				if (degrees == 0.0 && off == 0.0) {
					EXPECT_EQ(placed, drawnRing);
				}
				ASSERT_EQ(ConstructionValidator(rules(), store, frame).validateRing(placed, "Wood").code, ValidationCode::Ok);
				ASSERT_TRUE(store.commitFoundation(frame, placed, "Wood").ok());
				const Ring stored = frame.millimeters(store.foundations().back().ring);
				for (const Vec2i64& corner : placed) {
					EXPECT_TRUE(geometry::vertexTouchesRing(corner, stored, 1)) << "placed where it was shown";
				}
				store.setState(store.foundations()[0].id, FoundationState::Built);
				store.setState(store.foundations()[1].id, FoundationState::Built);
				(void)store.mergeTouching({});
				ASSERT_EQ(store.foundations().size(), 1U);
				EXPECT_EQ(store.foundations().front().ringMillimeters.size(), 4U) << describe(store);
			}
		}
	}

	// A rectangle drawn across the 5 m between two houses, one or both of them turned a little, meets both: as they lie when
	// they face alike, and with a side slid onto each when they differ by no more than that side can lean within the snap.
	TEST_F(FloorMergeTest, ARectangleBetweenTwoHousesMeetsBoth) {
		for (const auto& [west, east] : std::vector<std::pair<double, double>>{{0.0, 0.0}, {0.1, 0.1}, {0.5, 0.5}, {2.0, 2.0}, {-1.0, -1.0}, {0.1, 0.0}, {0.0, 0.1}, {0.3, 0.1}, {-0.1, 0.1}}) {
			SCOPED_TRACE(std::to_string(west) + " and " + std::to_string(east) + " degrees");
			ConstructionWorld store;
			Plan			  first = rectangle(-6000, 0, 0, 6000);
			Plan			  second = rectangle(0, 0, 6000, 6000);
			for (std::size_t corner = 0; corner < 4; ++corner) {
				first.corners[corner] = turned(first.corners[corner], west) + Vec2d{-2000.0, 0.0};
				second.corners[corner] = turned(second.corners[corner], east) + turned({5000.0, 0.0}, west) + Vec2d{-2000.0, 0.0};
			}
			(void)floorOf(store, first);
			(void)floorOf(store, second);
			const Vec2d from = first.corners[1];
			const Vec2d to = second.corners[3];
			const auto [frame, drawnRing] = drawnRectangle(store, rectangle(from.x, from.y, to.x, to.y));
			const Ring placed = store.fitted(frame, store.fittedRectangle(frame, drawnRing, true));
			ASSERT_EQ(ConstructionValidator(rules(), store, frame).validateRing(placed, "Wood").code, ValidationCode::Ok);
			ASSERT_TRUE(store.commitFoundation(frame, placed, "Wood").ok());
			for (const FoundationId floor : {store.foundations()[0].id, store.foundations()[1].id, store.foundations()[2].id}) {
				store.setState(floor, FoundationState::Built);
			}
			(void)store.mergeTouching({});
			EXPECT_EQ(store.foundations().size(), 1U) << describe(store);
		}
	}

	// A rectangle drawn beside a house turned from it joins it wherever along the house its corner is, up to the snap's
	// distance off the edge.
	TEST_F(FloorMergeTest, ARectangleOffATurnedNeighboursEdgeJoinsIt) {
		for (const double degrees : {0.2, 1.0, 2.5, -2.0}) {
			for (const double off : {-49.0, -30.0, -5.0, 5.0, 30.0, 49.0}) {
				SCOPED_TRACE(std::to_string(degrees) + " degrees, " + std::to_string(off) + " mm off");
				ConstructionWorld store;
				Plan			  house = rectangle(-6000, -4500, 0, 4500);
				for (Vec2d& corner : house.corners) {
					corner = turned(corner, degrees);
				}
				(void)floorOf(store, house);
				const auto [frame, drawnRing] = drawnRectangle(store, rectangle(off, 0, off + 4000, 3000));
				const Ring placed = store.fitted(frame, store.fittedRectangle(frame, drawnRing, true));
				ASSERT_EQ(ConstructionValidator(rules(), store, frame).validateRing(placed, "Wood").code, ValidationCode::Ok);
				ASSERT_TRUE(store.commitFoundation(frame, placed, "Wood").ok());
				store.setState(store.foundations()[0].id, FoundationState::Built);
				store.setState(store.foundations()[1].id, FoundationState::Built);
				(void)store.mergeTouching({});
				EXPECT_EQ(store.foundations().size(), 1U) << describe(store);
			}
		}
	}

	// A floor drawn freely in line with a house that leans a little, its free corners on the guides from the house's, touches
	// it all along and joins it into one straight-sided floor.
	TEST_F(FloorMergeTest, AFloorDrawnAlongALeaningHousesGuidesJoinsIt) {
		for (const double degrees : {0.134, -0.134, 0.9, -0.9}) {
			for (const double wide : {3000.0, 7500.0}) {
				SCOPED_TRACE(std::to_string(degrees) + " degrees, " + std::to_string(wide) + " mm wide");
				ConstructionWorld store;
				Plan			  house = rectangle(0, 0, 8000, 6000);
				for (Vec2d& corner : house.corners) {
					corner = turned(corner, degrees);
				}
				(void)floorOf(store, house);
				const world::Frame& frame = construction::test::drawing::landingFrame();
				const Ring			its = inFrame(frame, store, store.foundations().front())->outer;
				const snap_test::WorldSnaps engine(ConstructionRegistry::Get().snapping(), store, frame);
				const DrawingAids	guides{.alignToExistingBuildings = true, .guidesFromNorthAndSouth = true};
				const auto			westOf = [&](const Vec2i64& corner, double off) {
					 const Vec2i64 pointer = world::rounded(corner, turned({-wide, off}, degrees));
					 return committedPoint(engine.snap({}, metersFloatOf(pointer), {.aids = guides}));
				};
				const Ring drawnRing{westOf(its[0], 50.0), its[0], its[3], westOf(its[3], -50.0)};
				const auto offLine = [](const Vec2i64& point, const Vec2i64& start, const Vec2i64& end) {
					const Vec2d run = world::differenceMillimeters(start, end);
					const Vec2d offset = world::differenceMillimeters(start, point);
					return std::abs(offset.x * run.y - offset.y * run.x) / geometry::length(run);
				};
				EXPECT_LE(offLine(drawnRing[0], its[0], its[1]), 2.0);
				EXPECT_LE(offLine(drawnRing[3], its[3], its[2]), 2.0);
				const Ring placed = store.fitted(frame, drawnRing);
				EXPECT_EQ(placed, drawnRing) << "nothing to close";
				ASSERT_EQ(ConstructionValidator(rules(), store, frame).validateRing(placed, "Wood").code, ValidationCode::Ok);
				ASSERT_TRUE(store.commitFoundation(frame, placed, "Wood").ok());
				store.setState(store.foundations()[0].id, FoundationState::Built);
				store.setState(store.foundations()[1].id, FoundationState::Built);
				(void)store.mergeTouching({});
				ASSERT_EQ(store.foundations().size(), 1U);
				EXPECT_EQ(store.foundations().front().ringMillimeters.size(), 4U) << describe(store);
			}
		}
	}

	// A shape that touches a neighbour at one point and parts from it at less than the smallest corner leaves a wedge
	// nobody could walk into, and never joins: it is refused, and one that parts at that angle or more is taken.
	TEST_F(FloorMergeTest, AWedgeBesideANeighbourIsRefused) {
		ConstructionWorld store;
		(void)floorOf(store, rectangle(0, 0, 4000, 8000));
		for (const double low : {0.0, 1000.0}) {
			for (const int degrees : {10, 15, 20, 25, 29, 31, 35}) {
				const double lean = 5000.0 * std::tan(degrees * std::numbers::pi / 180.0);
				const Plan	 wedge{{{4000, low}, {9000, low}, {9000, low + 5000}, {4000 + lean, low + 5000}}, {}};
				EXPECT_EQ(verdict(store, wedge), degrees < 30 ? ValidationCode::JoinedAngleTooSharp : ValidationCode::Ok) << degrees << " degrees from " << low;
			}
		}
	}

	// One verdict for a floor beside the ones there, and that its commit does as the verdict says.
	#define EXPECT_VERDICT(store, plan, code) EXPECT_EQ(verdict(store, plan), code) << validationReason(verdict(store, plan))

	// The floor that closes a ring is held to the shape rules in the courtyard it leaves, wherever the ring is, however it
	// is turned, drawn a hair off the others, and whether they are built or planned; what is taken is one floor once built.
	TEST_F(FloorMergeTest, AFloorClosingARingIsJudgedByTheCourtyardItLeaves) {
		using Corners = std::vector<Vec2d>;
		const auto box = [](double lowX, double lowY, double highX, double highY) {
			return Corners{{lowX, lowY}, {highX, lowY}, {highX, highY}, {lowX, highY}};
		};
		struct Case {
			const char*			 name;
			std::vector<Corners> standing;
			Corners				 closing;
			ValidationCode		 code;
		};
		const auto threeSides = [&box](double width, double depth) {
			return std::vector<Corners>{
				box(0, 0, width + 8000, 4000), box(0, 4000, 4000, depth + 4000), box(width + 4000, 4000, width + 8000, depth + 4000)
			};
		};
		const auto closing = [&box](double width, double depth) {
			return box(0, depth + 4000, width + 8000, depth + 8000);
		};
		const std::vector<Case> cases{
			{"a courtyard", threeSides(4000, 6000), closing(4000, 6000), ValidationCode::Ok},
			{"nearly the least courtyard", threeSides(2050, 2050), closing(2050, 2050), ValidationCode::Ok},
			{"too little open ground", threeSides(1500, 2000), closing(1500, 2000), ValidationCode::HoleTooSmall},
			{"a slit",
			 threeSides(5000, 3000),
			 {{0, 7000}, {4000, 7000}, {4000, 4900}, {9000, 4900}, {9000, 7000}, {13000, 7000}, {13000, 11000}, {0, 11000}},
			 ValidationCode::JoinedEdgesTooClose},
			{"a sharp corner of open ground",
			 {box(0, 0, 12000, 4000), box(0, 4000, 4000, 12000)},
			 {{12000, 4000}, {12000, 12000}, {4000, 12000}, {4000, 10000}, {9000, 4000}},
			 ValidationCode::Ok},
			{"a sharper one",
			 {box(0, 0, 12000, 4000), box(0, 4000, 4000, 12000)},
			 {{12000, 4000}, {12000, 12000}, {4000, 12000}, {4000, 10000}, {6500, 4000}},
			 ValidationCode::JoinedAngleTooSharp},
			{"closed at one point",
			 {box(0, 0, 12000, 4000), box(0, 4000, 4000, 10000), box(0, 10000, 8000, 14000)},
			 box(8000, 4000, 12000, 10000),
			 ValidationCode::MeetsItselfAtOnePoint},
			{"left open", threeSides(4000, 6000), box(0, 10000, 6500, 14000), ValidationCode::Ok},
		};
		for (const world::test::TestPlace& place : world::test::kTestPlaces) {
			const world::Frame there = world::Frame::at(construction::test::buildableAt(place));
			for (const construction::test::Lay& lay : construction::test::kLays) {
				for (const Case& each : cases) {
					for (const bool built : {false, true}) {
						SCOPED_TRACE(
							std::string(each.name) + ", " + std::string(place.name) + ", " + std::to_string(lay.degrees) + " degrees" +
							(built ? ", built" : "")
						);
						ConstructionWorld store;
						const auto		  ringOf = [&](const Corners& corners, double off) {
							   Ring ring;
							   for (const Vec2d& corner : corners) {
								   ring.push_back(lay.point(corner.x + off, corner.y - off));
							   }
							   return store.fitted(there, ring);
						};
						double off = 0.0;
						for (const Corners& corners : each.standing) {
							const CommitResult floor = store.commitFoundation(there, ringOf(corners, off), "Wood");
							ASSERT_TRUE(floor.ok()) << static_cast<int>(floor.status);
							if (built) {
								store.setState(floor.id, FoundationState::Built);
							}
							off += 9.0;
						}
						(void)store.mergeTouching({});
						const Ring					drawnRing = ringOf(each.closing, -11.0);
						const ConstructionValidator validator(rules(), store, there);
						const ValidationCode		code = validator.validateRing(drawnRing, "Wood").code;
						ASSERT_EQ(code, each.code) << validationReason(code);
						const CommitResult last = store.commitFoundation(there, drawnRing, "Wood");
						EXPECT_EQ(last.status == CommitStatus::NoOneOutline, each.code == ValidationCode::MeetsItselfAtOnePoint);
						if (code != ValidationCode::Ok) {
							continue;
						}
						std::vector<FoundationId> floors;
						for (const Foundation& floor : store.foundations()) {
							floors.push_back(floor.id);
						}
						for (const FoundationId floor : floors) {
							store.setState(floor, FoundationState::Built);
						}
						(void)store.mergeTouching({});
						EXPECT_EQ(store.foundations().size(), 1U) << describe(store);
					}
				}
			}
		}
	}

	// A floor closing a ring over two arms that end up to 5 cm apart bends to meet both, whichever was placed first.
	TEST_F(FloorMergeTest, AFloorClosingOverUnevenArmsMeetsBothInEitherOrder) {
		for (const world::test::TestPlace& place : world::test::kTestPlaces) {
			const world::Frame there = world::Frame::at(construction::test::buildableAt(place));
			for (const construction::test::Lay& lay : construction::test::kLays) {
				for (const double off : {30.0, -30.0, 12.0, -12.0, 45.0, -45.0}) {
					for (const bool westIsOff : {false, true}) {
						SCOPED_TRACE(
							std::string(place.name) + ", " + std::to_string(lay.degrees) + " degrees, " + (westIsOff ? "west " : "east ") +
							std::to_string(off) + " mm off"
						);
						const Ring		  west = lay.rectangle(0, 4000, 4000, 10000 + (westIsOff ? off : 0.0));
						const Ring		  east = lay.rectangle(8000, 4000, 12000, 10000 + (westIsOff ? 0.0 : off));
						const Ring		  closing = lay.chain({{0, 10000}, {12000, 10000}, {12000, 14000}, {0, 14000}});
						std::vector<Ring> placed;
						for (const bool westFirst : {true, false}) {
							ConstructionWorld store;
							for (const Ring& arm : {westFirst ? west : east, westFirst ? east : west}) {
								const CommitResult floor = store.commitFoundation(there, arm, "Wood");
								ASSERT_TRUE(floor.ok());
							}
							placed.push_back(store.fitted(there, closing));
							ASSERT_EQ(
								ConstructionValidator(rules(), store, there).validateRing(placed.back(), "Wood").code, ValidationCode::Ok
							) << (westFirst ? "west first" : "east first");
							ASSERT_TRUE(store.commitFoundation(there, placed.back(), "Wood").ok());
							for (const FoundationId floor :
								 {store.foundations()[0].id, store.foundations()[1].id, store.foundations()[2].id}) {
								store.setState(floor, FoundationState::Built);
							}
							(void)store.mergeTouching({});
							EXPECT_EQ(store.foundations().size(), 1U) << describe(store);
						}
						EXPECT_EQ(placed[0], placed[1]);
					}
				}
			}
		}
	}

	TEST_F(FloorMergeTest, ABuildingStaysWithinReachOfWhereItBegan) {
		ConstructionWorld store;
		double			  east = 0.0;
		for (; east + 4000.0 <= 1980000.0; east += 60000.0) {
			(void)floorOf(store, rectangle(east, 0, east + 4000, 4000));
		}
		ASSERT_EQ(store.structures().size(), 1U);
		east = 1980000.0;
		(void)floorOf(store, rectangle(east, 0, east + 4000, 4000));
		EXPECT_VERDICT(store, rectangle(east + 4000, 0, 1999000, 4000), ValidationCode::Ok);
		EXPECT_VERDICT(store, rectangle(east + 4000, 0, 2001000, 4000), ValidationCode::TooFarFromStart);
	}

	// Stairs down to the right on a flat foot `width` long, 4 + 2 * steps corners; upside down below the line.
	Plan stairs(int steps, double width, bool below) {
		Plan plan;
		const double side = below ? -1.0 : 1.0;
		plan.corners = {{0, 0}, {width, 0}};
		double right = width;
		double height = 3000.0;
		for (int step = 0; step < steps; ++step) {
			plan.corners.push_back({right, side * height});
			right -= 1500.0;
			plan.corners.push_back({right, side * height});
			height += 1500.0;
		}
		plan.corners.push_back({right, side * height});
		plan.corners.push_back({0, side * height});
		if (below) {
			std::ranges::reverse(plan.corners);
		}
		plan.walled.assign(plan.corners.size(), false);
		return plan;
	}

	TEST_F(FloorMergeTest, TheJoinedOutlineKeepsTheShapeRules) {
		{
			ConstructionWorld store;
			(void)floorOf(store, stairs(7, 15000, false));
			EXPECT_VERDICT(store, stairs(7, 15000, true), ValidationCode::Ok);
			// The most corners are one drawing's: what joins may come to more.
			EXPECT_VERDICT(store, stairs(8, 15000, true), ValidationCode::Ok);
			(void)floorOf(store, stairs(8, 15000, true));
			EXPECT_TRUE(allBuilt(store).keptApart.empty());
			ASSERT_EQ(store.foundations().size(), 1U);
			EXPECT_GT(store.foundations().front().ringMillimeters.size(), static_cast<std::size_t>(rules().maxPoints));
			// One drawing past it is refused still.
			EXPECT_VERDICT(store, stairs(16, 30000, true), ValidationCode::TooManyPoints);
		}
		{
			ConstructionWorld store;
			// At the least distance to the millimetre, so in the building's own numbers, as the tools are.
			const world::Frame& frame = construction::test::drawing::landingFrame();
			ASSERT_TRUE(store.commitFoundation(frame, millimetersOf(rectangle(0, 0, 4000, 4000)), "Wood").ok());
			ASSERT_EQ(store.structures().front().frame, frame);
			for (const auto& [low, code] : {std::pair{1000.0, ValidationCode::Ok}, std::pair{-3000.0, ValidationCode::Ok}, std::pair{800.0, ValidationCode::JoinedEdgesTooClose}, std::pair{-3200.0, ValidationCode::JoinedEdgesTooClose}}) {
				const Ring beside = store.fitted(frame, millimetersOf(rectangle(4000, low, 8000, low + 4000)));
				EXPECT_EQ(ConstructionValidator(rules(), store, frame).validateRing(beside, "Wood").code, code) << low;
			}
		}
		{
			ConstructionWorld store;
			(void)floorOf(store, rectangle(0, 0, 6000, 6000));
			const auto leaning = [](double top) {
				return Plan{{{6000, 0}, {13000, 0}, {13000, 9000}, {top, 9000}, {6000, 3000}}, std::vector<bool>(5, false)};
			};
			EXPECT_VERDICT(store, leaning(10000), ValidationCode::Ok);
			EXPECT_VERDICT(store, leaning(8000), ValidationCode::JoinedAngleTooSharp);
		}
		{
			ConstructionWorld store;
			(void)floorOf(store, rectangle(0, 0, 50000, 40000));
			EXPECT_VERDICT(store, rectangle(0, 40000, 50000, 50000), ValidationCode::Ok);
			EXPECT_VERDICT(store, rectangle(0, 40000, 50000, 50500), ValidationCode::JoinedAreaTooLarge);
		}
	}

	// A foundation faced a little differently is drawn a few centimetres off its neighbour's edge; it is put on it.
	TEST_F(FloorMergeTest, ASmallGapIsClosedAsTheFloorIsPlaced) {
		ConstructionWorld store;
		const FoundationId first = floorOf(store, rectangle(0, 0, 6000, 6000));
		EXPECT_VERDICT(store, rectangle(6060, 0, 10000, 6000), ValidationCode::TooCloseToFoundation);
		const Plan turnedAway{{{6000, 0}, {10000, 0}, {10000, 6000}, {6045, 6000}}, std::vector<bool>(4, false)};
		EXPECT_VERDICT(store, turnedAway, ValidationCode::Ok);
		const FoundationId second = floorOf(store, turnedAway);
		store.setState(first, FoundationState::Built);
		store.setState(second, FoundationState::Built);
		EXPECT_EQ(store.mergeTouching({}).floors.size(), 1U);
		EXPECT_EQ(store.foundations().front().ringMillimeters.size(), 4U);
	}

	// A corner a tenth of a millimetre off its neighbour's edge and the next 3 or 4 off it: which outline is taken first, the
	// older as it is drawn or the younger as it is built, doesn't change that they are one.
	TEST_F(FloorMergeTest, FloorsWithCornersOffTheLineAreOneWhicheverIsFirst) {
		const std::vector<std::pair<Plan, Plan>> pairs{
			{{{{10, 4788}, {-2805, 3735}, {-1753, 926}, {1069, 1973}}, {}}, {{{-6963, 3447}, {-5850, 460}, {-2106, 1869}, {-3234, 4862}}, {}}},
			{{{{1645, 4657}, {-3325, 5163}, {-3955, -826}, {1038, -1312}}, {}}, {{{-7010, 8349}, {-7547, 3368}, {-3556, 2966}, {-3040, 7953}}, {}}},
		};
		for (const auto& [one, other] : pairs) {
			for (const auto& [first, second] : {std::pair{one, other}, std::pair{other, one}}) {
				ConstructionWorld store;
				(void)floorOf(store, first);
				EXPECT_VERDICT(store, second, ValidationCode::Ok);
				(void)floorOf(store, second);
				EXPECT_TRUE(allBuilt(store).keptApart.empty());
				EXPECT_EQ(store.foundations().size(), 1U) << describe(store);
			}
		}
	}

	// A side with corners a millimetre or two out from the straight: a union drops those under a millimetre, and the walls
	// flush with them would be moved for it, a little further at every merge.
	TEST_F(FloorMergeTest, AMergeElsewhereMovesNoWallOfABentSide) {
		ConstructionWorld  store;
		const FoundationId bent = floorOf(store, {{{0, 0}, {3830, 3214}, {1259, 6278}, {-18, 5207}, {-1294, 4135}, {-2571, 3064}}, {}});
		(void)floorOf(store, {{{3830, 3214}, {6894, 5785}, {4966, 8083}, {1902, 5512}}, {}});
		const std::vector<Vec2d> points{{1246, 6134}, {36, 5121}, {-1247, 4041}, {-2427, 3052}};
		for (std::size_t point = 0; point + 1 < points.size(); ++point) {
			wallAt(store, bent, points[point], points[point + 1]);
		}
		const std::vector<Vertex> before = store.vertices();
		EXPECT_EQ(allBuilt(store).floors.size(), 1U);
		EXPECT_TRUE(std::ranges::equal(before, store.vertices(), {}, &Vertex::millimeters, &Vertex::millimeters)) << describe(store);
	}

	// Two floors built one after the other beside a third: the straight side the first two make keeps the corner it needs to
	// touch the third, 3 mm off it.
	TEST_F(FloorMergeTest, ASideMadeStraightStillTouchesWhatLeansOnIt) {
		const std::vector<Plan> plans{
			{{{2740, -4324}, {9443, -4429}, {9487, -1025}, {2791, -920}}, {}},
			{{{9524, 1174}, {9472, -2224}, {12973, -2285}, {13025, 1116}}, {}},
			{{{9413, -6226}, {12908, -6288}, {12973, -2285}, {9472, -2224}}, {}},
		};
		std::vector<std::size_t> order{0, 1, 2};
		do {
			ConstructionWorld		  store;
			std::vector<FoundationId> floors;
			for (const Plan& plan : plans) {
				EXPECT_VERDICT(store, plan, ValidationCode::Ok);
				floors.push_back(floorOf(store, plan));
			}
			for (const std::size_t index : order) {
				buildHouse(store, floors[index]);
			}
			EXPECT_EQ(store.foundations().size(), 1U) << describe(store);
		} while (std::ranges::next_permutation(order).found);
	}

	// Three houses at a point, two of them back to back there: the wall that closed against one whose stretch goes to the
	// longer wall beside it is joined to that wall, whichever two are one first.
	TEST_F(FloorMergeTest, AWallThatClosedAgainstAStretchNowGoneIsStillJoined) {
		ConstructionWorld  plans;
		const FoundationId west = floorOf(plans, {{{-1856, 1618}, {-3090, -1685}, {2539, -3773}, {3779, -470}}, {}});
		const FoundationId east = floorOf(plans, {{{8456, -2227}, {3779, -470}, {2539, -3773}, {7214, -5526}}, {}});
		const FoundationId south = floorOf(plans, {{{-1099, -5513}, {3583, -7260}, {4591, -4542}, {2539, -3773}, {-114, -2789}}, {}});
		const auto		   walls = [&plans](FoundationId floor, const std::vector<Vec2d>& points) {
			for (std::size_t point = 0; point + 1 < points.size(); ++point) {
				wallAt(plans, floor, points[point], points[point + 1], "Heavy");
			}
		};
		walls(west, {{2450, -3578}, {3583, -559}});
		walls(east, {{8260, -2316}, {7125, -5330}, {4860, -4481}, {2735, -3684}});
		walls(south, {{-905, -5423}, {-23, -2985}, {4396, -4631}, {3493, -7064}, {-905, -5423}});
		std::vector<FoundationId> order{west, east, south};
		do {
			ConstructionWorld store = plans;
			for (const FoundationId floor : order) {
				buildHouse(store, floor);
			}
			EXPECT_EQ(store.foundations().size(), 1U) << describe(store);
		} while (std::ranges::next_permutation(order).found);
	}

	// A pair that joins costs the rest of the colony nothing: no other floor, wall, or id of theirs changes.
	TEST_F(FloorMergeTest, AMergeLeavesTheOtherHousesAsTheyWere) {
		ConstructionWorld store;
		const Plan		  apart = rectangle(20000, 0, 25000, 4000, {true, true, true, true});
		wallsOf(store, apart, floorOf(store, apart));
		const Plan		   westPlan = rectangle(0, 0, 5000, 4000, {true, true, true, true});
		const Plan		   eastPlan = rectangle(5000, 0, 9000, 4000, {true, true, true, true});
		const FoundationId west = floorOf(store, westPlan);
		wallsOf(store, westPlan, west);
		wallsOf(store, eastPlan, floorOf(store, eastPlan));
		const Plan last = rectangle(-9000, 0, -4000, 4000, {true, true, true, true});
		wallsOf(store, last, floorOf(store, last));
		const ConstructionWorld before = store;
		EXPECT_EQ(allBuilt(store).floors.size(), 1U);
		EXPECT_EQ(store.foundations().size(), 3U);
		EXPECT_TRUE(std::ranges::is_sorted(store.segments(), {}, &WallSegment::id));
		EXPECT_TRUE(std::ranges::is_sorted(store.vertices(), {}, &Vertex::id));
		for (const WallSegment& wall : before.segments()) {
			if (before.get(wall.hostFoundation)->structure == before.get(west)->structure) {
				continue;
			}
			const WallSegment* now = store.getSegment(wall.id);
			ASSERT_NE(now, nullptr);
			EXPECT_EQ(now->hostFoundation, wall.hostFoundation);
			EXPECT_EQ(store.getVertex(now->v0)->millimeters, before.getVertex(wall.v0)->millimeters);
			EXPECT_EQ(store.getVertex(now->v1)->millimeters, before.getVertex(wall.v1)->millimeters);
		}
	}

	// A wall on no floor, freestanding or left when its floor went, is no part of any join: a door on it is judged by the wall
	// alone, and the floors beside it become one as they would without it.
	TEST_F(FloorMergeTest, AWallWithNoFloorIsNoPartOfAJoin) {
		const std::string thickness = ConstructionRegistry::Get().defaultOpeningThickness();
		for (const bool floorWent : {false, true}) {
			SCOPED_TRACE(floorWent ? "its floor went" : "freestanding");
			ConstructionWorld  store;
			const Plan		   westPlan = rectangle(0, 0, 5000, 4000, {true, true, true, true});
			const Plan		   eastPlan = rectangle(5000, 0, 9000, 4000, {true, true, true, true});
			const FoundationId west = floorOf(store, westPlan);
			const FoundationId gone = floorWent ? floorOf(store, rectangle(-9000, 0, -2000, 4000)) : kInvalidFoundation;
			wallAt(store, gone, {-8000, 2000}, {-3000, 2000});
			const SegmentId alone = store.segments().front().id;
			if (floorWent) {
				ASSERT_TRUE(store.removeFoundation(gone));
			}
			const ConstructionValidator validator(rules(), store, construction::test::landingFrame());
			EXPECT_TRUE(validator.validateNewOpening(alone, 0.5F, "Door", "Wood", thickness).ok());
			EXPECT_TRUE(store.joinsWhole({gone}));

			wallsOf(store, westPlan, west);
			wallsOf(store, eastPlan, floorOf(store, eastPlan));
			EXPECT_TRUE(store.joinsWhole({west}));
			EXPECT_EQ(allBuilt(store).floors.size(), 1U);
			EXPECT_EQ(store.foundations().size(), 1U);
			EXPECT_NE(store.getSegment(alone), nullptr);
		}
	}

	// A wall that comes to a neighbour's at a slant runs on to it, and there it would stand in a door's margin. The two
	// foundations could not be one, so whichever of the two comes second is refused, one of them with a part coming off or not.
	TEST_F(FloorMergeTest, WhatWouldKeepTwoFoundationsApartIsRefusedAsItIsDrawn) {
		for (const bool partComingOff : {false, true}) {
			ConstructionWorld  store;
			const FoundationId west = floorOf(store, rectangle(0, 0, 5500, 6000));
			const FoundationId east = floorOf(store, {{{5500, 1000}, {8500, 0}, {8500, 6000}, {5500, 6000}}, {}});
			store.setState(west, FoundationState::Built);
			if (partComingOff) {
				ASSERT_TRUE(construction::test::commitRemoval(
					store, west, construction::test::drawing::points({{0, 0}, {2000, 0}, {2000, 2000}, {0, 2000}}),
					construction::test::drawing::points({{2000, 0}, {5500, 0}, {5500, 6000}, {0, 6000}, {0, 2000}, {2000, 2000}})
				).ok());
			}
			const std::string thickness = ConstructionRegistry::Get().defaultOpeningThickness();
			const auto		  along = [](double y) { return static_cast<float>((y - 77.0) / 5846.0); };
			wallAt(store, west, {5423, 77}, {5423, 5923}, "Light");
			const SegmentId straight = store.segments().front().id;

			ConstructionWorld slantFirst = store;
			wallAt(slantFirst, east, {5577, 2400}, {8000, 700}, "Light");
			const ConstructionValidator doorAfter(rules(), slantFirst, construction::test::drawing::landingFrame());
			EXPECT_EQ(doorAfter.validateNewOpening(straight, along(3260), "Door", "Wood", thickness).code, ValidationCode::OpeningOntoWall) << partComingOff;
			EXPECT_TRUE(doorAfter.validateNewOpening(straight, along(3400), "Door", "Wood", thickness).ok()) << partComingOff;

			for (const auto& [door, code] : {std::pair{3260.0, ValidationCode::MissesNeighboursWall}, std::pair{3400.0, ValidationCode::Ok}}) {
				ConstructionWorld doorFirst = store;
				(void)doorFirst.addOpening(straight, along(door), "Door", "Wood", thickness);
				ConstructionWorld after = doorFirst;
				wallAt(after, east, {5577, 2400}, {8000, 700}, "Light");
				const std::int64_t half = ConstructionRegistry::Get().getThicknessPreset("Wood", "Light")->halfThicknessMm;
				const SeamVerdict  slant = ConstructionValidator(rules(), doorFirst, construction::test::drawing::landingFrame())
											  .checkSeamClosures(after, {{.start = {5577, 2400}, .end = {8000, 700}, .halfThicknessMm = half, .host = east}});
				EXPECT_EQ(slant.result.code, code) << partComingOff << " " << door;
			}
		}
	}

	// A door exactly its margin from its wall's end, and a neighbour's wall that joins further along: splitting the wall there
	// rounds the door's place, and that alone keeps no two foundations apart.
	TEST_F(FloorMergeTest, ADoorAtItsMarginKeepsNothingApart) {
		const double width = ConstructionRegistry::Get().getOpeningType("Door")->widthMeters;
		for (double joinedAt = 2500.0; joinedAt < 4500.0; joinedAt += 97.0) {
			ConstructionWorld  store;
			const FoundationId west = floorOf(store, rectangle(0, 0, 5500, 6000));
			const FoundationId east = floorOf(store, rectangle(5500, 0, 8500, 6000));
			wallAt(store, west, {5423, 77}, {5423, 5923}, "Light");
			wallAt(store, east, {5577, joinedAt}, {8423, joinedAt}, "Light");
			const SegmentId straight = store.segments().front().id;
			const auto		range = openingRange(store, straight, width, rules().openingMarginMeters);
			ASSERT_TRUE(range.has_value());
			(void)store.addOpening(straight, range->minT, "Door", "Wood", ConstructionRegistry::Get().defaultOpeningThickness());
			EXPECT_TRUE(store.joinsWhole({east})) << joinedAt;
		}
	}

	// Two foundations a few millimetres over one another put the walls flush either side nearer than a flush pair: they are
	// back to back all the same, and become one.
	TEST_F(FloorMergeTest, WallsNearerThanAFlushPairAreOne) {
		ConstructionWorld  plans;
		const FoundationId south = floorOf(plans, {{{-5588, -6098}, {-2347, -8617}, {414, -5070}, {-2816, -2548}}, {}});
		const FoundationId west = floorOf(plans, {{{-2816, -2548}, {-4796, -1017}, {-7558, -4567}, {-5588, -6098}}, {}});
		const FoundationId north = floorOf(plans, {{{786, 472}, {-1896, 2552}, {-4796, -1017}, {-2033, -3159}}, {}});
		const auto		   walls = [&plans](FoundationId floor, const std::vector<Vec2d>& points, const char* thickness) {
			for (std::size_t point = 0; point + 1 < points.size(); ++point) {
				wallAt(plans, floor, points[point], points[point + 1], thickness);
			}
		};
		walls(west, {{-5606, -5955}, {-7415, -4549}, {-4778, -1160}, {-2959, -2566}, {-5606, -5955}}, "Standard");
		walls(south, {{-5445, -6080}, {-2798, -2691}, {271, -5088}, {-2365, -8474}, {-5445, -6080}}, "Standard");
		walls(north, {{-4687, -1004}, {-2047, -3051}}, "Light");
		std::vector<FoundationId> order{south, west, north};
		do {
			ConstructionWorld store = plans;
			for (const FoundationId floor : order) {
				buildHouse(store, floor);
			}
			EXPECT_EQ(store.foundations().size(), 1U) << describe(store);
		} while (std::ranges::next_permutation(order).found);
	}

	// Foundations drawn at the whole touch tolerance of a line that a merge then bends by a millimetre.
	TEST_F(FloorMergeTest, AMergesRoundingTakesNoNeighbourOutOfReach) {
		const std::vector<Plan> plans{
			{{{4227, -6167}, {1813, -1675}, {-3022, -4297}, {-598, -8784}}, {}},
			{{{-325, -4}, {841, -2202}, {6126, 639}, {4951, 2846}}, {}},
			{{{8342, 1823}, {5823, 6486}, {3615, 5313}, {4951, 2846}, {6126, 639}}, {}},
			{{{9218, 2315}, {8342, 1823}, {6126, 639}, {4392, -293}, {6740, -4707}, {11585, -2104}}, {}},
		};
		std::vector<std::size_t> order{0, 1, 2, 3};
		do {
			ConstructionWorld		  store;
			std::vector<FoundationId> floors;
			for (const Plan& plan : plans) {
				EXPECT_VERDICT(store, plan, ValidationCode::Ok);
				floors.push_back(floorOf(store, plan));
			}
			for (const std::size_t index : order) {
				buildHouse(store, floors[index]);
			}
			EXPECT_EQ(store.foundations().size(), 1U) << describe(store);
		} while (std::ranges::next_permutation(order).found);
	}

	TEST_F(FloorMergeTest, FloorsThatStayTwo) {
		const auto built = [](ConstructionWorld& store, FoundationId floor) { store.setState(floor, FoundationState::Built); };
		{ // at a corner only
			ConstructionWorld store;
			built(store, floorOf(store, rectangle(0, 0, 4000, 4000)));
			EXPECT_VERDICT(store, rectangle(4000, 4000, 8000, 8000), ValidationCode::Ok);
			built(store, floorOf(store, rectangle(4000, 4000, 8000, 8000)));
			EXPECT_TRUE(store.mergeTouching({}).empty());
			EXPECT_EQ(store.foundations().size(), 2U);
		}
		{ // two materials
			ConstructionWorld store;
			built(store, floorOf(store, rectangle(0, 0, 4000, 4000)));
			built(store, construction::test::commitFoundation(store, construction::test::drawing::points(millimetersOf(rectangle(4000, 0, 8000, 4000))), "Stone").id);
			EXPECT_TRUE(store.mergeTouching({}).empty());
		}
		// While something is pending on one, and one when it is done.
		ConstructionWorld  store;
		const FoundationId west = floorOf(store, rectangle(0, 0, 6000, 4000));
		const FoundationId east = floorOf(store, rectangle(6000, 0, 12000, 4000));
		built(store, west);
		EXPECT_TRUE(store.mergeTouching({}).empty()) << "the other is a blueprint";
		built(store, east);
		EXPECT_TRUE(store.mergeTouching({.floorOrderedDown = [east](const Foundation& floor) { return floor.id == east; }}).empty()) << "ordered down";
		const RemovalCommitResult removal = construction::test::commitRemoval(
			store, east, construction::test::drawing::points({{10000, 0}, {12000, 0}, {12000, 4000}, {10000, 4000}}),
			construction::test::drawing::points({{6000, 0}, {10000, 0}, {10000, 4000}, {6000, 4000}})
		);
		ASSERT_TRUE(removal.ok());
		EXPECT_TRUE(store.mergeTouching({}).empty()) << "a part is coming off";
		ASSERT_EQ(store.completeRemoval(removal.id), CommitStatus::Ok);
		EXPECT_EQ(store.mergeTouching({}).floors.size(), 1U);
		constexpr double kPerimeterMeters = 28.0;
		EXPECT_NEAR(store.areaSquareMeters(west), 40.0, kPerimeterMeters * world::test::kPlaceRoundingMeters);
	}

	// Two rooms side by side, each walled whole: the two walls along the line are one, and its entity takes the other's.
	TEST_F(FloorMergeTest, WallsBackToBackBecomeOne) {
		ConstructionWorld store;
		const Plan		  westPlan = rectangle(0, 0, 5000, 4000, {true, true, true, true});
		const Plan		  eastPlan = rectangle(5000, 0, 9000, 4000, {true, true, true, true});
		const FoundationId west = floorOf(store, westPlan);
		const FoundationId east = floorOf(store, eastPlan);
		wallsOf(store, westPlan, west);
		wallsOf(store, eastPlan, east);
		buildWalls(store);
		ecs::EntityID entity = 100;
		std::vector<SegmentId> walls;
		for (const WallSegment& wall : store.segments()) {
			walls.push_back(wall.id);
		}
		for (const SegmentId wall : walls) {
			store.setSegmentEntity(wall, entity++);
		}
		store.setState(west, FoundationState::Built);
		store.setState(east, FoundationState::Built);
		const Merged merged = store.mergeTouching({});
		ASSERT_EQ(merged.handovers.size(), 1U);
		EXPECT_EQ(merged.handovers.front().reason, WallHandover::Reason::SideBySide);
		EXPECT_DOUBLE_EQ(merged.handovers.front().share, 1.0);
		EXPECT_EQ(store.segments().size(), 7U);
		expectOneSoundFloor(store);
		EXPECT_EQ(detectRooms(store).size(), 2U);

		// Modify's cut takes the joined part off again, and the walls on it.
		const world::Frame				   frame = construction::test::drawing::landingFrame();
		const FoundationModifyResult result = ConstructionValidator(rules(), store, frame)
												  .validateModify(west, {{5300, 0}, {5300, 4000}}, true, nullptr);
		ASSERT_TRUE(result.ok()) << validationReason(result.validation.code);
		EXPECT_FALSE(result.takenWalls.empty());
	}

	// Four floors round a courtyard, drawn in the plane and turned: north and south across its whole width, west and east
	// between them, those two `gap` millimetres short of the south one. North to south, then west, east.
	std::vector<Plan> ringOfFour(double width, double depth, double deep, double degrees, double gap, const std::vector<bool>& walled) {
		std::vector<Plan> plans{
			rectangle(0, 0, width, deep, walled),
			rectangle(0, depth - deep, width, depth, walled),
			rectangle(0, deep, deep, depth - deep - gap, walled),
			rectangle(width - deep, deep, width, depth - deep - gap, walled),
		};
		for (Plan& plan : plans) {
			for (Vec2d& corner : plan.corners) {
				corner = turned(corner, degrees);
			}
		}
		return plans;
	}

	// A ring of floors closes into one floor with one clean hole, whichever closes it, wherever it is on the planet and
	// however it is turned, with the last seam a hair open, and with floors begun so far apart that they are structures
	// of their own until the ring joins them.
	TEST_F(FloorMergeTest, ARingOfFloorsIsOneFloorRoundItsCourtyardInEveryOrder) {
		struct Shape {
			double width;
			double depth;
			double deep;
		};
		const Vec2d	 offset{321.0, -5000.0};
		std::size_t closed = 0;
		for (const world::test::TestPlace& place : world::test::kTestPlaces) {
			const world::Frame frame = world::Frame::at(construction::test::buildableAt(place));
			for (const Shape& shape : {Shape{12000, 14000, 4000}, Shape{90000, 80000, 5000}}) {
				// The small ring is drawn in one frame, as beside a building; the large one's floors each in their own.
				const bool oneFrame = shape.width < 64000;
				for (const double degrees : {17.3, -61.9}) {
					for (const double gap : {0.0, 3.0}) {
						SCOPED_TRACE(std::string(place.name) + ", " + std::to_string(shape.width) + " wide, " + std::to_string(degrees) + " degrees, gap " + std::to_string(gap));
						const std::vector<Plan>	 plans = ringOfFour(shape.width, shape.depth, shape.deep, degrees, gap, {});
						const double			 courtyard = (shape.width - 2.0 * shape.deep) * (shape.depth - 2.0 * shape.deep) / 1.0e6;
						std::vector<std::size_t> order{0, 1, 2, 3};
						do {
							ConstructionWorld		  store;
							std::vector<FoundationId> floors;
							for (const std::size_t index : order) {
								Ring ring;
								for (const Vec2d& corner : plans[index].corners) {
									ring.push_back(rounded(corner + offset));
								}
								const CommitResult result = oneFrame ? store.commitFoundation(frame, ring, "Wood") : construction::test::commitFoundation(store, frame.ring(ring), "Wood");
								ASSERT_TRUE(result.ok()) << static_cast<int>(result.status);
								floors.push_back(result.id);
							}
							// Built the other way round, every other time one by one.
							for (std::size_t index = floors.size(); index-- > 0;) {
								store.setState(floors[index], FoundationState::Built);
								if (closed % 2 == 0) {
									(void)store.mergeTouching({});
								}
							}
							(void)store.mergeTouching({});
							expectOneSoundFloor(store);
							const Foundation& floor = store.foundations().front();
							EXPECT_EQ(floor.id, *std::ranges::min_element(floors)) << "the oldest stays";
							ASSERT_EQ(floor.holesMillimeters.size(), 1U) << describe(store);
							EXPECT_EQ(floor.holes.size(), 1U);
							const auto its = [&](const Plan& drawnAs) {
								Ring ring;
								for (const Vec2d& corner : drawnAs.corners) {
									ring.push_back(rounded(turned(corner, degrees) + offset));
								}
								return store.structureFrame(floor.structure).millimeters(frame.ring(ring));
							};
							// Rounded in each frame it has been in, and moved by a seam's gap.
							EXPECT_LE(apart(floor.ringMillimeters, its(rectangle(0, 0, shape.width, shape.depth))), 6.0) << describe(store);
							EXPECT_LE(
								apart(floor.holesMillimeters[0], its(rectangle(shape.deep, shape.deep, shape.width - shape.deep, shape.depth - shape.deep))), 6.0
							) << describe(store);
							if (oneFrame) { // rounded once, so no corner is left standing out from a side
								EXPECT_EQ(floor.ringMillimeters.size(), 4U) << describe(store);
								EXPECT_EQ(floor.holesMillimeters[0].size(), 4U) << describe(store);
							}
							EXPECT_NEAR(-geometry::signedAreaSquareMeters(floor.holesMillimeters[0]), courtyard, 0.006 * shape.width / 1000.0);
							const Vec2d middle{shape.width * 0.5, shape.depth * 0.5};
							EXPECT_EQ(store.lowestFoundationAt(frame.point(rounded(turned(middle, degrees) + offset))), kInvalidFoundation);
							const std::uint64_t version = store.version();
							EXPECT_TRUE(store.mergeTouching({}).empty());
							EXPECT_EQ(store.version(), version);
							++closed;
							if (HasFailure()) {
								return;
							}
						} while (std::ranges::next_permutation(order).found);
					}
				}
			}
		}
		EXPECT_EQ(closed, world::test::kTestPlaces.size() * 2 * 2 * 2 * 24);
	}

	// The ring with walls: every floor walled round, or with one wall along each seam. Whatever closes it,
	// no wall is lost or moved, those along the hole are on the floor, and the rooms are as they were.
	TEST_F(FloorMergeTest, WallsAlongACourtyardStayWhenItsRingCloses) {
		const auto walled = [](bool low, bool right, bool high, bool left) { return std::vector<bool>{low, right, high, left}; };
		for (const bool everySide : {true, false}) {
			for (const double degrees : {0.0, 23.7, -112.4}) {
				for (const double gap : {0.0, 3.0}) {
					std::vector<Plan> plans = ringOfFour(14000, 15000, 4000, degrees, gap, walled(true, true, true, true));
					if (!everySide) {
						// The long floors keep their walls across the ends of the other two, which have none there.
						plans[2].walled = walled(false, true, false, true);
						plans[3].walled = walled(false, true, false, true);
					}
					std::vector<std::size_t> order{0, 1, 2, 3};
					do {
						SCOPED_TRACE(std::string(everySide ? "two walls a seam" : "one wall a seam") + ", " + std::to_string(degrees) + " degrees, gap " + std::to_string(gap) + ", last " + std::to_string(order.back()));
						ConstructionWorld		  store;
						std::vector<FoundationId> floors(4);
						for (const std::size_t index : order) {
							const CommitResult result = store.commitFoundation(construction::test::drawing::landingFrame(), millimetersOf(plans[index]), "Wood");
							ASSERT_TRUE(result.ok());
							floors[index] = result.id;
						}
						for (const std::size_t index : order) {
							wallsOf(store, plans[index], floors[index]);
						}
						buildWalls(store);
						const std::size_t rooms = detectRooms(store).size();
						EXPECT_GE(rooms, 4U);
						const ConstructionWorld drawn = store;
						for (const std::size_t index : order) {
							store.setState(floors[index], FoundationState::Built);
							const ConstructionWorld before = store;
							expectWallsKept(before, store, store.mergeTouching({}), inset);
						}
						expectOneSoundFloor(store);
						ASSERT_EQ(store.foundations().front().holesMillimeters.size(), 1U) << describe(store);
						EXPECT_EQ(store.foundations().front().holesMillimeters[0].size(), 4U) << describe(store);
						EXPECT_EQ(detectRooms(store).size(), rooms);
						if (HasFailure()) {
							ADD_FAILURE() << describe(drawn) << "\nbecame" << describe(store);
							return;
						}
					} while (std::ranges::next_permutation(order).found);
				}
			}
		}
	}

	// A floor built in a courtyard joins the one round it: one that fills it leaves no hole, and no sliver of one a hair
	// wide, one along a side leaves a smaller hole, one across it two, and one clear of its edges stays a floor of its own.
	TEST_F(FloorMergeTest, AFloorBuiltInACourtyardFillsWhatItCovers) {
		struct Case {
			Plan		infill;
			std::size_t floors;
			double		open;
			std::size_t holes;
		};
		const std::vector<Case> cases{
			{rectangle(4000, 4000, 8000, 10000), 1, 0.0, 0},
			{rectangle(4002, 4003, 7998, 9997), 1, 0.0, 0},
			{rectangle(4000, 4000, 8000, 7000), 1, 12.0, 1},
			{rectangle(4000, 4000, 6000, 7000), 1, 18.0, 1},
			{rectangle(4000, 6000, 8000, 8000), 1, 16.0, 2},
			{rectangle(5000, 5000, 7000, 9000), 2, 24.0, 1},
		};
		for (const double degrees : {0.0, 17.3, -61.9}) {
			for (const bool infillFirst : {false, true}) {
				for (const Case& each : cases) {
					SCOPED_TRACE(std::to_string(degrees) + " degrees, " + describe(std::vector<Plan>{Plan{each.infill.corners, {false, false, false, false}}}));
					std::vector<Plan> plans = ringOfFour(12000, 14000, 4000, degrees, 0.0, {});
					Plan			  infill = each.infill;
					for (Vec2d& corner : infill.corners) {
						corner = turned(corner, degrees);
					}
					plans.insert(infillFirst ? plans.begin() : plans.end(), infill);
					ConstructionWorld store;
					for (const Plan& plan : plans) {
						ASSERT_TRUE(store.commitFoundation(construction::test::drawing::landingFrame(), millimetersOf(plan), "Wood").ok());
					}
					(void)allBuilt(store);
					ASSERT_EQ(store.foundations().size(), each.floors) << describe(store);
					const auto holed = std::ranges::max_element(store.foundations(), {}, [&](const Foundation& floor) { return store.areaSquareMeters(floor.id); });
					EXPECT_EQ(holed->ringMillimeters.size(), 4U) << describe(store);
					EXPECT_EQ(holed->holesMillimeters.size(), each.holes) << describe(store);
					EXPECT_NEAR(static_cast<double>(store.areaSquareMeters(holed->id)), 12.0 * 14.0 - each.open, 0.08);
				}
			}
		}
	}

	// A wall flush along the courtyard and one that runs on from it in the same line, on two floors, are one wall.
	TEST_F(FloorMergeTest, AWallAlongAHoleRunsOnOverTheNextFloor) {
		for (const double degrees : {0.0, 23.7}) {
			ConstructionWorld		  store;
			std::vector<Plan>		  plans = ringOfFour(14000, 15000, 4000, degrees, 0.0, {false, false, false, false});
			std::vector<FoundationId> floors;
			for (const Plan& plan : plans) {
				floors.push_back(store.commitFoundation(construction::test::drawing::landingFrame(), millimetersOf(plan), "Wood").id);
			}
			// Along the courtyard's west edge, and on in the same line over the floor north of it.
			const double along = 4000.0 - inset;
			wallAt(store, floors[2], turned({along, 4000 + inset}, degrees), turned({along, 11000 - inset}, degrees));
			wallAt(store, floors[0], turned({along, inset}, degrees), turned({along, 4000 - inset}, degrees));
			(void)allBuilt(store);
			expectOneSoundFloor(store);
			ASSERT_EQ(store.foundations().front().holesMillimeters.size(), 1U);
			EXPECT_EQ(store.segments().size(), 1U) << "two that run on in one line are one" << describe(store);
		}
	}

	struct House {
		Plan		plan;
		const char* thickness;
	};
	using Ends = std::pair<Vec2d, Vec2d>;

	// Six houses in a block, their corners leaning, each floor built and joined in turn and walls built on what stands by then.
	class LeaningHousesTest : public FloorMergeTest {
	  protected:
		// The wall between two places, or kInvalidSegment.
		[[nodiscard]] SegmentId wallBetween(const Vec2d& from, const Vec2d& to) const {
			const auto isNear = [&](VertexId end, const Vec2d& place) {
				const Vec2i64 at = construction::test::drawing::landingFrame().millimeters(store.getVertex(end)->point);
				return std::hypot(static_cast<double>(at.x) - place.x, static_cast<double>(at.y) - place.y) < 5.0;
			};
			const auto wall = std::ranges::find_if(store.segments(), [&](const WallSegment& each) {
				return (isNear(each.v0, from) && isNear(each.v1, to)) || (isNear(each.v1, from) && isNear(each.v0, to));
			});
			return wall != store.segments().end() ? wall->id : kInvalidSegment;
		}

		// Draws `houses` with flush walls and builds their floors one by one, and the walls of `builtAfter`, by their ends, once
		// so many floors are.
		void build(const std::vector<House>& houses, const std::map<std::size_t, std::vector<Ends>>& builtAfter) {
			std::vector<FoundationId> floors;
			for (const House& house : houses) {
				floors.push_back(floorOf(store, house.plan));
				const world::Frame frame = store.structureFrame(store.get(floors.back())->structure);
				const Ring		   outline = store.get(floors.back())->ringMillimeters;
				const std::int64_t half = ConstructionRegistry::Get().getThicknessPreset("Wood", house.thickness)->halfThicknessMm;
				for (std::size_t edge = 0; edge < outline.size(); ++edge) {
					if (house.plan.walled[edge]) {
						const Vec2i64 from = outerFaceFlushCorner(outline, edge, half);
						const Vec2i64 to = outerFaceFlushCorner(outline, (edge + 1) % outline.size(), half);
						ASSERT_TRUE(store.commitSegment(frame, from, to, "Wood", house.thickness, floors.back(), store.version()).ok());
					}
				}
			}
			ASSERT_TRUE(store.joinsWhole(floors));
			SiteStates sites;
			sites.wallProgress = [](const WallSegment& wall) { return wall.madeByMerge ? 0.5 : 0.0; };
			for (std::size_t count = 1; count <= floors.size(); ++count) {
				store.setState(floors[count - 1], FoundationState::Built);
				(void)store.mergeTouching(sites);
				if (!builtAfter.contains(count)) {
					continue;
				}
				for (const auto& [from, to] : builtAfter.at(count)) {
					const SegmentId wall = wallBetween(from, to);
					ASSERT_NE(wall, kInvalidSegment) << from.x << "," << from.y << " after " << count << describe(store);
					store.setSegmentState(wall, FoundationState::Built);
				}
				(void)store.mergeTouching(sites);
			}
		}

		ConstructionWorld store;
	};

	// Where the sixth joins, two built walls meet at a bend of 2.4 degrees with a piece 76 mm long between them, in line with
	// both: they are two walls, not one that runs on round the bend.
	TEST_F(LeaningHousesTest, TwoWallsThatBendAtAShortPieceAreNotOneLine) {
		ASSERT_NO_FATAL_FAILURE(build(
			{
				{{{{5012.9, 25.1}, {10101.4, 68.7}, {10157.4, 5181.1}, {5015.3, 5181.5}}, {true, true, false, true}}, "Light"},
				{{{{5231.7, -5149.7}, {9773.9, -5122.2}, {10101.4, 68.7}, {5012.9, 25.1}}, {true, true, true, true}}, "Light"},
				{{{{-27.9, -129.2}, {5012.9, 25.1}, {5015.3, 5181.5}, {230.4, 4776.7}}, {true, true, true, true}}, "Heavy"},
				{{{{-5219.9, -163.5}, {-27.9, -129.2}, {230.4, 4776.7}, {-5065.9, 5162.3}}, {true, true, true, true}}, "Standard"},
				{{{{-5164.9, -4991.8}, {61.0, -4828.1}, {-27.9, -129.2}, {-5219.9, -163.5}}, {true, false, true, false}}, "Light"},
				{{{{61.0, -4828.1}, {5231.7, -5149.7}, {5012.9, 25.1}, {-27.9, -129.2}}, {true, true, true, true}}, "Heavy"},
			},
			{
				{2, {{{5090, 104}, {10025, 144}}, {{5091, 5105}, {5090, 104}}, {{5305, -5073}, {9702, -5045}}, {{9702, -5045}, {10025, 144}}}},
				{4, {{{5090, 104}, {5305, -5073}}, {{4863, 5017}, {376, 4636}}, {{-4968, 5054}, {-5115, -60}}}},
				{5,
				 {{{10025, 144}, {10080, 5104}}, {{133, 29}, {5090, 180}}, {{-5115, -60}, {-125, -28}}, {{124, 4682}, {-4968, 5054}}, {{-5089, -4913}, {-17, -4752}}}},
			}
		));
		for (const auto& [from, to] : std::vector<Ends>{{{5091, 5105}, {5090, 180}}, {{5090, 180}, {5090, 104}}, {{5090, 104}, {5305, -5073}}}) {
			EXPECT_NE(wallBetween(from, to), kInvalidSegment) << from.y << " to " << to.y << describe(store);
		}
		expectOneSoundFloor(store);
	}

	// Where the sixth joins, a corner has to be joined to one 233 mm off, and a third stands between them, 3 mm off the straight
	// line: the short wall goes by way of it, for past it the wall would cross the one that stands there.
	TEST_F(LeaningHousesTest, AJoiningWallGoesByWayOfACornerItWouldPass) {
		ASSERT_NO_FATAL_FAILURE(build(
			{
				{{{{-4742.1, 27.8}, {-97.5, 349.2}, {-100.6, 4880.0}, {-4776.8, 5054.6}}, {true, true, true, false}}, "Standard"},
				{{{{5187.4, -5337.0}, {10097.4, -5460.6}, {10107.3, -433.0}, {4846.5, 427.3}}, {true, true, true, true}}, "Light"},
				{{{{-4805.6, -5232.7}, {-116.0, -5338.6}, {-97.5, 349.2}, {-4742.1, 27.8}}, {true, true, true, true}}, "Heavy"},
				{{{{-116.0, -5338.6}, {5187.4, -5337.0}, {4846.5, 427.3}, {-97.5, 349.2}}, {true, false, true, true}}, "Light"},
				{{{{4846.5, 427.3}, {10107.3, -433.0}, {10060.2, 5205.8}, {4532.5, 5455.9}}, {false, true, false, true}}, "Heavy"},
				{{{{-97.5, 349.2}, {4846.5, 427.3}, {4532.5, 5455.9}, {-100.6, 4880.0}}, {true, true, true, true}}, "Light"},
			},
			{
				{2, {{{-199, 444}, {-203, 4783}}, {{10031, -498}, {4929, 336}}, {{4929, 336}, {5259, -5262}}}},
				{4,
				 {{{-203, 4783}, {-4673, 4949}},
				  {{5259, -5262}, {10020, -5382}},
				  {{10020, -5382}, {10031, -498}},
				  {{-267, -5184}, {-250, 186}},
				  {{-250, 186}, {-4592, -114}},
				  {{-4592, -114}, {-4651, -5084}},
				  {{-39, -5262}, {5105, -5260}},
				  {{4772, 350}, {-20, 273}}}},
				{5, {{{-4651, -5084}, {-267, -5184}}, {{9956, -486}, {9909, 5061}}, {{4694, 5297}, {5005, 324}}}},
			}
		));
		// Two joining walls at the block's middle stand as near each other as a merge lets them (mergeLosesNothing).
		expectOneSoundFloor(store, true);
		EXPECT_EQ(wallBetween({4772, 350}, {5005, 324}), kInvalidSegment) << "straight past it" << describe(store);
		EXPECT_NE(wallBetween({4772, 350}, {4929, 336}), kInvalidSegment) << describe(store);
		EXPECT_NE(wallBetween({4929, 336}, {5005, 324}), kInvalidSegment) << describe(store);
	}

	// Houses round one corner whose walls a merge once put into one another or left a gap by, so that two that touch stayed
	// two (WOR-1735): a wall meeting a corner past the end of a wall there, a hair beside the next one; two short walls
	// across each other; an end short of the wall along the line, where short walls already led round to it; two side by
	// side only at the ends a short wall joins; and a door a little nearer the corner for a short wall that leans over it.
	TEST_F(FloorMergeTest, HousesRoundACornerBecomeOneWhereTheirWallsNearlyMeet) {
		struct House {
			Plan		plan;
			const char* thickness = "Standard";
		};
		const std::vector<bool> all{true, true, true, true};
		struct Layout {
			const char*								 what;
			std::vector<House>						 houses;
			std::vector<std::size_t>				 order; // they are built in
			std::optional<std::pair<Vec2i64, Vec2i64>> partition = std::nullopt; // on the second
			std::optional<Vec2i64>					   door = std::nullopt;		 // on the second
			bool									   gapsDrawn = false;
			std::vector<SegmentId>					   builtFirst; // the others once every floor stands; empty, all are
		};
		const std::vector<Layout> layouts{
			{"beside the next wall",
			 {{{{{-6902, -201}, {-5413, -2210}, {-1409, 786}, {-2931, 2769}}, all}},
			  {{{{-157, 4903}, {-2931, 2769}, {-1409, 786}, {1404, 2868}}, all}},
			  {{{{-2931, 2769}, {-157, 4903}, {-1596, 6947}, {-4340, 4773}}, {false, true, true, true}}}},
			 {0, 1, 2}},
			{"short walls across each other",
			 {{rectangle(-5615, -1315, -2046, 1123, all), "Light"},
			  {rectangle(-2046, -1315, 1425, 1123)},
			  {rectangle(-2046, 1123, 1425, 4059, all)},
			  {rectangle(-5615, 1123, -2046, 4059, all), "Heavy"}},
			 {0, 1, 2, 3}},
			{"short walls round an end",
			 {{rectangle(-5077, -1860, -582, 1623, all)},
			  {rectangle(-5077, 1623, 4312, 5537, all), "Heavy"},
			  {rectangle(-582, -1860, 4312, 1623, all), "Heavy"}},
			 {0, 2, 1},
			 std::pair{Vec2i64{416, 1775}, Vec2i64{415, 5385}}},
			{"side by side at a joint",
			 {{rectangle(2833, -1027, 6332, 2567, all), "Light"},
			  {rectangle(-2147, -1027, 2833, 2567, all), "Heavy"},
			  {rectangle(2833, 2567, 7353, 6068, all), "Light"},
			  {rectangle(-641, 2567, 2833, 7201, {false, true, true, false}), "Heavy"}},
			 {1, 3, 0, 2},
			 std::pair{Vec2i64{2681, 372}, Vec2i64{-1995, 419}},
			 std::nullopt,
			 true,
			 {2, 4, 7}},
			{"a door by a leaning wall",
			 {{rectangle(-2915, -3372, 62, 153, all), "Light"},
			  {rectangle(-6810, -3372, -2915, 153, all)},
			  {rectangle(-4393, 153, 62, 5160, {true, false, false, false})}},
			 {0, 2, 1},
			 std::pair{Vec2i64{-4245, -3270}, Vec2i64{-4254, 51}},
			 Vec2i64{-5104, 51}},
		};
		const auto asMillimeters = [](const ConstructionWorld& store, VertexId id) {
			const Vec2i64 at = construction::test::drawing::landingFrame().millimeters(store.getVertex(id)->point);
			return Vec2d{static_cast<double>(at.x), static_cast<double>(at.y)};
		};
		for (const Layout& layout : layouts) {
			for (const bool eachTime : {false, true}) {
				SCOPED_TRACE(std::string(layout.what) + (eachTime ? ", merged as each is built" : ", merged at once"));
				ConstructionWorld		  store;
				std::vector<FoundationId> floors;
				for (const House& house : layout.houses) {
					floors.push_back(floorOf(store, house.plan));
					inset = static_cast<double>(ConstructionRegistry::Get().getThicknessPreset("Wood", house.thickness)->halfThicknessMm + snap_guides::kFlushInsetSafetyMm);
					wallsOf(store, house.plan, floors.back(), house.thickness);
				}
				if (layout.partition) {
					const auto& [from, to] = *layout.partition;
					ASSERT_TRUE(store.commitSegment(construction::test::drawing::landingFrame(), from, to, "Wood", layout.houses[1].thickness, floors[1], store.version()).ok());
				}
				if (layout.door) {
					const auto host = std::ranges::find_if(store.segments(), [&](const WallSegment& wall) {
						return wall.hostFoundation == floors[1] &&
							   geometry::withinDistanceOfSegment(*layout.door, rounded(asMillimeters(store, wall.v0)), rounded(asMillimeters(store, wall.v1)), 5);
					});
					ASSERT_NE(host, store.segments().end());
					const Vec2d from = asMillimeters(store, host->v0);
					const Vec2d to = asMillimeters(store, host->v1);
					(void)store.addOpening(
						host->id, static_cast<float>((static_cast<double>(layout.door->x) - from.x) / (to.x - from.x)), "Door", "Wood",
						ConstructionRegistry::Get().defaultOpeningThickness()
					);
				}
				buildWalls(store);
				const std::size_t rooms = detectRooms(store).size();
				if (!layout.builtFirst.empty()) {
					for (const WallSegment& wall : std::vector<WallSegment>(store.segments())) {
						if (std::ranges::find(layout.builtFirst, wall.id) == layout.builtFirst.end()) {
							store.setSegmentState(wall.id, FoundationState::Blueprint);
						}
					}
				}
				for (const std::size_t house : layout.order) {
					store.setState(floors[house], FoundationState::Built);
					if (eachTime) {
						EXPECT_TRUE(store.mergeTouching({}).keptApart.empty()) << describe(store);
					}
				}
				buildWalls(store);
				EXPECT_TRUE(store.mergeTouching({}).keptApart.empty()) << describe(store);
				expectOneSoundFloor(store, layout.gapsDrawn && eachTime);
				EXPECT_EQ(gapsIn(store).size(), layout.gapsDrawn && eachTime ? 1U : 0U) << describe(store);
				// Nothing here needs a short wall to go round a corner of the floor once every house stands.
				for (const Vertex& corner : store.vertices()) {
					EXPECT_FALSE(corner.segments.size() == 2 && std::ranges::all_of(corner.segments, [&](SegmentId id) { return store.getSegment(id)->madeByMerge; }))
						<< "a bend at " << corner.id << describe(store);
				}
				EXPECT_EQ(detectRooms(store).size(), rooms) << describe(store);
			}
		}
	}

	// A merge may leave a door a little short of its margin from a corner. Nothing done to the foundation later is refused
	// for that, and no later merge takes more.
	TEST_F(FloorMergeTest, ADoorAMergeLeftShortOfItsMarginLosesNoMoreAndStopsNoEdit) {
		const std::vector<bool>				all{true, true, true, true};
		const auto&							registry = ConstructionRegistry::Get();
		const auto&							frame = construction::test::drawing::landingFrame();
		const assets::ThicknessPreset&		standard = *registry.getThicknessPreset("Wood", "Standard");
		const double						margin = static_cast<double>(registry.constraints().openingMarginMeters);
		const double						width = static_cast<double>(registry.getOpeningType("Door")->widthMeters);
		ConstructionWorld					store;
		const auto							house = [&](const Plan& plan, const char* thickness = "Standard") {
			   const FoundationId floor = floorOf(store, plan);
			   inset = static_cast<double>(registry.getThicknessPreset("Wood", thickness)->halfThicknessMm + snap_guides::kFlushInsetSafetyMm);
			   wallsOf(store, plan, floor, thickness);
			   return floor;
		};
		const FoundationId light = house(rectangle(-2915, -3372, 62, 153, all), "Light");
		const FoundationId doored = house(rectangle(-6810, -3372, -2915, 153, all));
		const FoundationId above = house(rectangle(-4393, 153, 62, 5160, {true, false, false, false}));
		ASSERT_TRUE(store.commitSegment(frame, {-4245, -3270}, {-4254, 51}, "Wood", "Standard", doored, store.version()).ok());
		const auto host = std::ranges::find_if(store.segments(), [&](const WallSegment& wall) {
			return wall.hostFoundation == doored &&
				   geometry::withinDistanceOfSegment({-5104, 51}, frame.millimeters(store.getVertex(wall.v0)->point), frame.millimeters(store.getVertex(wall.v1)->point), 5);
		});
		ASSERT_NE(host, store.segments().end());
		const double	from = static_cast<double>(frame.millimeters(store.getVertex(host->v0)->point).x);
		const double	to = static_cast<double>(frame.millimeters(store.getVertex(host->v1)->point).x);
		const OpeningId door = store.addOpening(host->id, static_cast<float>((-5104.0 - from) / (to - from)), "Door", "Wood", registry.defaultOpeningThickness());
		buildWalls(store);

		const auto room = [&] {
			const Opening&	   standing = *store.getOpening(door);
			const OpeningRange range = *openingRange(store, standing.segment, width, margin);
			const double	   centre = static_cast<double>(standing.t) * range.lengthMeters;
			return std::min(centre - range.trimAtV0Meters, range.lengthMeters - centre - range.trimAtV1Meters) - width / 2.0;
		};
		const auto merges = [&](FoundationId floor) {
			buildWalls(store);
			store.setState(floor, FoundationState::Built);
			EXPECT_TRUE(store.mergeTouching({}).keptApart.empty()) << describe(store);
		};
		merges(light);
		merges(above);
		merges(doored);
		ASSERT_EQ(store.foundations().size(), 1U);
		const double left = room();
		ASSERT_LT(left, margin - 0.01);
		ASSERT_GT(left, margin - 0.022);

		// Nearer by another centimetre would be a second helping.
		const Opening	  standing = *store.getOpening(door);
		ConstructionWorld nearer = store;
		ASSERT_TRUE(nearer.removeOpening(door));
		ConstructionWorld same = nearer;
		const double	  length = openingRange(store, standing.segment, width, margin)->lengthMeters;
		const bool		  cornerAtStart = static_cast<double>(standing.t) < 0.5;
		const OpeningId	  moved = nearer.addOpening(standing.segment, standing.t + static_cast<float>((cornerAtStart ? -0.01 : 0.01) / length), "Door", "Wood", standing.thicknessPreset);
		ASSERT_EQ(same.addOpening(standing.segment, standing.t, "Door", "Wood", standing.thicknessPreset), moved);
		const StructureId structure = store.structures().front().id;
		EXPECT_TRUE(mergeLosesNothing(same, same, structure));
		EXPECT_FALSE(mergeLosesNothing(same, nearer, structure));

		// Houses against it on every side, one after another.
		for (const Plan& plan : {rectangle(-10000, -3372, -6810, 153, all), rectangle(-6810, 153, -4393, 5160, {false, false, true, true}), rectangle(-6810, -7000, -2915, -3372, all)}) {
			merges(house(plan));
			EXPECT_EQ(store.foundations().size(), 1U);
			EXPECT_GE(room(), left - 0.002);
		}

		const auto wallAt = [&](const Vec2i64& place) {
			for (const WallSegment& wall : store.segments()) {
				if (geometry::withinDistanceOfSegment(place, frame.millimeters(store.getVertex(wall.v0)->point), frame.millimeters(store.getVertex(wall.v1)->point), 5)) {
					return wall.id;
				}
			}
			return kInvalidSegment;
		};
		const FoundationId whole = store.foundations().front().id;
		const auto validator = [&] { return ConstructionValidator(registry.constraints(), store, frame); };
		// A wall from the far corner of the door's own wall across its room.
		const WallSegment& doorWall = *store.getSegment(store.getOpening(door)->segment);
		const Vec2i64	   farCorner = frame.millimeters(store.getVertex(store.getOpening(door)->t < 0.5F ? doorWall.v1 : doorWall.v0)->point);
		const Vec2i64	   across{-4247, -2400};
		const ValidationResult verdict = validator().validateWallSegment(farCorner, across, standard, whole);
		EXPECT_TRUE(verdict.ok()) << validationReason(verdict.code);
		ASSERT_TRUE(store.commitSegment(frame, farCorner, across, "Wood", "Standard", whole, store.version()).ok());
		EXPECT_GE(room(), left - 0.002);
		const SegmentId other = wallAt({-4251, -1100});
		ASSERT_NE(other, kInvalidSegment);
		const ValidationResult second = validator().validateNewOpening(other, 0.5F, "Door", "Wood", registry.defaultOpeningThickness());
		EXPECT_TRUE(second.ok()) << validationReason(second.code);
		const OpeningId secondDoor = store.addOpening(other, 0.5F, "Door", "Wood", registry.defaultOpeningThickness());
		EXPECT_TRUE(store.removeOpening(secondDoor));
		EXPECT_TRUE(store.removeSegment(other));
		merges(house(rectangle(-10000, -7000, -6810, -3372, all)));
		EXPECT_EQ(store.foundations().size(), 1U);
		EXPECT_GE(room(), left - 0.002);
		EXPECT_TRUE(store.removeOpening(door));
	}

	// A room planned against the neighbour's wall is built by its builders, however its walls lead round to that wall.
	TEST_F(FloorMergeTest, ARoomPlannedAgainstANeighboursWallStaysPlanned) {
		ConstructionWorld store;
		const Plan		  neighbour = rectangle(-4000, -5000, 0, 9000, {false, true, false, false});
		const auto		  from = floorOf(store, neighbour);
		wallsOf(store, neighbour, from);
		buildWalls(store);
		const auto						to = floorOf(store, rectangle(0, 0, 4000, 4000));
		const std::vector<Vec2i64>		alcove{{103, 500}, {1100, 500}, {1100, 3500}, {103, 3500}};
		for (std::size_t at = 0; at + 1 < alcove.size(); ++at) {
			ASSERT_TRUE(store.commitSegment(construction::test::drawing::landingFrame(), alcove[at], alcove[at + 1], "Wood", "Standard", to, store.version()).ok());
		}
		store.setState(from, FoundationState::Built);
		store.setState(to, FoundationState::Built);
		EXPECT_TRUE(store.mergeTouching({}).keptApart.empty()) << describe(store);
		EXPECT_EQ(std::ranges::count_if(store.segments(), [](const WallSegment& wall) { return !isBuilt(wall) && !wall.madeByMerge; }), 3) << describe(store);
	}

	// Short walls that end a hair from the corners a merge joins. The first once split two crossing short walls without end,
	// and the second cut a wall at a corner it already had and went over that one twice.
	TEST_F(FloorMergeTest, AMergeEndsWhereShortWallsStandAHairFromACorner) {
		struct Layout {
			std::int64_t					  across; // the corner over the line from (-102, 2000)
			std::vector<std::array<Vec2i64, 2>> shortWalls;
			std::vector<bool>				  onFirst;
		};
		const std::vector<Layout> layouts{
			{1983, {{Vec2i64{100, 1986}, Vec2i64{27, 1906}}, {Vec2i64{102, 1984}, Vec2i64{89, 1918}}}, {true, false}},
			{2021, {{Vec2i64{99, 2019}, Vec2i64{31, 2122}}, {Vec2i64{102, 2021}, Vec2i64{88, 1904}}, {Vec2i64{-104, 2000}, Vec2i64{-11, 1891}}}, {false, true, true}},
		};
		for (const Layout& layout : layouts) {
			SCOPED_TRACE(layout.across);
			ConstructionWorld  store;
			const FoundationId first = floorOf(store, rectangle(-4000, 0, 0, 4000));
			const FoundationId second = floorOf(store, rectangle(0, 0, 4000, 4000));
			const auto		   wall = [&](const Vec2i64& start, const Vec2i64& end, FoundationId host, const char* thickness) {
				ASSERT_TRUE(store.commitSegment(construction::test::drawing::landingFrame(), start, end, "Wood", thickness, host, store.version()).ok());
			};
			wall({-102, 2000}, {-102, 3898}, first, "Standard");
			wall({-102, 2000}, {-3000, 2000}, first, "Standard");
			wall({102, layout.across}, {102, 300}, second, "Standard");
			wall({102, layout.across}, {3000, layout.across}, second, "Standard");
			for (std::size_t index = 0; index < layout.shortWalls.size(); ++index) {
				wall(layout.shortWalls[index][0], layout.shortWalls[index][1], layout.onFirst[index] ? first : second, "Light");
			}
			allBuilt(store);
			EXPECT_LE(store.segments().size(), 20U) << describe(store);
		}
	}

	// Four houses round a corner, where a joining wall gives way to one the same merge puts in, and that one goes on into
	// another: what the first held has a wall to go to.
	TEST_F(FloorMergeTest, WhatAJoiningWallHeldGoesToTheOneThatStandsForIt) {
		struct Layout {
			const char*				   what;
			std::array<const char*, 4> thicknesses; // from the north east, turning by the west
			double					   lean;		// of the wall line going north, to the east
			double					   tilt;		// of the one going east, to the north
			std::vector<std::size_t>   order;
			bool					   wallsBuilt;
		};
		const std::vector<Layout> layouts{
			{"a bend with an older wall goes", {"Heavy", "Standard", "Light", "Heavy"}, 249, 0, {2, 3, 1, 0}, false},
			{"an older wall falls on a new one", {"Light", "Light", "Standard", "Standard"}, 490, 168, {1, 3, 2, 0}, true},
			{"a new wall runs on into an older one", {"Standard", "Light", "Light", "Standard"}, -67, 0, {2, 3, 1, 0}, false},
		};
		const std::vector<bool> all{true, true, true, true};
		for (const Layout& layout : layouts) {
			SCOPED_TRACE(layout.what);
			const Vec2d				north{layout.lean, 4000};
			const Vec2d				east{5000, layout.tilt};
			const std::vector<Plan> plans{
				{{{0, 0}, east, {5000, 4000}, north}, all},
				{{{-5000, 0}, {0, 0}, north, {-5000, 4000}}, all},
				rectangle(-5000, -4000, 0, 0, all),
				{{{0, -4000}, {5000, -4000}, east, {0, 0}}, all},
			};
			ConstructionWorld		  store;
			std::vector<FoundationId> floors;
			for (std::size_t house = 0; house < plans.size(); ++house) {
				const char* const thickness = layout.thicknesses[house];
				inset = static_cast<double>(ConstructionRegistry::Get().getThicknessPreset("Wood", thickness)->halfThicknessMm + snap_guides::kFlushInsetSafetyMm);
				floors.push_back(floorOf(store, plans[house]));
				wallsOf(store, plans[house], floors.back(), thickness);
			}
			if (layout.wallsBuilt) {
				buildWalls(store);
			}
			ecs::EntityID entity = 100;
			std::size_t	  handed = 0;
			for (const std::size_t house : layout.order) {
				for (const WallSegment& wall : std::vector<WallSegment>(store.segments())) {
					if (wall.entity == ecs::kInvalidEntity) {
						store.setSegmentEntity(wall.id, entity++);
					}
				}
				store.setState(floors[house], FoundationState::Built);
				for (const WallHandover& handover : store.mergeTouching({}).handovers) {
					++handed;
					EXPECT_TRUE(handover.into != ecs::kInvalidEntity || store.getSegment(handover.afresh) != nullptr)
						<< "wall " << handover.gone << ", house " << house << describe(store);
				}
			}
			EXPECT_EQ(store.foundations().size(), 1U);
			EXPECT_GT(handed, 0U);
		}
	}

} // namespace
