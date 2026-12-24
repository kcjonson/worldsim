// What can be told about the round planet's ground without looking at it: neighbours agree along a border, whatever their own
// frames, and nothing is lost on the way to the graphics card. The shader is checked by the build (check-shaders.cmake).

#include "ChunkPicture.h"
#include "GlobeLattice.h"

#include <world/globe/GroundTestWorld.h>

#include <glm/geometric.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <vector>

using namespace worldview::globe;
using world::globe::ChunkGround;
using world::globe::ChunkName;
using world::globe::GroundChunks;
using world::globe::MeshPoint;

namespace {

	const geometry::globe::Planet kEarth = geometry::globe::Planet::ofRadiusMeters(6'371'000.0);

	// A chunk and its neighbours, a river over their borders, drawn from what the game would draw them from.
	class Country {
	  public:
		explicit Country(double latitude, double longitude = 40.0)
			: chunks(kEarth),
			  planet(
				  world::globe::test_support::makeWorld(
					  kEarth,
					  64,
					  // Dry land of every kind, for the river to have two banks anywhere.
					  [](worldgen::TileId tile) {
						  constexpr auto kFirst = static_cast<std::uint32_t>(worldgen::Biome::TropicalRainforest);
						  constexpr auto kCount = static_cast<std::uint32_t>(worldgen::Biome::Count) - kFirst;
						  return static_cast<worldgen::Biome>(kFirst + (tile * 2'654'435'761U >> 8U) % kCount);
					  }
				  )
			  ),
			  middle(chunks.chunkAt(geometry::globe::placeAtLatitudeLongitude(kEarth, latitude, longitude))) {
			canopy.byBiome.fill(1.0F);
			const std::vector<MeshPoint> border = chunks.border(middle);
			crossing = border[border.size() / 3];
			water = world::globe::test_support::makeRiver({.planet = kEarth, .middle = chunks.mesh().place(crossing)});
		}

		const ChunkGround& ground(ChunkName name) {
			auto& made = grounds[name];
			if (!made) {
				made = std::make_unique<ChunkGround>(
					world::globe::makeChunkGround({.chunks = chunks, .planet = planet, .water = water, .name = name})
				);
			}
			return *made;
		}
		ChunkPicture picture(ChunkName name) {
			std::vector<const ChunkGround*> beside;
			for (const ChunkName& next : chunks.neighbours(name)) {
				beside.push_back(&ground(next));
			}
			return makeChunkPicture(
				{.chunks = chunks, .planet = planet, .ground = ground(name), .neighbours = beside, .rivers = {}, .canopy = canopy}
			);
		}

		GroundChunks				  chunks;
		worldgen::globe::PlanetBiomes planet;
		ChunkName					  middle;
		MeshPoint					  crossing; // on its border, in the river

	  private:
		world::grove::CanopyCover						  canopy;
		std::vector<geometry::globe::GroundPatch>		  water;
		std::map<ChunkName, std::unique_ptr<ChunkGround>> grounds;
	};

	std::vector<MeshPoint> sharedBorder(const GroundChunks& chunks, ChunkName one, ChunkName other) {
		std::vector<MeshPoint> first = chunks.border(one);
		std::vector<MeshPoint> second = chunks.border(other);
		std::ranges::sort(first);
		std::ranges::sort(second);
		std::vector<MeshPoint> out;
		std::ranges::set_intersection(first, second, std::back_inserter(out));
		return out;
	}

	glm::dvec4 tintAt(const ChunkPicture& picture, const glm::dvec2& flat) {
		const glm::dvec2 at = (flat - picture.mask.origin) / picture.mask.metersPerSquare;
		const glm::ivec2 base(glm::floor(at));
		const glm::dvec2 part = at - glm::floor(at);
		const auto		 texel = [&](int x, int y) {
			  return glm::dvec4(picture.tints[static_cast<std::size_t>((base.y + y) * (picture.mask.count.x + 1) + base.x + x)]);
		};
		return glm::mix(glm::mix(texel(0, 0), texel(1, 0), part.x), glm::mix(texel(0, 1), texel(1, 1), part.x), part.y);
	}

	// Metres to the shore, or a large number where no shore is near.
	double shoreAt(const ShorePicture& shore, const glm::dvec2& flat) {
		constexpr double kNowhere = 1e9;
		if (!shore.any()) {
			return kNowhere;
		}
		const glm::ivec2  tile(glm::floor((flat - shore.tiles.origin) / shore.tiles.metersPerSquare));
		const std::size_t number = shore.tileAt[shore.tiles.at(tile.x, tile.y)];
		if (number == ShorePicture::kNoTile) {
			return kNowhere;
		}
		const glm::dvec2 at = (flat - shore.tiles.origin - glm::dvec2(tile) * shore.tiles.metersPerSquare) *
								  static_cast<double>(ShorePicture::kDistancesPerMeter) +
							  0.5;
		const glm::ivec2 base(glm::floor(at));
		const glm::dvec2 part = at - glm::floor(at);
		constexpr auto	 kSide = static_cast<std::size_t>(ShorePicture::kDistanceSide);
		const auto		 texel = [&](int x, int y) {
			  const std::size_t index =
				  number * kSide * kSide + static_cast<std::size_t>(base.y + y) * kSide + static_cast<std::size_t>(base.x + x);
			  return shore.distances[index] / 32767.0 * ShorePicture::kDistanceRange;
		};
		return std::lerp(std::lerp(texel(0, 0), texel(1, 0), part.x), std::lerp(texel(0, 1), texel(1, 1), part.x), part.y);
	}

} // namespace

TEST(GlobeLattice, cornersHaveOneNameFromEveryFaceAndFrame) {
	const GlobeLattice lattice(6'371'000.0, 4.0);
	// Along the side two faces share, found by walking until the face changes.
	int sidesSeen = 0;
	for (double longitude = -180.0; longitude < 180.0; longitude += 0.7) {
		const geometry::globe::Frame frame(kEarth, geometry::globe::placeAtLatitudeLongitude(kEarth, 12.0, longitude));
		constexpr double			 kReach = 60'000.0;
		const auto					 faces = lattice.facesNear(frame, kReach);
		ASSERT_FALSE(faces.empty());
		ASSERT_LE(faces.size(), 5U);
		if (faces.size() != 2) {
			continue;
		}
		++sidesSeen;
		// The first face's side nearest the frame, stepped along: the other has a corner there with the same name.
		const auto nameAt = [&](const GlobeLattice::Face& face, const glm::dvec2& flat, bool& isCorner) {
			const glm::dvec2 steps = face.fraction + face.perMeter * flat / (1.0 + glm::dot(face.grow, flat));
			const glm::dvec2 whole = glm::round(steps);
			isCorner = glm::length(steps - whole) < 1e-3;
			const glm::u32vec2 at(face.origin + glm::i32vec2(whole));
			return face.first * static_cast<std::uint32_t>(lattice.steps()) + at.x * face.stepU + at.y * face.stepV;
		};
		const GlobeLattice::Face& face = faces[0];
		const glm::i32vec2		  origin = face.origin;
		const std::int32_t		  third = lattice.steps() - origin.x - origin.y;
		const std::int32_t		  nearest = std::min({origin.x, origin.y, third});
		int						  matched = 0;
		for (int along = 0; along < 5; ++along) {
			glm::dvec2 steps;
			if (nearest == origin.x) {
				steps = {-origin.x, along};
			} else if (nearest == origin.y) {
				steps = {along, -origin.y};
			} else {
				steps = {along, third - along};
			}
			const glm::dvec2 gap = steps - face.fraction;
			const glm::dmat2 back = glm::inverse(face.perMeter - glm::outerProduct(gap, face.grow));
			const glm::dvec2 flat = back * gap;
			bool			 isOne = false;
			bool			 isOther = false;
			const auto		 one = nameAt(faces[0], flat, isOne);
			const auto		 other = nameAt(faces[1], flat, isOther);
			ASSERT_TRUE(isOne);
			if (isOther && one == other) {
				++matched;
			}
		}
		EXPECT_EQ(matched, 5) << "at longitude " << longitude;
	}
	EXPECT_GT(sidesSeen, 3);
}

TEST(ChunkPicture, packingAPointLosesNothing) {
	for (std::size_t here = 0; here < 9; ++here) {
		for (std::size_t other = 0; other < 9; ++other) {
			for (int amount = 128; amount < 256; ++amount) {
				const std::uint16_t packed = packGround(here, other, static_cast<std::uint8_t>(amount));
				ASSERT_EQ(packed & 15U, here);
				ASSERT_EQ(packed >> 4U & 15U, other);
				ASSERT_EQ((packed >> 8U) + 128, amount);
			}
		}
	}
}

TEST(ChunkPicture, neighboursAgreeAlongTheirBorder) {
	for (const double latitude : {60.0, 89.54, 90.0}) {
		SCOPED_TRACE(latitude);
		Country			   country(latitude);
		const ChunkPicture one = country.picture(country.middle);
		int				   shoresSeen = 0;
		for (const ChunkName& next : country.chunks.neighbours(country.middle)) {
			const std::vector<MeshPoint> shared = sharedBorder(country.chunks, country.middle, next);
			if (std::ranges::find(shared, country.crossing) == shared.end()) {
				continue;
			}
			const ChunkPicture			 other = country.picture(next);
			const geometry::globe::Frame oneFrame = country.chunks.frame(one.name);
			const geometry::globe::Frame otherFrame = country.chunks.frame(other.name);
			double						 floorGap = 0.0;
			for (const MeshPoint& point : shared) {
				const auto		 place = country.chunks.mesh().place(point);
				const glm::dvec2 here = oneFrame.toMeters(place);
				const glm::dvec2 there = otherFrame.toMeters(place);
				// In levels of 255. The finest wave moves the ground's value by 7 percent end to end.
				const glm::dvec4 gap = glm::abs(tintAt(one, here) - tintAt(other, there));
				EXPECT_LT(gap.x, 8.0);
				EXPECT_LT(gap.y, 12.0);
				EXPECT_LT(gap.z, 24.0);
				floorGap += gap.w / static_cast<double>(shared.size());

				const double shoreHere = shoreAt(one.shore, here);
				const double shoreThere = shoreAt(other.shore, there);
				if (std::abs(shoreHere) < 2.0) {
					++shoresSeen;
					EXPECT_NEAR(shoreHere, shoreThere, 0.12);
				}
			}
			// A wood's floor ends within a texel or two, so single points of its edge may differ a good deal.
			EXPECT_LT(floorGap, 4.0);
		}
		EXPECT_GT(shoresSeen, 0);
	}
}

// A square that names a ground is drawn as nothing but that ground, with no further look.
TEST(ChunkPicture, noEdgeIsNearASquareThatNamesItsGround) {
	Country			   country(60.0);
	const ChunkPicture picture = country.picture(country.middle);
	const ChunkGround& ground = country.ground(country.middle);
	const auto		   frame = country.chunks.frame(picture.name);
	std::size_t		   named = 0;
	for (const std::uint8_t square : picture.squares) {
		named += (square & 15U) != kEdgeNear ? 1U : 0U;
	}
	EXPECT_GT(named, picture.squares.size() / 4);
	for (const auto& run : ground.edges.runs) {
		ground.edges.eachPlace(run, [&](const geometry::globe::Place& place) {
			const glm::dvec2 at = (frame.toMeters(place) - picture.mask.origin) / picture.mask.metersPerSquare;
			const glm::ivec2 square(glm::floor(at));
			EXPECT_EQ(picture.squares[picture.mask.at(square.x, square.y)] & 15U, kEdgeNear);
		});
	}
}
