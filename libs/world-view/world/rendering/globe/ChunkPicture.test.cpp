// What can be told about the round planet's ground without looking at it: neighbours agree along a border, whatever their own
// frames, and nothing is lost on the way to the graphics card. The shader is checked by the build (check-shaders.cmake).

#include "ChunkPicture.h"
#include "GlobeLattice.h"

#include <world/globe/GroundAnswers.h>
#include <world/globe/GroundTestWorld.h>
#include <world/globe/Groves.h>

#include <glm/geometric.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <span>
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
			: Country(
				  latitude,
				  longitude,
				  // Dry land of every kind, for the river to have two banks anywhere.
				  [](worldgen::TileId tile) {
					  constexpr auto kFirst = static_cast<std::uint32_t>(worldgen::Biome::TropicalRainforest);
					  constexpr auto kCount = static_cast<std::uint32_t>(worldgen::Biome::Count) - kFirst;
					  return static_cast<worldgen::Biome>(kFirst + (tile * 2'654'435'761U >> 8U) % kCount);
				  }
			  ) {}

		template <typename BiomeOfTile>
		Country(double latitude, double longitude, const BiomeOfTile& biomeOfTile)
			: chunks(kEarth),
			  planet(world::globe::test_support::makeWorld(kEarth, 64, biomeOfTile)),
			  middle(chunks.chunkAt(geometry::globe::placeAtLatitudeLongitude(kEarth, latitude, longitude))) {
			canopy.byBiome.fill(1.0F);
			const std::vector<MeshPoint> border = chunks.border(middle);
			crossing = border[border.size() / 3];
			water = world::globe::test_support::makeRiver({.planet = kEarth, .middle = chunks.mesh().place(crossing)});
		}

		// A pond in place of the river.
		void flood(const geometry::globe::Place& at, double radiusMeters) {
			const geometry::globe::Frame frame(kEarth, at);
			constexpr int				 kCorners = 100;
			geometry::globe::GroundPatch pond{.loops = {{}}};
			for (int i = 0; i < kCorners; ++i) {
				const double angle = -2.0 * std::numbers::pi * i / kCorners;
				pond.loops.front().push_back(frame.toPlace(glm::dvec2(std::cos(angle), std::sin(angle)) * radiusMeters));
			}
			water = {pond};
			grounds.clear();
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
		ChunkPicture picture(ChunkName name, std::span<const RiverCourse> rivers = {}) {
			std::vector<const ChunkGround*> beside;
			for (const ChunkName& next : chunks.neighbours(name)) {
				beside.push_back(&ground(next));
			}
			return makeChunkPicture(
				{.chunks = chunks, .planet = planet, .ground = ground(name), .neighbours = beside, .rivers = rivers, .canopy = canopy}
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
		if (shore.tileCount == 0) {
			return kNowhere;
		}
		const glm::ivec2 tile(glm::floor((flat - shore.tiles.origin) / shore.tiles.metersPerSquare));
		const int		 number = shore.tileAt[shore.tiles.at(tile.x, tile.y)];
		if (number == ShorePicture::kNoTile || number < shore.firstShore) {
			return kNowhere;
		}
		const glm::dvec2 at = (flat - shore.tiles.origin - glm::dvec2(tile) * shore.tiles.metersPerSquare) *
								  static_cast<double>(ShorePicture::kDistancesPerMeter) +
							  0.5;
		const glm::ivec2 base(glm::floor(at));
		const glm::dvec2 part = at - glm::floor(at);
		const auto		 texel = [&](int x, int y) {
			  return shore.distances.texels[shore.distances.at(number - shore.firstShore, base.x + x, base.y + y)] / 32767.0 *
					 ShorePicture::kDistanceRange;
		};
		return std::lerp(std::lerp(texel(0, 0), texel(1, 0), part.x), std::lerp(texel(0, 1), texel(1, 1), part.x), part.y);
	}

	// How far from a river's middle the shader finds a spot, in half widths, or a large number where no river is near.
	double fromMiddleAt(const ShorePicture& shore, const glm::dvec2& flat) {
		const glm::dvec2 inTiles = (flat - shore.tiles.origin) / shore.tiles.metersPerSquare;
		const glm::ivec2 tile(glm::floor(inTiles));
		const int		 number = shore.tileAt[shore.tiles.at(tile.x, tile.y)];
		if (number >= shore.channelCount) {
			return 1e9;
		}
		const glm::dvec2 at = (inTiles - glm::floor(inTiles)) * static_cast<double>(ShorePicture::kTileMeters) + 0.5;
		const glm::ivec2 base(glm::floor(at));
		const glm::dvec2 part = at - glm::floor(at);
		const auto		 texel = [&](int x, int y) {
			  const glm::i16vec4& channel = shore.channels.texels[shore.channels.at(number, base.x + x, base.y + y)];
			  return glm::dvec2(channel.y * ShorePicture::kFarFromChannel, channel.w * ShorePicture::kWidestHalf) / 32767.0;
		};
		const glm::dvec2 channel = glm::mix(glm::mix(texel(0, 0), texel(1, 0), part.x), glm::mix(texel(0, 1), texel(1, 1), part.x), part.y);
		return number < shore.firstShore ? channel.x : std::max(channel.x, 1.0 + shoreAt(shore, flat) / std::max(channel.y, 0.001));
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

// The way the shader goes: from a spot in the chunk's frame to its row by `originRow` and the strips' heights, and to its column
// by `rows`, either as the southern row of a strip or as the northern one.
TEST(ChunkPicture, everyMeshPointIsFoundByItsRow) {
	constexpr std::size_t kGrounds = world::globe::kGroundSurfaces.size();
	for (const double latitude : {60.0, 89.54, -90.0}) {
		SCOPED_TRACE(latitude);
		Country			   country(latitude);
		const ChunkPicture picture = country.picture(country.middle);
		const ChunkGround& ground = country.ground(country.middle);
		const auto&		   mesh = country.chunks.mesh();
		const auto		   frame = country.chunks.frame(picture.name);
		const double	   radius = mesh.rows().radiusMeters();
		const auto		   strips = static_cast<std::int64_t>(picture.rows.size());
		ASSERT_EQ(strips, ground.points.lastRow() - ground.points.firstRow());
		ASSERT_EQ(picture.pointsSize.y, strips + 1);
		ASSERT_EQ(picture.points.size(), static_cast<std::size_t>(picture.pointsSize.x) * static_cast<std::size_t>(picture.pointsSize.y));
		const double originNorth = world::globe::roughSpot(radius, frame.up()).northMeters;

		std::int64_t wrongRows = 0;
		std::int64_t wrongColumns = 0;
		std::int64_t wrongGrounds = 0;
		double		 furthest = 0.0;
		for (std::int64_t row = ground.points.firstRow(); row <= ground.points.lastRow(); ++row) {
			const auto		   line = mesh.row(row);
			const std::int64_t number = row - ground.points.firstRow();
			const double	   along = world::globe::roughSpot(radius, line.spot(0)).northMeters - originNorth + picture.originRow;
			// The strips next to a pole are of their own heights.
			const double inRows = number == 0		 ? 1.0 - (1.0 - along) / picture.firstStripMeters
								  : number == strips ? static_cast<double>(strips) - 1.0 +
														   (along - static_cast<double>(strips) + 1.0) / picture.lastStripMeters
													 : along;
			wrongRows += std::abs(inRows - static_cast<double>(number)) < 0.01 ? 0 : 1;

			ground.points.eachIn(row, [&](std::int64_t index, double, std::size_t point) {
				const glm::dvec3 spot = line.spot(index);
				const double	 fromAxis = std::sqrt(frame.up().x * frame.up().x + frame.up().y * frame.up().y);
				const double east = std::atan2(glm::dot(spot, frame.east()), (spot.x * frame.up().x + spot.y * frame.up().y) / fromAxis);
				const std::uint8_t* amounts = &ground.amounts[point * kGrounds];
				for (const bool southern : {true, false}) {
					const std::int64_t strip = southern ? number : number - 1;
					if (strip < 0 || strip >= strips) {
						continue;
					}
					const glm::vec4& lines = picture.rows[static_cast<std::size_t>(strip)];
					const glm::dvec2 of = southern ? glm::dvec2(lines.x, lines.y) : glm::dvec2(lines.z, lines.w);
					EXPECT_EQ(of.y < 0.0, line.points() == 1);
					const double column = of.x + (of.y < 0.0 ? 0.0 : east * of.y);
					const double whole = std::round(column);
					furthest = std::max(furthest, std::abs(column - whole));
					if (whole < 0.0 || whole >= picture.pointsSize.x) {
						++wrongColumns;
						continue;
					}
					const std::uint16_t texel =
						picture.points[static_cast<std::size_t>(number * picture.pointsSize.x) + static_cast<std::size_t>(whole)];
					const std::size_t here = texel & 15U;
					const std::size_t other = texel >> 4U & 15U;
					ASSERT_TRUE(here < kGrounds && other < kGrounds);
					std::uint8_t second = 0;
					for (std::size_t i = 0; i < kGrounds; ++i) {
						second = i != here ? std::max(second, amounts[i]) : second;
					}
					const bool isRight =
						amounts[here] == (texel >> 8U) + 128 && amounts[here] >= second && here != other && amounts[other] == second;
					wrongGrounds += isRight ? 0 : 1;
				}
			});
		}
		EXPECT_EQ(wrongRows, 0);
		EXPECT_EQ(wrongColumns, 0);
		EXPECT_EQ(wrongGrounds, 0);
		EXPECT_LT(furthest, 0.02);
	}
}

// They cover the chunk once, and all of its border.
TEST(ChunkPicture, trianglesFillTheChunk) {
	for (const double latitude : {0.0, 60.0, 89.54, 90.0}) {
		SCOPED_TRACE(latitude);
		Country						 country(latitude);
		const ChunkPicture			 picture = country.picture(country.middle);
		const std::vector<MeshPoint> border = country.chunks.border(country.middle);
		const auto					 frame = country.chunks.frame(picture.name);
		const auto					 area = [](const glm::dvec2& a, const glm::dvec2& b, const glm::dvec2& c) {
			  return 0.5 * ((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x));
		};
		double inside = 0.0;
		for (std::size_t i = 0; i < border.size(); ++i) {
			const glm::dvec2 from = frame.toMeters(country.chunks.mesh().place(border[i]));
			const glm::dvec2 to = frame.toMeters(country.chunks.mesh().place(border[(i + 1) % border.size()]));
			ASSERT_LT(glm::length(glm::dvec2(picture.corners[i].flat) - from), 0.002);
			inside += area(glm::dvec2(0.0), from, to);
		}
		double			  filled = 0.0;
		int				  turnedOver = 0;
		std::vector<bool> used(picture.corners.size(), false);
		ASSERT_EQ(picture.triangles.size() % 3, 0U);
		for (std::size_t i = 0; i < picture.triangles.size(); i += 3) {
			std::array<glm::dvec2, 3> at{};
			for (std::size_t j = 0; j < 3; ++j) {
				const std::uint16_t corner = picture.triangles[i + j];
				ASSERT_LT(corner, picture.corners.size());
				used[corner] = true;
				at[j] = glm::dvec2(picture.corners[corner].flat);
			}
			const double each = area(at[0], at[1], at[2]);
			filled += each;
			turnedOver += each * inside > 0.0 ? 0 : 1;
		}
		EXPECT_EQ(turnedOver, 0);
		EXPECT_NEAR(filled / inside, 1.0, 1e-5);
		EXPECT_TRUE(std::ranges::all_of(used, [](bool each) { return each; }));
	}
}

// Near a pole a border turns under its triangles the most, and the last band may be only a few rows high.
TEST(ChunkPicture, noTriangleIsTurnedOverNearAPole) {
	constexpr int kBands = 4;
	constexpr int kMostInBand = 5;
	const auto	  area = [](const glm::dvec2& a, const glm::dvec2& b, const glm::dvec2& c) {
		   return 0.5 * ((c.x - a.x) * (b.y - a.y) - (b.x - a.x) * (c.y - a.y));
	};
	// The second's last band is one row high, and the fourth's two.
	for (const double radius : {318'550.0, 418'519.0, 603'516.0, 567'805.0, 974'590.0, 6'371'000.0, 20'000'000.0, 63'710'000.0}) {
		const GroundChunks chunks(geometry::globe::Planet::ofRadiusMeters(radius));
		for (int fromPole = 0; fromPole < 2 * kBands; ++fromPole) {
			const std::int32_t band = fromPole < kBands ? chunks.firstBand() + fromPole : chunks.lastBand() - (fromPole - kBands);
			const std::int32_t inBand = chunks.chunksIn(band);
			const std::int32_t looked = std::min(inBand, kMostInBand);
			for (std::int32_t i = 0; i < looked; ++i) {
				const ChunkName name{.band = band, .number = i * inBand / looked};
				SCOPED_TRACE(testing::Message() << "radius " << radius << ", chunk " << name.band << ", " << name.number);
				const ChunkOutline outline = outlineOf(chunks, name);
				const std::size_t  border = outline.border.size();
				EXPECT_LT(outline.corners.size(), border * 1.15 + 3.0);
				double inside = 0.0;
				for (std::size_t j = 0; j < border; ++j) {
					inside += area(glm::dvec2(0.0), outline.border[j], outline.border[(j + 1) % border]);
				}
				double filled = 0.0;
				double least = 1.0;
				for (std::size_t j = 0; j < outline.triangles.size(); j += 3) {
					const auto at = [&](std::size_t k) {
						return glm::dvec2(outline.corners[outline.triangles[j + k]].flat);
					};
					const double each = area(at(0), at(1), at(2));
					filled += each;
					least = std::min(least, each);
				}
				EXPECT_GT(least, 0.0);
				EXPECT_NEAR(filled / inside, 1.0, 1e-5);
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

// A chunk's border can run for hundreds of metres along the middles of the picture's squares, a millimetre to one side of them
// or the other.
TEST(ChunkPicture, theSeaHasNoHolesAlongABorder) {
	Country			   country(45.0, 180.0, [](worldgen::TileId) { return worldgen::Biome::Ocean; });
	const ChunkPicture picture = country.picture(country.middle);
	const auto		   frame = country.chunks.frame(picture.name);
	int				   drawn = 0;
	for (int row = 0; row < picture.mask.count.y; ++row) {
		for (int column = 0; column < picture.mask.count.x; ++column) {
			const glm::dvec2 corner = picture.mask.origin + glm::dvec2(column, row) * picture.mask.metersPerSquare;
			const auto		 isDrawn = [&](const glm::dvec2& part) {
				  return country.chunks.chunkAt(frame.toPlace(corner + part * picture.mask.metersPerSquare)) == picture.name;
			};
			if (isDrawn({0.05, 0.05}) || isDrawn({0.95, 0.05}) || isDrawn({0.05, 0.95}) || isDrawn({0.95, 0.95})) {
				++drawn;
				ASSERT_NE(static_cast<ShorePicture::Water>(picture.squares[picture.mask.at(column, row)] >> 4U), ShorePicture::Water::None)
					<< corner.x << ", " << corner.y;
			}
		}
	}
	EXPECT_GT(drawn, 50'000);
}

// What is asked of the ground at a place is what is drawn there: its ground, its water, how far the shore is, and the floor of
// the woods that the trees go by.
TEST(ChunkPicture, isWhatTheGroundAnswers) {
	for (const double latitude : {-10.0, 70.0}) {
		SCOPED_TRACE(latitude);
		Country							  country(latitude);
		const ChunkPicture				  picture = country.picture(country.middle);
		const double					  radius = country.chunks.mesh().rows().radiusMeters();
		const auto						  frame = country.chunks.frame(picture.name);
		const world::globe::GroundAnswers answers(
			country.chunks, country.ground(country.middle), world::defaultSurfaceFieldParams(country.planet.world().params.seed)
		);
		const world::globe::Groves groves(radius, country.planet.world().params.seed);
		std::map<int, int>		   grounds;
		int						   open = 0;
		int						   shores = 0;
		int						   floors = 0;
		for (int row = 0; row < picture.mask.count.y; ++row) {
			for (int column = 0; column < picture.mask.count.x; ++column) {
				const std::size_t number = picture.mask.at(column, row);
				const glm::dvec2  corner = picture.mask.origin + glm::dvec2(column, row) * picture.mask.metersPerSquare;
				const glm::dvec2  part(0.13 + 0.07 * (row % 11), 0.13 + 0.07 * (column % 11));
				const glm::dvec2  flat = corner + part * picture.mask.metersPerSquare;
				const auto		  place = frame.toPlace(flat);
				if (country.chunks.chunkAt(place) != picture.name) {
					continue;
				}
				if (const int ground = picture.squares[number] & 15U; ground != kEdgeNear) {
					ASSERT_EQ(answers.surfaceAt(place), world::globe::kGroundSurfaces[static_cast<std::size_t>(ground)]);
					++grounds[ground];
				}
				const bool isWet = answers.isInsideWater(place);
				const auto water = static_cast<ShorePicture::Water>(picture.squares[number] >> 4U);
				ASSERT_TRUE(water == ShorePicture::Water::Near || isWet == (water == ShorePicture::Water::Open));
				open += water == ShorePicture::Water::Open ? 1 : 0;
				// Below 0 in water.
				const double drawn = shoreAt(picture.shore, flat);
				if (std::abs(drawn) < 1.5) {
					if (std::abs(drawn) > 0.05) {
						ASSERT_EQ(isWet, drawn < 0.0);
					}
					if (!isWet) {
						ASSERT_NEAR(answers.metersToWater(place, 5.0), std::abs(drawn), 0.05);
					}
					++shores;
				}
				const glm::dvec3 way(directionOf(frame.toPlace(corner)));
				const float		 floor = world::globe::forestFloor(1.0F, groves.standAt(way), groves.gapAt(way));
				const auto		 texel = picture.tints[static_cast<std::size_t>(row * (picture.mask.count.x + 1) + column)].w;
				ASSERT_NEAR(static_cast<double>(floor) * 255.0, static_cast<double>(texel), 1.0);
				floors += texel > 0 ? 1 : 0;
			}
		}
		EXPECT_GE(grounds.size(), 2U);
		EXPECT_GT(open + shores, 100);
		EXPECT_GT(shores, 50);
		EXPECT_GT(floors, 1'000);
	}
}

// Sand laid over a muddy bank would be a thin line along it. There is sand by the water only where the ground there is sand.
TEST(ChunkPicture, noLineOfSandRunsThroughMud) {
	int sandy = 0;
	for (const auto& [biome, latitude] :
		 {std::pair(worldgen::Biome::TemperateDeciduousForest, 50.0),
		  std::pair(worldgen::Biome::HotDesert, 50.0),
		  std::pair(worldgen::Biome::HotDesert, 30.0),
		  std::pair(worldgen::Biome::HotDesert, 10.0),
		  std::pair(worldgen::Biome::HotDesert, -20.0)}) {
		SCOPED_TRACE(std::string(worldgen::biomeToString(biome)) + " at " + std::to_string(latitude));
		Country							  country(latitude, 40.0, [biome](worldgen::TileId) { return biome; });
		const ChunkPicture				  picture = country.picture(country.middle);
		const ShorePicture&				  shore = picture.shore;
		const auto						  frame = country.chunks.frame(picture.name);
		const world::globe::GroundAnswers answers(
			country.chunks, country.ground(country.middle), world::defaultSurfaceFieldParams(country.planet.world().params.seed)
		);
		int muddy = 0;
		int lined = 0;
		for (std::size_t tile = 0; tile < shore.tiles.size(); ++tile) {
			const int number = shore.tileAt[tile];
			if (number == ShorePicture::kNoTile || number < shore.firstShore) {
				continue;
			}
			const auto		 columns = static_cast<std::size_t>(shore.tiles.count.x);
			const glm::dvec2 corner =
				shore.tiles.origin +
				glm::dvec2(static_cast<double>(tile % columns), static_cast<double>(tile / columns)) * shore.tiles.metersPerSquare;
			for (int row = 1; row <= ShorePicture::kTileMeters / ShorePicture::kLookMeters; ++row) {
				for (int column = 1; column <= ShorePicture::kTileMeters / ShorePicture::kLookMeters; ++column) {
					const glm::dvec2 at = corner + (glm::dvec2(column, row) - 0.5) * double{ShorePicture::kLookMeters};
					const auto		 place = frame.toPlace(at);
					const double	 meters = shoreAt(shore, at);
					if (meters < 0.1 || meters > 1.5 || country.chunks.chunkAt(place) != picture.name) {
						continue;
					}
					const int sand = shore.looks.texels[shore.looks.at(number - shore.firstShore, column, row)].z;
					if (answers.surfaceAt(place) == world::Surface::Mud) {
						++muddy;
						lined += sand > 25 ? 1 : 0;
					} else {
						sandy += sand > 100 ? 1 : 0;
					}
				}
			}
		}
		EXPECT_GT(muddy, 100);
		EXPECT_LE(lined, muddy / 50);
	}
	EXPECT_GT(sandy, 5);
}

// A stream narrower than the picture's step is one dark line down its middle, not a row of blobs, and where it runs into a river
// no line shows in the water but the two middles.
TEST(ChunkPicture, aNarrowStreamsMiddleIsWhole) {
	Country			 country(60.0);
	const auto		 frame = country.chunks.frame(country.middle);
	const glm::dvec2 crossing = frame.toMeters(country.chunks.mesh().place(country.crossing));
	const glm::dvec2 inland = glm::normalize(-crossing);
	constexpr double kStreamHalf = 0.8;
	constexpr double kRiverHalf = 6.0;
	for (const double turned : {0.3, 0.8, 1.2}) {
		SCOPED_TRACE(turned);
		const glm::dvec2 mouth = crossing + inland * 60.0;
		country.flood(frame.toPlace(mouth), 25.0);
		const glm::dvec2		   along(std::cos(turned), std::sin(turned));
		const glm::dvec2		   across(-along.y, along.x);
		std::array<RiverCourse, 2> courses;
		for (int i = -10; i <= 10; ++i) {
			courses[0].points.push_back({.place = frame.toPlace(mouth + along * (3.0 * i)), .halfWidthMeters = kRiverHalf});
		}
		for (int i = 10; i >= 0; --i) {
			courses[1].points.push_back({.place = frame.toPlace(mouth + across * (2.0 * i)), .halfWidthMeters = kStreamHalf});
		}
		const ShorePicture shore = country.picture(country.middle, courses).shore;
		int				   seen = 0;
		for (double down = -20.0; down <= 20.0; down += 0.1) {
			for (double off = -8.0; off <= 18.0; off += 0.1) {
				const double fromMiddle = fromMiddleAt(shore, mouth + along * down + across * off);
				if (fromMiddle > 1e8) {
					continue;
				}
				++seen;
				const double truth = std::min(std::abs(off) / kRiverHalf, off < kRiverHalf ? 2.0 : std::abs(down) / kStreamHalf);
				if (std::abs(off) < 0.3 || (off > 0.0 && std::abs(down) < 0.05)) {
					// At the bank it is broader, and so paler.
					ASSERT_LT(fromMiddle, std::abs(off - kRiverHalf) < 2.0 ? 0.5 : 0.35) << down << " m along, " << off << " m across";
				}
				constexpr double kWobble = 0.3; // the water's edge from where its half width has it
				const bool		 isByWater = std::abs(off) < kRiverHalf + kWobble || std::abs(down) < kStreamHalf + kWobble;
				if (truth > 1.0 && isByWater) {
					ASSERT_GT(fromMiddle, 0.3) << down << " m along, " << off << " m across";
				}
			}
		}
		EXPECT_GT(seen, 90'000);
	}
}

// Where a river ends in other water, no line goes on from its middle.
TEST(ChunkPicture, noMiddleIsPastARiversEnd) {
	Country			 country(60.0);
	const auto		 frame = country.chunks.frame(country.middle);
	const glm::dvec2 crossing = frame.toMeters(country.chunks.mesh().place(country.crossing));
	const glm::dvec2 end = crossing - glm::normalize(crossing) * 60.0;
	country.flood(frame.toPlace(end), 25.0);
	for (const double half : {0.8, 6.0}) {
		SCOPED_TRACE(half);
		const glm::dvec2 along(std::cos(0.8), std::sin(0.8));
		RiverCourse		 course;
		for (int i = -10; i <= 0; ++i) {
			course.points.push_back({.place = frame.toPlace(end + along * (3.0 * i)), .halfWidthMeters = half});
		}
		const ShorePicture shore = country.picture(country.middle, std::span(&course, 1)).shore;
		const double	   reach = std::max(half, ShorePicture::kLeastHalf);
		int				   seen = 0;
		for (double down = 0.0; down <= 20.0; down += 0.1) {
			for (double off = -12.0; off <= 12.0; off += 0.1) {
				const double fromMiddle = fromMiddleAt(shore, end + along * down + glm::dvec2(-along.y, along.x) * off);
				if (fromMiddle < 1e8) {
					++seen;
					ASSERT_GT(fromMiddle, std::min(std::hypot(down, off) / reach, ShorePicture::kFarFromChannel) - 0.15)
						<< down << " m on, " << off << " m across";
				}
			}
		}
		EXPECT_GT(seen, 1'000);
	}
}

// What is left out to save time may not show: here each spot looks at everything.
TEST(ChunkPicture, isWhatThePlainSlowWayMakes) {
	constexpr double	  kGone = 1.0e9;
	constexpr std::size_t kGrounds = world::globe::kGroundSurfaces.size();
	int					  wrongDistances = 0;
	int					  wrongChannels = 0;
	int					  wrongWater = 0;
	int					  wrongSquares = 0;
	int					  distancesSeen = 0;
	int					  channelsSeen = 0;
	int					  landSeen = 0;
	int					  squaresSeen = 0;
	for (const double latitude : {60.0, 89.54}) {
		Country		country(latitude);
		const auto	frame = country.chunks.frame(country.middle);
		RiverCourse course;
		{
			// Past the crossing, now wider and now narrower.
			const glm::dvec2 crossing = frame.toMeters(country.chunks.mesh().place(country.crossing));
			for (int i = -60; i <= 60; ++i) {
				course.points.push_back(
					{.place = frame.toPlace(crossing + glm::dvec2(2.5 * i, 20.0 * std::sin(i / 9.0))),
					 .halfWidthMeters = 5.0 + 2.0 * std::sin(i / 3.0)}
				);
			}
		}
		const ChunkPicture	picture = country.picture(country.middle, std::span(&course, 1));
		const ShorePicture& shore = picture.shore;

		struct Line {
			glm::dvec2 from{0.0};
			glm::dvec2 to{0.0};
		};
		// The nearest spot of a line, as the share of the way along it and how far it is.
		const auto nearest = [](const Line& line, const glm::dvec2& at) {
			const glm::dvec2 along = line.to - line.from;
			const double	 share = std::clamp(glm::dot(at - line.from, along) / std::max(glm::dot(along, along), 1e-18), 0.0, 1.0);
			return std::pair(share, glm::length(at - line.from - along * share));
		};

		std::vector<Line> shores;
		const auto		  addShores = [&](const ChunkGround& ground) {
			   for (const auto& link : ground.water.shores) {
				   shores.push_back({frame.toMeters(link.from), frame.toMeters(link.to)});
			   }
		};
		addShores(country.ground(country.middle));
		for (const ChunkName& next : country.chunks.neighbours(country.middle)) {
			addShores(country.ground(next));
		}
		std::vector<Line> reaches;
		for (std::size_t i = 0; i + 1 < course.points.size(); ++i) {
			reaches.push_back({frame.toMeters(course.points[i].place), frame.toMeters(course.points[i + 1].place)});
		}

		// Below 0 in the water, which is on a line's left from above, where y runs south.
		const auto distanceAmong = [&](const std::vector<Line>& lines, const glm::dvec2& at) {
			double best = kGone;
			double squareness = 0.0;
			for (const Line& line : lines) {
				const auto [share, meters] = nearest(line, at);
				if (meters > std::abs(best) + 1e-7) {
					continue;
				}
				// Of two that meet at the nearest spot, the one more nearly square to the way there has the side.
				const glm::dvec2 along = glm::normalize(line.to - line.from);
				const glm::dvec2 gap = at - glm::mix(line.from, line.to, share);
				const double	 turn = along.x * gap.y - along.y * gap.x;
				if (meters < std::abs(best) - 1e-7 || std::abs(turn) > squareness) {
					best = turn < 0.0 ? -meters : meters;
					squareness = std::abs(turn);
				}
			}
			return best;
		};

		const int squaresPerTile = static_cast<int>(std::lround(shore.tiles.metersPerSquare / picture.mask.metersPerSquare));
		for (int row = 0; row < shore.tiles.count.y; ++row) {
			for (int column = 0; column < shore.tiles.count.x; ++column) {
				const glm::dvec2  corner = shore.tiles.origin + glm::dvec2(column, row) * shore.tiles.metersPerSquare;
				const int		  number = shore.tileAt[shore.tiles.at(column, row)];
				std::vector<Line> near;
				for (const Line& line : shores) {
					if (nearest(line, corner + 0.5 * ShorePicture::kTileMeters).second < 24.0) {
						near.push_back(line);
					}
				}
				if (number != ShorePicture::kNoTile && number >= shore.firstShore) {
					for (int y = 0; y < ShorePicture::kDistanceSide; ++y) {
						for (int x = 0; x < ShorePicture::kDistanceSide; ++x) {
							const double texel = shore.distances.texels[shore.distances.at(number - shore.firstShore, x, y)] / 32767.0 *
												 ShorePicture::kDistanceRange;
							const double meters =
								distanceAmong(near, corner + (glm::dvec2(x, y) - 0.5) / double{ShorePicture::kDistancesPerMeter});
							if (std::abs(meters) < ShorePicture::kWaterMeters) {
								++distancesSeen;
								wrongDistances += std::abs(texel - meters) < 0.001 ? 0 : 1;
							}
						}
					}
				}
				if (number < shore.channelCount) {
					for (int y = 0; y < ShorePicture::kChannelSide; ++y) {
						for (int x = 0; x < ShorePicture::kChannelSide; ++x) {
							double fromMiddle = ShorePicture::kFarFromChannel;
							for (std::size_t i = 0; i < reaches.size(); ++i) {
								const auto [share, meters] = nearest(reaches[i], corner + glm::dvec2(x, y) - 0.5);
								fromMiddle = std::min(
									fromMiddle,
									meters / std::lerp(course.points[i].halfWidthMeters, course.points[i + 1].halfWidthMeters, share)
								);
							}
							const double texel =
								shore.channels.texels[shore.channels.at(number, x, y)].y / 32767.0 * ShorePicture::kFarFromChannel;
							++channelsSeen;
							wrongChannels += std::abs(std::abs(texel) - fromMiddle) < 0.001 ? 0 : 1;
						}
					}
				}
				// Squares with a shore as near as it shows on land.
				for (int y = row * squaresPerTile; y < std::min((row + 1) * squaresPerTile, picture.mask.count.y); ++y) {
					for (int x = column * squaresPerTile; x < std::min((column + 1) * squaresPerTile, picture.mask.count.x); ++x) {
						const double meters =
							distanceAmong(near, picture.mask.origin + (glm::dvec2(x, y) + 0.5) * picture.mask.metersPerSquare);
						if (meters > 0.0 && meters < ShorePicture::kLandMeters - 0.2) {
							++landSeen;
							wrongWater += shore.water[picture.mask.at(x, y)] == ShorePicture::Water::Near ? 0 : 1;
						}
					}
				}
			}
		}

		// Every square that a point's triangles reach into has the point's ground, or an edge. A bit for each ground.
		constexpr double		   kTriangleMeters = 1.45;
		constexpr double		   kRounding = 0.001;
		const ChunkGround&		   ground = country.ground(country.middle);
		std::vector<std::uint32_t> surely(picture.mask.size(), 0);
		std::vector<std::uint32_t> perhaps(picture.mask.size(), 0);
		for (std::int64_t row = ground.points.firstRow(); row <= ground.points.lastRow(); ++row) {
			const auto line = country.chunks.mesh().row(row);
			ground.points.eachIn(row, [&](std::int64_t index, double, std::size_t point) {
				const glm::dvec3	spot = line.spot(index);
				const double		scale = country.chunks.mesh().rows().radiusMeters() / glm::dot(spot, frame.up());
				const glm::dvec2	at = glm::dvec2(glm::dot(spot, frame.east()), glm::dot(spot, frame.south())) * scale;
				const auto*			amounts = &ground.amounts[point * kGrounds];
				const auto*			most = std::max_element(amounts, amounts + kGrounds);
				const bool			edge = world::globe::metersOf(*most) < kEdgeReachMeters;
				const std::uint32_t bit = 1U << (edge ? std::uint32_t{kEdgeNear} : static_cast<std::uint32_t>(most - amounts));
				for (const auto& [reach, marks] :
					 {std::pair(kTriangleMeters - kRounding, &surely), std::pair(kTriangleMeters + kRounding, &perhaps)}) {
					const glm::ivec2 low(glm::floor((at - reach - picture.mask.origin) / picture.mask.metersPerSquare));
					const glm::ivec2 high(glm::floor((at + reach - picture.mask.origin) / picture.mask.metersPerSquare));
					for (int y = std::max(low.y, 0); y <= std::min(high.y, picture.mask.count.y - 1); ++y) {
						for (int x = std::max(low.x, 0); x <= std::min(high.x, picture.mask.count.x - 1); ++x) {
							(*marks)[picture.mask.at(x, y)] |= bit;
						}
					}
				}
			});
		}
		for (std::size_t square = 0; square < picture.squares.size(); ++square) {
			const std::uint32_t named = picture.squares[square] & 15U;
			const bool			isRight = named == kEdgeNear ? surely[square] == 0 || (perhaps[square] & (perhaps[square] - 1U)) != 0 ||
														   perhaps[square] == 1U << kEdgeNear
															 : (surely[square] & ~(1U << named)) == 0 && (perhaps[square] & 1U << named) != 0;
			++squaresSeen;
			wrongSquares += isRight ? 0 : 1;
		}
	}
	EXPECT_EQ(wrongDistances, 0);
	EXPECT_EQ(wrongChannels, 0);
	EXPECT_EQ(wrongWater, 0);
	EXPECT_EQ(wrongSquares, 0);
	EXPECT_GT(distancesSeen, 100'000);
	EXPECT_GT(channelsSeen, 1'000);
	EXPECT_GT(landSeen, 300);
	EXPECT_GT(squaresSeen, 100'000);
}

TEST(TileSheet, hasRoomForEveryTileAndLittleMore) {
	for (const int tiles : {0, 1, 15, 16, 17, 97, 607, 1000, 4096}) {
		SCOPED_TRACE(tiles);
		TileSheet<int> sheet(2, tiles);
		EXPECT_EQ(sheet.texels.size(), static_cast<std::size_t>(sheet.size.x) * static_cast<std::size_t>(sheet.size.y));
		EXPECT_LE(sheet.texels.size(), static_cast<std::size_t>(tiles + 8) * 4);
		for (int tile = 0; tile < tiles; ++tile) {
			sheet.put(tile, std::array{4 * tile + 1, 4 * tile + 2, 4 * tile + 3, 4 * tile + 4});
		}
		for (int tile = 0; tile < tiles; ++tile) {
			ASSERT_EQ(sheet.texels[sheet.at(tile, 0, 0)], 4 * tile + 1);
			ASSERT_EQ(sheet.texels[sheet.at(tile, 1, 1)], 4 * tile + 4);
		}
	}
}

// A course may run on over the horizon, where a flat frame has no place for it.
TEST(ShorePicture, aRiverOverTheHorizonIsNotSeen) {
	Country			   country(60.0);
	const auto		   frame = country.chunks.frame(country.middle);
	const ShorePicture dry = country.picture(country.middle).shore;
	EXPECT_GT(dry.tileCount, 0);
	// Infinitely far is right of and below everything, so a line there from the far left goes over the chunk.
	for (const double way : {1.0, -1.0}) {
		SCOPED_TRACE(way);
		RiverCourse		 far;
		constexpr double kStep = 1e-6;
		const glm::dvec3 aside = way * glm::normalize(frame.east() + frame.south());
		for (int i = -20; i <= 20; ++i) {
			far.points.push_back({.place = geometry::globe::placeToward(kEarth, aside + frame.up() * (i * kStep)), .halfWidthMeters = 6.0});
		}
		const ShorePicture same = country.picture(country.middle, std::span(&far, 1)).shore;
		EXPECT_EQ(dry.tileAt, same.tileAt);
		EXPECT_EQ(dry.distances.texels, same.distances.texels);
		EXPECT_EQ(same.channelCount, 0);
	}
}
