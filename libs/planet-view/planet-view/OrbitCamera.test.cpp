#include "OrbitCamera.h"

#include <gtest/gtest.h>

#include <numbers>

using planetview::OrbitCamera;

// Seen from the camera the light stays in one place, up and to the right, however the globe is turned.
TEST(OrbitCameraTest, TheLightStaysPutInTheViewAsTheGlobeTurns) {
	OrbitCamera		camera;
	const glm::vec3 atRest = glm::mat3(camera.viewMatrix()) * camera.lightDirection();
	EXPECT_GT(atRest.x, 0.3F);
	EXPECT_GT(atRest.y, 0.2F);
	for (const float pitch : {-1.5F, 0.0F, 0.3F, 1.5F}) {
		for (int degrees = 0; degrees < 360; ++degrees) {
			camera.pitch = pitch;
			camera.yaw = static_cast<float>(degrees) * std::numbers::pi_v<float> / 180.0F;
			const glm::vec3 seen = glm::mat3(camera.viewMatrix()) * camera.lightDirection();
			EXPECT_NEAR(glm::length(seen - atRest), 0.0F, 1e-3F) << "turned " << degrees << " degrees, tilted " << pitch;
		}
	}
}
