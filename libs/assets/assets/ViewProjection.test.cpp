#include "assets/ViewProjection.h"

#include <gtest/gtest.h>

#include <glm/geometric.hpp>

using namespace assets;

TEST(ViewProjectionTest, TheGameViewKeepsTheGroundPlanAndForeshortensHeight) {
	const ViewConfig	 config;
	const ViewProjection view = gameProjection(config);
	EXPECT_EQ(projectToView({1.5F, 2.0F, 0.0F}, view), glm::vec2(1.5F, 2.0F));
	EXPECT_EQ(projectToView({1.5F, 2.0F, 1.0F}, view), glm::vec2(1.5F, 2.0F - config.heightRatio));
	EXPECT_GT(viewDepth({0.0F, 0.0F, 1.0F}, view), viewDepth({0.0F, 0.0F, 0.0F}, view)) << "a higher point is nearer";
}

TEST(ViewProjectionTest, TheFrontViewDrawsHeightUnscaledAndDepthNotAtAll) {
	const ViewProjection view = viewProjection(Viewpoint::Front, ViewConfig{});
	EXPECT_EQ(projectToView({0.4F, 0.0F, 1.7F}, view), glm::vec2(0.4F, -1.7F));
	EXPECT_EQ(projectToView({0.4F, 3.0F, 1.7F}, view), projectToView({0.4F, -3.0F, 1.7F}, view))
		<< "a step toward the viewer moves nothing";
	EXPECT_GT(viewDepth({0.0F, 1.0F, 0.0F}, view), viewDepth({0.0F, 0.0F, 2.0F}, view)) << "only the ground plan says what is nearer";
}

// A step along the ray lands on the same point of the screen, and is nearer.
TEST(ViewProjectionTest, TheRayPointsAtTheViewer) {
	for (const Viewpoint viewpoint : {Viewpoint::Game, Viewpoint::Front}) {
		const ViewProjection view = viewProjection(viewpoint, ViewConfig{});
		const glm::vec3		 point{0.3F, 0.7F, 1.1F};
		EXPECT_NEAR(glm::distance(projectToView(point, view), projectToView(point + viewRay(view), view)), 0.0F, 1.0e-6F);
		EXPECT_GT(viewDepth(point + viewRay(view), view), viewDepth(point, view));
	}
}
