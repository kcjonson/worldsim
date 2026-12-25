#pragma once

#include "OrbitCamera.h"

#include <worldgen/data/LatLon.h>

#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <vector>

namespace planetview {

// Ray-sphere intersect against the unit sphere; returns world-space hit position.
inline std::optional<glm::vec3> raySphereHit(const glm::vec3& origin, const glm::vec3& dir) {
    // Unit sphere at origin: |P + t*D|^2 = 1
    float b = 2.0F * glm::dot(origin, dir);
    float c = glm::dot(origin, origin) - 1.0F;
    float disc = b * b - 4.0F * c;
    if (disc < 0.0F) return std::nullopt;
    float t = (-b - std::sqrt(disc)) * 0.5F;
    if (t < 0.0F) t = (-b + std::sqrt(disc)) * 0.5F;
    if (t < 0.0F) return std::nullopt;
    return origin + t * dir;
}

// Convert NDC (x,y in [-1,1]) to a world-space ray.
inline glm::vec3 ndcToRay(float ndcX, float ndcY,
                           const glm::mat4& invProj, const glm::mat4& invView) {
    glm::vec4 clipDir(ndcX, ndcY, -1.0F, 1.0F);
    glm::vec4 viewDir = invProj * clipDir;
    viewDir.z = -1.0F; viewDir.w = 0.0F;
    glm::vec4 worldDir = invView * viewDir;
    return glm::normalize(glm::vec3(worldDir));
}

// Try to pick a lat/lon from NDC coordinates: latitude -90 to 90, longitude -180 to 180.
inline std::optional<worldgen::LatLon> pick(const OrbitCamera& cam, float aspect, float ndcX, float ndcY) {
    glm::mat4 view = cam.viewMatrix();
    glm::mat4 proj = cam.projMatrix(aspect);
    glm::mat4 invProj = glm::inverse(proj);
    glm::mat4 invView = glm::inverse(view);

    glm::vec3 ray = ndcToRay(ndcX, ndcY, invProj, invView);
    glm::vec3 origin = cam.position();

    auto hit = raySphereHit(origin, ray);
    if (!hit) return std::nullopt;

    glm::vec3 p = glm::normalize(*hit);
    float lat = std::asin(std::clamp(p.z, -1.0F, 1.0F));
    float lon = std::atan2(p.y, p.x); // NOLINT

    constexpr float kRad2Deg = 57.2957795F;
    return worldgen::LatLon{static_cast<double>(lat * kRad2Deg), static_cast<double>(lon * kRad2Deg)};
}

// Project a unit-sphere point to screen pixel coordinates.
// Returns false if the point is behind the camera.
inline bool projectToScreen(const glm::vec3& unitPos, const OrbitCamera& cam,
                             float aspect, int vpW, int vpH,
                             float& outX, float& outY) {
    glm::mat4 mvp = cam.mvpMatrix(aspect);
    glm::vec4 clip = mvp * glm::vec4(unitPos, 1.0F);
    if (clip.w <= 0.0F) return false;
    glm::vec3 ndc = glm::vec3(clip) / clip.w;
    if (ndc.z < -1.0F || ndc.z > 1.0F) return false;
    outX = (ndc.x * 0.5F + 0.5F) * static_cast<float>(vpW);
    outY = (1.0F - (ndc.y * 0.5F + 0.5F)) * static_cast<float>(vpH);
    return true;
}

// Convert a LatLon to a unit-sphere position.
inline glm::vec3 latLonToUnitSphere(worldgen::LatLon position) {
    constexpr float kDeg2Rad = 0.01745329F;
    float lat = static_cast<float>(position.latDeg) * kDeg2Rad;
    float lon = static_cast<float>(position.lonDeg) * kDeg2Rad;
    float cosLat = std::cos(lat);
    return { cosLat * std::cos(lon), cosLat * std::sin(lon), std::sin(lat) };
}

// The outline of the ground within `radians` of a pole, on the unit sphere, cut off where the globe turns away from
// a camera at `eye`. Convex on the screen, and empty when none of that ground faces the camera.
inline std::vector<glm::vec3> groundRoundPole(bool north, double radians, const glm::vec3& eye) {
    constexpr int    kCorners = 180;
    constexpr double kTurn = 2.0 * std::numbers::pi;
    const auto corner = [&](int number) {
        const double way = kTurn * static_cast<double>(number) / kCorners;
        return glm::dvec3(std::sin(radians) * std::cos(way), std::sin(radians) * std::sin(way),
                          north ? std::cos(radians) : -std::cos(radians));
    };
    // Above the tangent plane of the horizon.
    const auto rise = [&](const glm::dvec3& point) { return glm::dot(point, glm::dvec3(eye)) - 1.0; };
    std::vector<glm::vec3> out;
    for (int number = 0; number < kCorners; ++number) {
        const glm::dvec3 from = corner(number);
        const glm::dvec3 to = corner((number + 1) % kCorners);
        const double     fromRise = rise(from);
        const double     toRise = rise(to);
        if (fromRise > 0.0) {
            out.emplace_back(from);
        }
        if ((fromRise > 0.0) != (toRise > 0.0)) {
            out.emplace_back(from + (to - from) * (fromRise / (fromRise - toRise)));
        }
    }
    return out;
}

} // namespace planetview
