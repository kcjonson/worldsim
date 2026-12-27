// What a turned view draws of a building is what an unturned one draws of the same building put up turned on the ground:
// its faces, their light, its openings, and the floor's boards and step.

#include "world/rendering/TurnedShapes.h"

#include "world/rendering/FloorView.h"
#include "world/rendering/TurnedView.test.h"
#include "world/rendering/WallViews.h"

#include <assets/ConstructionRegistry.h>
#include <assets/TurnQuanta.h>
#include <assets/ViewConfig.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>
#include <construction/CourtyardFloor.test.h>
#include <construction/FloorShape.h>
#include <construction/StructureFrame.h>
#include <world/camera/WorldCamera.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <glm/common.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace {

	using construction::FoundationState;
	using geometry::Vec2i64;

	constexpr std::array<std::uint32_t, 5> kTurns{100, 500, 1700, 4500, 9000};

	/// A place turned about the landing.
	Vec2i64 turnedPlace(Vec2i64 place, std::uint32_t turnQuanta) {
		const world::ViewTurn turn(static_cast<double>(assets::turnRadiansFromQuanta(turnQuanta)));
		const glm::dvec2	  there = turn.toView(glm::dvec2(static_cast<double>(place.x), static_cast<double>(place.y)));
		return {std::llround(there.x), std::llround(there.y)};
	}

	/// The box `reach` metres round the landing, sampled every kSampleStep and off the round numbers edges lie on.
	constexpr float kSampleStep = 0.021F;
	struct Picture {
		float				   reach = 0.0F;
		std::size_t			   width = 0;
		std::vector<glm::vec3> colors;
	};

	/// What the meshes, set at `origin` metres from the landing, leave over black, each triangle over the ones before it.
	Picture drawnPicture(const std::vector<const cedar::TessellatedMesh*>& meshes, glm::vec2 origin, float reach) {
		Picture picture{.reach = reach + 0.00317F, .width = static_cast<std::size_t>(2.0F * reach / kSampleStep), .colors = {}};
		picture.colors.assign(picture.width * picture.width, glm::vec3(0.0F));
		const auto sampleFrom = [&](float meters) {
			return static_cast<std::size_t>(std::clamp(std::ceil((meters + picture.reach) / kSampleStep), 0.0F, static_cast<float>(picture.width)));
		};
		for (const cedar::TessellatedMesh* mesh : meshes) {
			for (std::size_t corner = 0; corner + 2 < mesh->indices.size(); corner += 3) {
				const std::array<std::uint16_t, 3> corners{mesh->indices[corner], mesh->indices[corner + 1], mesh->indices[corner + 2]};
				const glm::vec2					   first = glm::vec2(mesh->vertices[corners[0]]) + origin;
				const glm::vec2					   toSecond = glm::vec2(mesh->vertices[corners[1]]) + origin - first;
				const glm::vec2					   toThird = glm::vec2(mesh->vertices[corners[2]]) + origin - first;
				const float						   doubled = toSecond.x * toThird.y - toSecond.y * toThird.x;
				if (doubled == 0.0F) {
					continue;
				}
				const glm::vec2 low = first + glm::min(glm::vec2(0.0F), glm::min(toSecond, toThird));
				const glm::vec2 high = first + glm::max(glm::vec2(0.0F), glm::max(toSecond, toThird));
				for (std::size_t row = sampleFrom(low.y); row < sampleFrom(high.y); ++row) {
					for (std::size_t column = sampleFrom(low.x); column < sampleFrom(high.x); ++column) {
						const glm::vec2 toPoint = glm::vec2(static_cast<float>(column), static_cast<float>(row)) * kSampleStep - picture.reach - first;
						const float		second = (toPoint.x * toThird.y - toPoint.y * toThird.x) / doubled;
						const float		third = (toSecond.x * toPoint.y - toSecond.y * toPoint.x) / doubled;
						if (second < 0.0F || third < 0.0F || second + third > 1.0F) {
							continue;
						}
						const std::array<float, 3> weights{1.0F - second - third, second, third};
						glm::vec4				   drawn{0.0F};
						for (std::size_t which = 0; which < 3; ++which) {
							const cedar::Color& tint = mesh->colors[corners[which]];
							drawn += glm::vec4(tint.r, tint.g, tint.b, tint.a) * weights[which];
						}
						glm::vec3& color = picture.colors[row * picture.width + column];
						color = glm::mix(color, glm::vec3(drawn), drawn.a);
					}
				}
			}
		}
		return picture;
	}

	struct Compared {
		std::size_t drawn = 0; // samples where either draws anything
		std::size_t apart = 0; // of them, those whose colour the other has neither there nor a sample away
	};

	/// Two pictures of one size. A corner put up turned is at the nearest millimetre, so an edge may fall a sample over.
	Compared compare(const Picture& one, const Picture& other) {
		constexpr float kSameColor = 0.03F;
		const auto		hasNear = [](const Picture& picture, std::size_t row, std::size_t column, glm::vec3 color) {
			 for (std::size_t nearRow = row - 1; nearRow <= row + 1; ++nearRow) {
				 for (std::size_t nearColumn = column - 1; nearColumn <= column + 1; ++nearColumn) {
					 const glm::vec3 difference = glm::abs(picture.colors[nearRow * picture.width + nearColumn] - color);
					 if (std::max({difference.x, difference.y, difference.z}) <= kSameColor) {
						 return true;
					 }
				 }
			 }
			 return false;
		};
		Compared result;
		for (std::size_t row = 1; row + 1 < one.width; ++row) {
			for (std::size_t column = 1; column + 1 < one.width; ++column) {
				const glm::vec3 first = one.colors[row * one.width + column];
				const glm::vec3 second = other.colors[row * one.width + column];
				result.drawn += first != glm::vec3(0.0F) || second != glm::vec3(0.0F) ? 1U : 0U;
				result.apart += !hasNear(other, row, column, first) || !hasNear(one, row, column, second) ? 1U : 0U;
			}
		}
		return result;
	}

	/// Where a house is put up: its literals, less `from`, are millimetres of the frame.
	struct Site {
		world::Frame frame = construction::test::landingFrame();
		Vec2i64		 from{0, 0};
	};

	/// 40 m from the pole, where a view a few steps away has the house at any turn. Its frame stands at the floor's first
	/// corner, as the structure's does.
	Site siteByThePole() { return {world::Frame::at(world::test::pointAt({"", 89.99964, 77.0})), {-2300, -1800}}; }

	class TurnedShapesTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
			const assets::ViewConfigRead read = assets::readViewConfig(test_support::repoRoot() / "assets" / "config", "rendering/view.xml");
			ASSERT_TRUE(read.config.has_value());
			config = *read.config;
		}
		void TearDown() override { assets::ConstructionRegistry::Get().clear(); }

		/// A house 4 m by 3 m, with a floor, a partition, a door, and a window, put up turned.
		static void build(construction::ConstructionWorld& world, std::uint32_t turnQuanta, const Site& site = {}) {
			const auto at = [&](std::int64_t x, std::int64_t y) { return site.frame.point(turnedPlace({x, y}, turnQuanta) - site.from); };
			const construction::CommitResult floor =
				construction::test::commitFoundation(world, {at(-2300, -1800), at(2300, -1800), at(2300, 1800), at(-2300, 1800)}, "Wood");
			ASSERT_TRUE(floor.ok());
			world.setState(floor.id, FoundationState::Built);
			const auto wall = [&](world::WorldPoint from, world::WorldPoint to) {
				const construction::SegmentCommitResult result = world.commitSegment(site.frame, site.frame.millimeters(from), site.frame.millimeters(to), "Wood", "Standard", floor.id, world.version());
				EXPECT_TRUE(result.ok());
				world.setSegmentState(result.id, FoundationState::Built);
				return result.id;
			};
			const construction::SegmentId north = wall(at(-2000, -1500), at(2000, -1500));
			wall(at(2000, -1500), at(2000, 1500));
			const construction::SegmentId south = wall(at(2000, 1500), at(-2000, 1500));
			wall(at(-2000, 1500), at(-2000, -1500));
			const construction::OpeningId door = world.addOpening(south, 0.3F, "Door", "Wood", "Regular");
			const construction::OpeningId window = world.addOpening(north, 0.6F, "Window", "Wood", "Regular");
			ASSERT_NE(door, construction::kInvalidOpening);
			ASSERT_NE(window, construction::kInvalidOpening);
			world.setOpeningState(door, FoundationState::Built);
			world.setOpeningState(window, FoundationState::Built);
		}

		assets::ViewConfig config;
	};

	glm::vec2 meters(Vec2i64 place) {
		return {static_cast<float>(place.x) * 0.001F, static_cast<float>(place.y) * 0.001F};
	}

} // namespace

TEST_F(TurnedShapesTest, ATurnedViewsWallsAreThoseOfAHouseBuiltTurned) {
	if (construction::tooCloseToPole(ecs::test::kLanding)) {
		GTEST_SKIP() << "nobody builds this near a pole";
	}
	const Site						site = siteByThePole();
	construction::ConstructionWorld straight;
	build(straight, 0, site);
	for (const worldview::WallLook look : {worldview::WallLook::ShortWalls, worldview::WallLook::FullHeight}) {
		for (const std::uint32_t turn : kTurns) {
			SCOPED_TRACE(turn);
			construction::ConstructionWorld turned;
			build(turned, turn);
			const auto drawn = [&](const construction::ConstructionWorld& world, std::uint32_t turnQuanta, worldview::WallViews& views) {
				const world::WorldPoint house = world.getVertex(world.getSegment(world.structures().front().walls.front())->v0)->point;
				world::WorldCamera		camera;
				camera.setCenter(worldview::test::middleTurning(house, turnQuanta * 0.01));
				camera.setRedrawTurn(0.0);
				const assets::RenderFrame frame(camera, 1600, 1200, 8.0F);
				views.sync({
					.world = world,
					.config = config,
					.viewRevision = 1,
					.renderingRevision = assets::ConstructionRegistry::Get().renderingRevision(),
					.look = look,
					.frame = &frame,
				});
				std::vector<const cedar::TessellatedMesh*> meshes;
				EXPECT_EQ(views.views().size(), 1U);
				for (const worldview::WallViewChunk& chunk : views.views().front()->chunks) {
					meshes.push_back(&chunk.mesh);
				}
				return meshes;
			};
			const auto originOf = [&](const construction::ConstructionWorld& world, const Site& at, std::uint32_t turnQuanta) {
				const construction::WallGraphShape shape =
					construction::wallGraphShapes(world, world.structures().front(), config.walls.taperFraction).front();
				return meters(turnedPlace(at.frame.millimeters(shape.originPoint) + at.from, turnQuanta));
			};
			worldview::WallViews turnedView;
			worldview::WallViews turnedHouse;
			const Compared		 compared = compare(
				  drawnPicture(drawn(straight, turn, turnedView), originOf(straight, site, turn), 4.0F),
				  drawnPicture(drawn(turned, 0, turnedHouse), originOf(turned, {}, 0), 4.0F)
			  );
			EXPECT_GT(compared.drawn, 1000U);
			// At 45 degrees a line along the light's own way is lit in one and not in the other: a twentieth holds it.
			EXPECT_LT(static_cast<double>(compared.apart), 0.05 * static_cast<double>(compared.drawn)) << compared.apart << " of " << compared.drawn;
		}
	}
}

TEST_F(TurnedShapesTest, ATurnedViewsFloorIsThatOfAHouseBuiltTurned) {
	if (construction::tooCloseToPole(ecs::test::kLanding)) {
		GTEST_SKIP() << "nobody builds this near a pole";
	}
	const std::int64_t lift = worldview::floorLiftMicrometers(assets::ConstructionRegistry::Get().constraints().foundationHeightMeters, config);
	const auto		   groupOf = [&](const construction::ConstructionWorld& world) {
		return construction::floorGroups(
					world, construction::piecesInReach(world, construction::test::landingFrame()), worldview::floorFaceReachMm(lift, config)
				)
			.front();
	};
	const auto viewOf = [&](const construction::FloorGroup& group) {
		worldview::FloorBuild build;
		build.group = std::make_shared<const construction::FloorGroup>(group);
		build.config = std::make_shared<const assets::ViewConfig>(config);
		build.floorLiftMicrometers = lift;
		build.pixelsPerMeter = 96.0F;
		build.patterns.push_back(assets::ConstructionRegistry::Get().getMaterial("Wood")->floorPattern);
		build.colors.push_back({0.6F, 0.4F, 0.2F, 1.0F});
		return worldview::buildFloorView(build);
	};
	const auto meshesOf = [](const worldview::FloorView& view) {
		std::vector<const cedar::TessellatedMesh*> meshes;
		for (const cedar::TessellatedMesh& chunk : view.chunks) {
			meshes.push_back(&chunk);
		}
		return meshes;
	};
	construction::ConstructionWorld straight;
	build(straight, 0);
	for (const std::uint32_t turn : kTurns) {
		SCOPED_TRACE(turn);
		construction::ConstructionWorld turned;
		build(turned, turn);
		const construction::FloorGroup inTurnedView = worldview::turnedShape(groupOf(straight), turn);
		const construction::FloorGroup builtTurned = groupOf(turned);
		const worldview::FloorView	   one = viewOf(inTurnedView);
		const worldview::FloorView	   other = viewOf(builtTurned);
		const Compared compared = compare(
			drawnPicture(meshesOf(one), meters(inTurnedView.origin), 3.2F), drawnPicture(meshesOf(other), meters(builtTurned.origin), 3.2F)
		);
		EXPECT_GT(compared.drawn, 5000U);
		EXPECT_LT(static_cast<double>(compared.apart), 0.01 * static_cast<double>(compared.drawn)) << compared.apart << " of " << compared.drawn;
	}
}

TEST_F(TurnedShapesTest, AFloorsHoleTurnsWithIt) {
	construction::ConstructionWorld world;
	(void)construction::test::floorRoundACourtyard(world, construction::test::landingFrame());
	const construction::FloorGroup straight =
		construction::floorGroups(world, construction::piecesInReach(world, construction::test::landingFrame()), 100).front();
	for (const std::uint32_t turn : kTurns) {
		const construction::FloorGroup turned = worldview::turnedShape(straight, turn);
		ASSERT_EQ(turned.floor.size(), 1U);
		const geometry::RegionPolygon&	   floor = turned.floor.front();
		const std::vector<geometry::Ring>& before = straight.members.front().holes;
		ASSERT_EQ(floor.holes.size(), 1U);
		ASSERT_EQ(turned.members.front().holes.size(), before.size());
		for (std::size_t corner = 0; corner < before.front().size(); ++corner) {
			EXPECT_EQ(turned.members.front().holes.front()[corner], turnedPlace(before.front()[corner], turn)) << turn;
		}
		EXPECT_NEAR(geometry::regionAreaSquareMeters(floor), 128.0, 0.05) << turn;
	}
}
