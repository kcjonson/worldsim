#include "GlobeGroundRenderer.h"

#include <glm/geometric.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <vector>

using namespace worldview::globe;
using world::globe::ChunkName;
using world::globe::GroundChunks;

namespace {

	double cross(const glm::dvec2& one, const glm::dvec2& other) {
		return one.x * other.y - one.y * other.x;
	}

	bool isInside(const std::vector<glm::dvec2>& border, const glm::dvec2& at) {
		bool inside = false;
		for (std::size_t i = 0; i < border.size(); ++i) {
			const glm::dvec2 from = border[i];
			const glm::dvec2 to = border[(i + 1) % border.size()];
			if ((from.y > at.y) != (to.y > at.y) && at.x < from.x + (at.y - from.y) / (to.y - from.y) * (to.x - from.x)) {
				inside = !inside;
			}
		}
		return inside;
	}

} // namespace

// Laid without the fan, a chunk is still filled and nothing is drawn past its border, which bends the most by a pole.
TEST(GlobeGroundRenderer, aChunkIsFilledWithoutAFan) {
	constexpr int kBands = 2;
	for (const double radius : {100'000.0, 603'516.0, 6'371'000.0}) {
		const GroundChunks chunks(geometry::globe::Planet::ofRadiusMeters(radius));
		const std::int32_t middleBand = (chunks.firstBand() + chunks.lastBand()) / 2;
		int				   relaid = 0;
		for (int i = 0; i < 3 * kBands; ++i) {
			const std::int32_t band = i < kBands	   ? chunks.firstBand() + i
									  : i < 2 * kBands ? chunks.lastBand() - (i - kBands)
													   : middleBand + (i - 2 * kBands);
			if (band < chunks.firstBand() || band > chunks.lastBand()) {
				continue;
			}
			const ChunkName name{.band = band, .number = chunks.chunksIn(band) / 3};
			SCOPED_TRACE(testing::Message() << "radius " << radius << ", chunk " << name.band << ", " << name.number);
			const ChunkOutline				 outline = outlineOf(chunks, name);
			const std::vector<std::uint16_t> triangles = withoutFan(outline.corners, outline.triangles);
			relaid += triangles == outline.triangles ? 0 : 1;

			const auto area = [&](const std::vector<std::uint16_t>& each) {
				double sum = 0.0;
				for (std::size_t j = 0; j < each.size(); j += 3) {
					const glm::dvec2 at(outline.corners[each[j]].flat);
					sum +=
						0.5 * cross(glm::dvec2(outline.corners[each[j + 1]].flat) - at, glm::dvec2(outline.corners[each[j + 2]].flat) - at);
				}
				return sum;
			};
			ASSERT_EQ(triangles.size() % 3, 0U);
			EXPECT_NEAR(area(triangles) / area(outline.triangles), 1.0, 1e-6);

			const std::size_t rim = outline.border.size();
			int				  outside = 0;
			for (std::size_t j = 0; j < triangles.size(); ++j) {
				const std::uint16_t one = triangles[j];
				const std::uint16_t other = triangles[j - j % 3 + (j + 1) % 3];
				if (one < rim && other < rim) {
					continue; // the border itself
				}
				const glm::dvec2 half = 0.5 * (glm::dvec2(outline.corners[one].flat) + glm::dvec2(outline.corners[other].flat));
				outside += isInside(outline.border, half) ? 0 : 1;
			}
			EXPECT_EQ(outside, 0);
		}
		EXPECT_GT(relaid, 0);
	}
}
