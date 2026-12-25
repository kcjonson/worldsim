#include "GlobeLattice.h"
#include "GroundTestWorld.h"

#include <globe/Frame.h>

#include <glm/geometric.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <random>
#include <vector>

using geometry::globe::Frame;
using geometry::globe::Planet;
using namespace world::globe;

// The triangle a direction is in is the one that the faces in a frame there give, for each turn: well inside a face, on the
// sides, and at the corners, where a wrong guess at the face would show.
TEST(GlobeLattice, EveryDirectionIsInItsOwnTriangle) {
	const Planet	planet = Planet::ofRadiusMeters(test_support::kEarthRadiusMeters);
	constexpr float kNear = 2.0e-3F;
	std::mt19937	random(4);
	const auto		drawn = [&] {
		 return static_cast<double>(random() % 2'000'001U) / 1.0e6 - 1.0;
	};
	int bySides = 0;
	for (int turn = 0; turn < GlobeLattice::kTurns; ++turn) {
		const GlobeLattice lattice(test_support::kEarthRadiusMeters, 105.0, turn);
		const auto		   count = static_cast<std::uint32_t>(lattice.steps());
		for (int i = 0; i < 800; ++i) {
			glm::dvec3 direction(drawn(), drawn(), drawn());
			if (glm::length(direction) < 0.1) {
				continue;
			}
			// Some moved to a face's side, by halving the way to another face.
			if (i % 5 == 0) {
				const auto faceAt = [&](const glm::dvec3& at) {
					const GlobeLattice::Face face = lattice.facesNear(Frame(planet, placeToward(planet, at)), 1.0).front();
					return std::array{face.first, face.stepU, face.stepV};
				};
				const auto from = faceAt(direction);
				glm::dvec3 beyond = -direction + glm::dvec3(drawn(), drawn(), drawn()) * 0.1;
				for (int halved = 0; halved < 34; ++halved) {
					const glm::dvec3 middle = 0.5 * (direction + beyond);
					(faceAt(middle) == from ? direction : beyond) = middle;
				}
			}
			const Frame					 frame(planet, placeToward(planet, direction));
			const auto					 faces = lattice.facesNear(frame, 5.0);
			const GlobeLattice::Triangle triangle = lattice.triangleAt(frame.up());
			bySides += faces.size() > 1 ? 1 : 0;
			const bool isFound = std::ranges::any_of(faces, [&](const GlobeLattice::Face& face) {
				// Where its corners' names say it is, from the weights.
				const auto nameAt = [&](const glm::i32vec2& corner) {
					const glm::u32vec2 cell(corner);
					return face.first * count + cell.x * face.stepU + cell.y * face.stepV;
				};
				const glm::vec2					  part(face.fraction);
				const bool						  isFar = part.x + part.y >= 1.0F;
				const std::array<glm::u32vec2, 3> names{
					nameAt(face.origin + (isFar ? 1 : 0)),
					nameAt(face.origin + glm::i32vec2(1, 0)),
					nameAt(face.origin + glm::i32vec2(0, 1))
				};
				const glm::vec3 weights = isFar ? glm::vec3(part.x + part.y - 1.0F, 1.0F - part.y, 1.0F - part.x)
												: glm::vec3(1.0F - part.x - part.y, part.x, part.y);
				return names == triangle.names && glm::length(weights - triangle.weights) < kNear;
			});
			// On a cell's side the spot may be told to be in either.
			const float least = std::min({triangle.weights.x, triangle.weights.y, triangle.weights.z});
			EXPECT_TRUE(isFound || std::abs(least) < kNear) << "turn " << turn;
			EXPECT_GE(least, -kNear);
		}
	}
	EXPECT_GT(bySides, 1'000);
}
