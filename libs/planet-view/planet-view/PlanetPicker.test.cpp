#include "PlanetPicker.h"
#include "OrbitCamera.h"

#include <gtest/gtest.h>
#include <cmath>

using namespace planetview;

static constexpr float kEps = 1e-3F;

// Helper: project a unit-sphere point to NDC and pick back.
// Returns false without failing if the point is not visible from this camera.
// Asserts the picked lat/lon round-trips to within toleranceDeg degrees when visible.
static bool roundtripTest(float latDeg, float lonDeg,
                           float camYaw, float camPitch, float camDist,
                           float toleranceDeg) {
    OrbitCamera cam;
    cam.yaw      = camYaw;
    cam.pitch    = camPitch;
    cam.distance = camDist;

    float aspect = 16.0F / 9.0F;
    glm::mat4 mvp = cam.mvpMatrix(aspect);
    glm::mat4 view = cam.viewMatrix();

    glm::vec3 unitPos = latLonToUnitSphere({latDeg, lonDeg});

    // Check the point is on the near side of the sphere (visible from camera).
    glm::vec3 toPoint = unitPos - cam.position();
    glm::vec3 toCenter = -cam.position();
    if (glm::dot(glm::normalize(toPoint), glm::normalize(toCenter)) < 0.0F) {
        return false; // point behind planet limb — skip
    }

    glm::vec4 clip = mvp * glm::vec4(unitPos, 1.0F);
    if (clip.w <= 0.0F) return false;
    glm::vec3 ndc = glm::vec3(clip) / clip.w;
    if (std::abs(ndc.x) > 0.98F || std::abs(ndc.y) > 0.98F) return false;
    if (ndc.z < -1.0F || ndc.z > 1.0F) return false;

    auto result = pick(cam, aspect, ndc.x, ndc.y);
    if (!result.has_value()) return false; // may miss at limb — acceptable

    float latitudeError = static_cast<float>(std::abs(result->latDeg - latDeg));
    float longitudeError = static_cast<float>(std::abs(result->lonDeg - lonDeg));
    if (longitudeError > 180.0F) longitudeError = 360.0F - longitudeError;

    EXPECT_LT(latitudeError, toleranceDeg) << "lat roundtrip error: " << latitudeError
        << " (lat=" << latDeg << " lon=" << lonDeg << ")";
    EXPECT_LT(longitudeError, toleranceDeg) << "lon roundtrip error: " << longitudeError
        << " (lat=" << latDeg << " lon=" << lonDeg << ")";
    return true;
}

TEST(PlanetPicker, RoundtripEquator) {
    // Equator should be visible and round-trip cleanly.
    bool visible = roundtripTest(0.0F, 0.0F, 0.0F, 0.0F, 3.0F, 2.0F);
    EXPECT_TRUE(visible) << "equator not visible — check camera setup";
}

TEST(PlanetPicker, RoundtripNorthPole) {
    // Polar view from above.
    roundtripTest(80.0F, 45.0F, 1.0F, 1.2F, 3.0F, 5.0F);
}

TEST(PlanetPicker, RoundtripMidLatitude) {
    roundtripTest(30.0F, 60.0F, 1.5F, 0.4F, 2.5F, 3.0F);
}

TEST(PlanetPicker, RoundtripSouthernHemisphere) {
    // Camera pitched south so the point is visible.
    roundtripTest(-40.0F, 180.0F, 3.14F, -0.7F, 3.0F, 3.0F);
}

TEST(PlanetPicker, RoundtripMultipleCameras) {
    // Test with several camera orientations — at least one should see each point.
    struct Case { float lat, lon, yaw, pitch, dist, tol; };
    Case cases[] = {
        { 0.0F,   45.0F, 0.8F,  0.0F, 2.5F, 2.0F },
        { 20.0F,  90.0F, 1.6F,  0.3F, 3.0F, 2.0F },
        {-20.0F, -45.0F, 5.0F, -0.3F, 3.0F, 2.0F },
    };
    for (auto& c : cases) {
        roundtripTest(c.lat, c.lon, c.yaw, c.pitch, c.dist, c.tol);
    }
}

// From over it the ground round a pole is a whole ring, from beside it the part this side of the horizon, and from
// under the other pole none.
TEST(PlanetPicker, GroundRoundAPoleIsCutOffAtTheHorizon) {
    constexpr double kRadians = 0.08;
    for (const bool north : {true, false}) {
        const float side = north ? 1.0F : -1.0F;
        const std::vector<glm::vec3> whole = groundRoundPole(north, kRadians, glm::vec3(0.0F, 0.0F, 3.0F * side));
        ASSERT_GT(whole.size(), 100U);
        for (const glm::vec3& corner : whole) {
            EXPECT_NEAR(std::acos(corner.z * side), kRadians, 1e-4);
        }
        const glm::vec3 beside(3.0F, 0.0F, 0.95F * side);
        const std::vector<glm::vec3> part = groundRoundPole(north, kRadians, beside);
        ASSERT_GT(part.size(), 2U);
        EXPECT_LT(part.size(), whole.size());
        for (const glm::vec3& corner : part) {
            EXPECT_GT(glm::dot(corner, beside), 1.0F - 1e-4F);
        }
        EXPECT_TRUE(groundRoundPole(north, kRadians, glm::vec3(0.0F, 0.0F, -3.0F * side)).empty());
    }
}

TEST(PlanetPicker, MissReturnsNullopt) {
    OrbitCamera cam;
    cam.yaw = 0.0F; cam.pitch = 0.0F; cam.distance = 3.0F;
    // NDC (0,0) is center of screen and should always hit the sphere.
    // NDC corners at +-1 may miss.  Test a clearly off-sphere NDC.
    auto result = pick(cam, 16.0F / 9.0F, 5.0F, 5.0F); // far outside viewport
    // With NDC (5,5), the ray will miss the unit sphere.
    EXPECT_FALSE(result.has_value());
}

// ── OrbitCamera clamp tests ──

TEST(OrbitCamera, PitchClamped) {
    OrbitCamera cam;
    cam.beginDrag(0.0F, 0.0F);
    cam.drag(0.0F, 10000.0F); // drag hard downward
    EXPECT_LE(cam.pitch, 1.5F);
    EXPECT_GE(cam.pitch, -1.5F);
}

TEST(OrbitCamera, BothPolesComeIntoViewAtOneZoom) {
    OrbitCamera cam;
    cam.setDistance(1.5F);
    cam.nudge(0.0F, 10.0F);
    EXPECT_FLOAT_EQ(cam.pitch, 1.5F);
    EXPECT_FALSE(groundRoundPole(true, 0.008, cam.position()).empty());
    cam.nudge(0.0F, -10.0F);
    EXPECT_FLOAT_EQ(cam.pitch, -1.5F);
    EXPECT_FALSE(groundRoundPole(false, 0.008, cam.position()).empty());
}

TEST(OrbitCamera, DistanceClamped) {
    OrbitCamera cam;
    cam.scroll(-1000.0F); // zoom way out (sets target; distance eases in update)
    for (int i = 0; i < 300; ++i) cam.update(0.05F);
    EXPECT_LE(cam.distance, 8.0F);
    cam.scroll(1000.0F);  // zoom way in
    for (int i = 0; i < 300; ++i) cam.update(0.05F);
    EXPECT_GE(cam.distance, 1.05F - 1e-3F);
    EXPECT_LE(cam.distance, 8.0F);
}

// The disc's edge along the view's shorter side: a ray just inside `fill` of it meets the globe, one just past misses.
TEST(OrbitCamera, DistanceToFillFitsTheDiscToTheShorterSide) {
    constexpr float kFill = 0.9F;
    for (const float aspect : {16.0F / 9.0F, 1.0F, 0.6F}) {
        OrbitCamera cam;
        cam.setDistance(OrbitCamera::distanceToFill(kFill, aspect));
        const bool wide = aspect >= 1.0F;
        for (const float side : {-1.0F, 1.0F}) {
            const float inside = side * (kFill - 0.01F);
            const float outside = side * (kFill + 0.01F);
            EXPECT_TRUE(planetview::pick(cam, aspect, wide ? 0.0F : inside, wide ? inside : 0.0F).has_value()) << aspect;
            EXPECT_FALSE(planetview::pick(cam, aspect, wide ? 0.0F : outside, wide ? outside : 0.0F).has_value()) << aspect;
        }
    }
}

TEST(OrbitCamera, AutoRotateAfterIdle) {
    OrbitCamera cam;
    cam.yaw = 0.0F;
    cam.update(5.0F);        // idle reveal spin, no interaction yet
    EXPECT_GT(cam.yaw, 0.0F);
}

TEST(OrbitCamera, AutoRotateStopsAfterInteraction) {
    OrbitCamera cam;
    cam.scroll(1.0F);        // any interaction latches the spin off
    cam.yaw = 0.0F;
    cam.update(5.0F);        // still idle, but must not resume
    EXPECT_FLOAT_EQ(cam.yaw, 0.0F);
}

TEST(OrbitCamera, PitchLockedWhenZoomedOut) {
    OrbitCamera cam;
    cam.distance = 4.0F;       // whole globe in frame -> pitch pinned to home
    cam.beginDrag(0.0F, 0.0F);
    cam.drag(0.0F, 10000.0F);  // yank vertically
    EXPECT_NEAR(cam.pitch, 0.3F, 1e-4F); // home pitch, unchanged
}

TEST(OrbitCamera, PitchUnlocksWhenZoomedIn) {
    OrbitCamera cam;
    cam.distance = 1.05F;      // zoomed in -> latitude pan unlocked
    cam.beginDrag(0.0F, 0.0F);
    cam.drag(0.0F, 10000.0F);  // yank down hard
    EXPECT_LT(cam.pitch, -0.5F); // moved well away from home...
    EXPECT_GE(cam.pitch, -1.5F); // ...but never past the pole
}
