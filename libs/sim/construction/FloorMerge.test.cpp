// Built floors that touch become one floor, and the walls on them one graph, whichever was drawn or built first.

#include "ConstructionWorld.h"
#include <construction/ConstructionPoints.test.h>

#include "ConstructionValidator.h"
#include "OpeningGeometry.h"
#include "RoomDetection.h"
#include "SeamClosure.h"
#include "SnapGuidesDetail.h"
#include "StructureFrame.h"

#include <assets/ConstructionRegistry.h>
#include <polygon/Polygon.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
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
			const world::PointRing points = construction::test::landingFrame().ring(millimetersOf(plan));
			const world::Frame	   frame = store.frameAt(points.front());
			return {frame, store.fitted(frame, frame.millimeters(points))};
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
			const world::Frame frame = construction::test::landingFrame();
			EXPECT_TRUE(store.commitSegment(frame.point(rounded(from)), frame.point(rounded(to)), "Wood", thickness, host, store.version()).ok());
		}

		void wallsOf(ConstructionWorld& store, const Plan& plan, FoundationId host, const char* thickness = "Standard") const {
			for (std::size_t edge = 0; edge < plan.corners.size(); ++edge) {
				if (plan.walled[edge]) {
					const SegmentCommitResult wall = store.commitSegment(
						construction::test::landingFrame().point(rounded(insetCorner(plan, edge))), construction::test::landingFrame().point(rounded(insetCorner(plan, edge + 1))), "Wood",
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
			return ConstructionValidator(rules(), store, store.structures().front().frame).checkWallClearance(store, every).gaps;
		}

		// Everything that must hold of a store whose floors are all one: sound walls, nothing left at a seam, each wall on
		// its floor, and unless a wall was drawn that near one across the join, no gap that nobody could walk through.
		static void expectOneSoundFloor(const ConstructionWorld& store, bool gapsDrawn = false) {
			ASSERT_EQ(store.foundations().size(), 1U);
			ASSERT_EQ(store.structures().size(), 1U);
			const Foundation&	  floor = store.foundations().front();
			const StructureGroup& structure = store.structures().front();
			EXPECT_TRUE(geometry::isSimple(floor.ringMillimeters).pass);
			EXPECT_TRUE(seamClosures(store, structure, SeamWalls::Every).empty());
			for (const WallSegment& wall : store.segments()) {
				EXPECT_EQ(wall.hostFoundation, floor.id);
				const Vec2i64& start = store.getVertex(wall.v0)->millimeters;
				const Vec2i64& end = store.getVertex(wall.v1)->millimeters;
				EXPECT_NE(start, end);
				EXPECT_TRUE(bandContainedInRing(start, end, halfThicknessMm(wall), floor.ringMillimeters)) << "wall " << wall.id;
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
			const world::Frame	  frame = construction::test::landingFrame();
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
				const world::WorldPoint middle = construction::test::landingFrame().point(rounded(across));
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
				text += "\n  floor " + std::to_string(floor.id) + ":";
				for (const Vec2i64& corner : construction::test::millimeters(floor.ring)) {
					text += " (" + std::to_string(corner.x) + "," + std::to_string(corner.y) + ")";
				}
			}
			for (const WallSegment& wall : store.segments()) {
				const Vec2i64 start = construction::test::millimeters(store.getVertex(wall.v0)->point);
				const Vec2i64 end = construction::test::millimeters(store.getVertex(wall.v1)->point);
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
		for (int attempt = 0; attempt < 6000 && !HasFailure(); ++attempt) {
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
		EXPECT_GT(merged, 2000);
		EXPECT_GT(withWalls, 1000);
		RecordProperty("merged", merged);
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
		for (int attempt = 0; attempt < 3000 && !HasFailure(); ++attempt) {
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
					   places.push_back(construction::test::landingFrame().metersExact(middleOf(world, door)));
				   }
				   return places;
			};
			const bool eachTime = heads();
			for (std::size_t index = 0; index < plans.size(); ++index) {
				const FoundationId floor = store.lowestFoundationAt(construction::test::landingFrame().point(rounded((plans[index].corners[0] + plans[index].corners[2]) * 0.5)));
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
		EXPECT_GT(merged, 1500);
		EXPECT_GT(rooms, 4000U);
		EXPECT_GT(doors, 5000U);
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

	// Three floors round a corner. The south house's walls stand 75 mm further in than flush, the others' flush, and two are
	// planned. Joining the first two walls moves an end that a third one's closed against, and that one is joined to it all
	// the same.
	TEST_F(FloorMergeTest, AWallThatClosedAgainstOneNowMovedIsStillJoined) {
		ConstructionWorld		  store;
		const FoundationId		  south = floorOf(store, rectangle(0, 0, 3586, 3518));
		const FoundationId		  east = floorOf(store, rectangle(3586, 0, 9124, 3518));
		const FoundationId		  north = floorOf(store, rectangle(0, 3518, 3586, 6633));
		const FoundationId		  corner = floorOf(store, rectangle(3586, 3518, 9124, 6633));
		const auto				  walls = [&store](FoundationId floor, const std::vector<Vec2d>& points) {
			 for (std::size_t point = 0; point + 1 < points.size(); ++point) {
				 wallAt(store, floor, points[point], points[point + 1]);
			 }
		};
		walls(south, {{177, 177}, {3409, 177}, {3409, 3341}, {177, 3341}, {177, 177}});
		walls(east, {{9022, 102}, {9022, 3416}, {3688, 3416}});
		walls(north, {{3484, 3620}, {3484, 6531}, {102, 6531}, {102, 3620}});
		buildWalls(store);
		walls(east, {{3688, 102}, {9022, 102}});
		walls(north, {{102, 3620}, {3484, 3620}});
		for (const FoundationId floor : {south, east, north, corner}) {
			store.setState(floor, FoundationState::Built);
		}
		const std::size_t rooms = detectRooms(store).size();
		ASSERT_EQ(rooms, 2U) << describe(store);
		(void)store.mergeTouching({});
		EXPECT_EQ(store.foundations().size(), 1U);
		EXPECT_EQ(detectRooms(store).size(), rooms) << describe(store);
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
				const world::PointRing points = construction::test::landingFrame().ring(millimetersOf(rectangle(0, 0, 4000, 5000 + off)));
				const world::Frame	   frame = store.frameAt(points.front());
				const Ring			   drawnRing = frame.millimeters(points);
				const Ring			   placed = store.fittedRectangle(frame, drawnRing, true);
				ASSERT_EQ(placed.size(), 4U);
				for (std::size_t side = 0; side < 4; ++side) {
					const Vec2d run = world::differenceMillimeters(placed[side], placed[(side + 1) % 4]);
					const Vec2d next = world::differenceMillimeters(placed[(side + 1) % 4], placed[(side + 2) % 4]);
					EXPECT_LE(std::abs(run.x * next.x + run.y * next.y) / std::hypot(run.x, run.y), 2.0) << "square at " << side;
				}
				EXPECT_NEAR(length(placed, 0), 4000.0, 1.0) << "the side away from the house keeps its place";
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

	// One verdict for a floor beside the ones there, and that its commit does as the verdict says.
	#define EXPECT_VERDICT(store, plan, code) EXPECT_EQ(verdict(store, plan), code) << validationReason(verdict(store, plan))

	TEST_F(FloorMergeTest, ARingRoundOpenGroundIsRefusedWhateverIsBuilt) {
		ConstructionWorld store;
		(void)floorOf(store, rectangle(0, 0, 12000, 4000));
		(void)floorOf(store, rectangle(0, 4000, 4000, 10000));
		(void)floorOf(store, rectangle(8000, 4000, 12000, 10000));
		EXPECT_VERDICT(store, rectangle(0, 10000, 12000, 14000), ValidationCode::ClosesRoundGround);
		EXPECT_VERDICT(store, rectangle(0, 10000, 6500, 14000), ValidationCode::Ok);
		EXPECT_EQ(
			store.commitFoundation(construction::test::points(millimetersOf(rectangle(0, 10000, 12000, 14000))), "Wood").status,
			CommitStatus::ClosesRoundGround
		);
		for (std::size_t index = 0; index < store.foundations().size(); ++index) {
			store.setState(store.foundations()[index].id, FoundationState::Built);
		}
		(void)store.mergeTouching({});
		ASSERT_EQ(store.foundations().size(), 1U);
		EXPECT_VERDICT(store, rectangle(0, 10000, 12000, 14000), ValidationCode::ClosesRoundGround);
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
			EXPECT_VERDICT(store, stairs(8, 15000, true), ValidationCode::JoinedTooManyPoints);
		}
		{
			ConstructionWorld store;
			(void)floorOf(store, rectangle(0, 0, 4000, 4000));
			EXPECT_VERDICT(store, rectangle(4000, 1000, 8000, 5000), ValidationCode::Ok);
			EXPECT_VERDICT(store, rectangle(4000, -3000, 8000, 1000), ValidationCode::Ok);
			EXPECT_VERDICT(store, rectangle(4000, 800, 8000, 4800), ValidationCode::JoinedEdgesTooClose);
			EXPECT_VERDICT(store, rectangle(4000, -3200, 8000, 800), ValidationCode::JoinedEdgesTooClose);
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
			built(store, store.commitFoundation(construction::test::points(millimetersOf(rectangle(4000, 0, 8000, 4000))), "Stone").id);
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
		const RemovalCommitResult removal = store.commitRemoval(
			east, construction::test::points({{10000, 0}, {12000, 0}, {12000, 4000}, {10000, 4000}}),
			construction::test::points({{6000, 0}, {10000, 0}, {10000, 4000}, {6000, 4000}})
		);
		ASSERT_TRUE(removal.ok());
		EXPECT_TRUE(store.mergeTouching({}).empty()) << "a part is coming off";
		ASSERT_EQ(store.completeRemoval(removal.id), CommitStatus::Ok);
		EXPECT_EQ(store.mergeTouching({}).floors.size(), 1U);
		EXPECT_NEAR(store.areaSquareMeters(west), 40.0, 1e-3);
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
		const world::Frame				   frame = construction::test::landingFrame();
		const FoundationModifyResult result = ConstructionValidator(rules(), store, frame)
												  .validateModify(west, {{5300, 0}, {5300, 4000}}, true, nullptr);
		ASSERT_TRUE(result.ok()) << validationReason(result.validation.code);
		EXPECT_FALSE(result.takenWalls.empty());
	}

} // namespace
