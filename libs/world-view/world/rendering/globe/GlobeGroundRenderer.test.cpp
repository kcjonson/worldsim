#include "GlobeGroundRenderer.h"

#include "BaseShader.h"
#include "world/rendering/GlTest.test.h"

#include <assets/AssetRegistry.h>
#include <cedar/backend/gl/GLBackend.h>
#include <cedar/primitives/Primitives.h>
#include <cedar/resources/RenderTarget.h>
#include <test-support/TempFolder.h>
#include <world/globe/GroundTestWorld.h>

#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <glm/geometric.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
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

	struct GlFixture {
		GLFWwindow* window = nullptr;
		bool		ok = false;
		std::string failure;

		GlFixture() {
			failure = worldsim::test::startGlfw();
			if (!failure.empty()) {
				return;
			}
			window = worldsim::test::createHiddenWindow(64, "globe-ground-test", failure);
			if (window == nullptr) {
				return;
			}
			glfwMakeContextCurrent(window);
			std::unique_ptr<cedar::backend::gl::GLBackend> backend = cedar::backend::gl::GLBackend::create();
			if (backend == nullptr) {
				failure = "GLBackend::create failed";
				return;
			}
			cedar::Primitives::init(std::move(backend), base_shader::source());
			ok = true;
		}
		~GlFixture() {
			if (ok) {
				cedar::Primitives::shutdown();
			}
			if (window != nullptr) {
				glfwDestroyWindow(window);
			}
		}
		GlFixture(const GlFixture&) = delete;
		GlFixture& operator=(const GlFixture&) = delete;
	};

	// Draws one chunk with a ground for every level: each a colour of its own, in stripes that run east and west so that a turned
	// one shows, and with edges of many widths. Needs a GL context.
	class Drawing {
	  public:
		static constexpr int kSide = 1025;

		Drawing() {
			constexpr std::array<const char*, 9> kNames = {
				"Mud", "Sand", "Dirt", "GrassShort", "Grass", "GrassMeadow", "GrassTall", "Rock", "Snow"
			};
			const std::filesystem::path folder = files.path() / "Ground";
			std::filesystem::create_directories(folder);
			std::ofstream xml(folder / "Ground.xml");
			xml << "<?xml version=\"1.0\"?><AssetDefinitions>";
			for (std::size_t i = 0; i < kNames.size(); ++i) {
				xml << std::format(
					"<AssetDef><defName>Ground_Test{0}</defName><role>ground</role><assetType>procedural</assetType>"
					"<generator><scriptPath>{0}.lua</scriptPath></generator><surface>{0}</surface><period>4</period>"
					"<pixelsPerMeter>16</pixelsPerMeter><variantCount>1</variantCount><rotate>none</rotate>"
					"<transition><width>{1}</width><offset>{2}</offset><stain>0.5</stain></transition></AssetDef>",
					kNames[i],
					0.2 + 0.1 * static_cast<double>(i),
					i % 2 == 0 ? 0.3 : -0.3
				);
				std::ofstream(folder / (std::string(kNames[i]) + ".lua")) << std::format(
					R"(
local function stripe(top, bottom, light)
    local path = Path()
    path:addVertex(0, top)
    path:addVertex(4, top)
    path:addVertex(4, bottom)
    path:addVertex(0, bottom)
    path:setColor({} * light, {} * light, {} * light, 1.0)
    path:close()
    asset:addPath(path)
end
stripe(0, 4, 0.5)
stripe(1, 3, 1.0)
)",
					0.2 + 0.4 * static_cast<double>(i % 3),
					0.2 + 0.4 * static_cast<double>(i / 3),
					0.9 - 0.09 * static_cast<double>(i)
				);
			}
			xml << "</AssetDefinitions>";
			xml.close();
			auto& registry = assets::AssetRegistry::Get();
			registry.clearDefinitions();
			registry.loadDefinitionsFromFolder(files.path().string(), assets::AssetChecks::Game);
			tiles.emplace(worldview::GroundTileBank::Args{});
			while (tiles->bakeNext()) {}
			EXPECT_TRUE(tiles->errors().empty()) << (tiles->errors().empty() ? "" : tiles->errors().front());
			renderer.emplace(*tiles);
			target = cedar::RenderTarget::create(kSide, kSide);
		}
		~Drawing() { assets::AssetRegistry::Get().clearDefinitions(); }
		Drawing(const Drawing&) = delete;
		Drawing& operator=(const Drawing&) = delete;

		struct View {
			double	   pixelsPerMeter = 1.0;
			glm::dvec2 aside{0.0}; // metres from the chunk's middle to the view's
			bool	   skips = true;
		};
		// Its pixels, rows from the south.
		std::vector<glm::u8vec4> draw(const std::shared_ptr<const ChunkPicture>& picture, const View& view) {
			const glm::dvec3   above = picture->up * picture->radiusMeters + picture->east * view.aside.x + picture->south * view.aside.y;
			const GroundCamera camera(
				{.above = above,
				 .radiusMeters = picture->radiusMeters,
				 .pixelsPerMeter = view.pixelsPerMeter,
				 .viewport = glm::dvec2(kSide)}
			);
			target.begin();
			glClearColor(0.0F, 0.0F, 0.0F, 0.0F);
			glClear(GL_COLOR_BUFFER_BIT);
			EXPECT_TRUE(renderer->render({.camera = camera, .chunks = {&picture, 1}, .seed = 7, .skips = view.skips}));
			target.end();
			std::vector<glm::u8vec4> out(static_cast<std::size_t>(kSide) * kSide);
			target.readPixels({&out.front().x, out.size() * sizeof(glm::u8vec4)});
			return out;
		}

		// Draws several into the window, and says which of them are drawn.
		std::vector<bool> show(
			const std::vector<std::shared_ptr<const ChunkPicture>>& pictures,
			const std::vector<std::shared_ptr<const ChunkPicture>>& soon = {}
		) {
			const GroundCamera camera(
				{.above = pictures.front()->up,
				 .radiusMeters = pictures.front()->radiusMeters,
				 .pixelsPerMeter = 1.0,
				 .viewport = glm::dvec2(64.0)}
			);
			EXPECT_TRUE(renderer->render({.camera = camera, .chunks = pictures, .soon = soon, .seed = 7, .uploadBytes = uploadBytes}));
			std::vector<bool> out;
			out.reserve(pictures.size());
			for (const auto& picture : pictures) {
				out.push_back(renderer->has(*picture));
			}
			return out;
		}
		std::size_t uploadBytes = 1; // one picture a call

		std::size_t onCard() const { return renderer->uploaded().size(); }

		// How many pixels come out otherwise when nothing is skipped.
		std::int64_t skippedWrongly(const std::shared_ptr<const ChunkPicture>& picture, double pixelsPerMeter) {
			const auto quick = draw(picture, {.pixelsPerMeter = pixelsPerMeter});
			const auto whole = draw(picture, {.pixelsPerMeter = pixelsPerMeter, .skips = false});
			EXPECT_GT(std::ranges::count_if(whole, [](const glm::u8vec4& pixel) { return pixel.a > 0; }), kSide * kSide / 2);
			std::int64_t wrong = 0;
			for (std::size_t i = 0; i < quick.size(); ++i) {
				wrong += quick[i] == whole[i] ? 0 : 1;
			}
			return wrong;
		}

	  private:
		test_support::TempFolder				 files{"globe-ground"};
		std::optional<worldview::GroundTileBank> tiles;
		std::optional<GlobeGroundRenderer>		 renderer;
		cedar::RenderTarget						 target;
	};

	const geometry::globe::Planet kEarth = geometry::globe::Planet::ofRadiusMeters(6'371'000.0);

	// A chunk on an Earth that is all grass, with a river of some width through it.
	ChunkPicture grassAt(const geometry::globe::Place& place, double riverMeters = 0.0) {
		namespace support = world::globe::test_support;
		const GroundChunks						  chunks(kEarth);
		const worldgen::globe::PlanetBiomes		  planet(support::makeUniform(kEarth, worldgen::Biome::TemperateGrassland));
		const ChunkName							  name = chunks.chunkAt(place);
		std::vector<geometry::globe::GroundPatch> water;
		if (riverMeters > 0.0) {
			const auto middle = chunks.frame(name).toPlace(glm::dvec2(0.0));
			water = support::makeRiver({.planet = kEarth, .middle = middle, .widthMeters = riverMeters});
		}
		const world::globe::ChunkGround ground =
			world::globe::makeChunkGround({.chunks = chunks, .planet = planet, .water = water, .name = name});
		const world::grove::CanopyCover canopy;
		return makeChunkPicture({.chunks = chunks, .planet = planet, .ground = ground, .neighbours = {}, .rivers = {}, .canopy = canopy});
	}

	// Every two grounds side by side, each pair in a few rows of its own, with an edge every 8 m and all the ground within 4 m
	// of one.
	std::shared_ptr<const ChunkPicture> everyEdge() {
		constexpr int kRows = 4;
		ChunkPicture  picture = grassAt(geometry::globe::placeAtLatitudeLongitude(kEarth, 45.0, 10.0));
		struct Pair {
			std::size_t upper;
			std::size_t lower;
		};
		std::vector<Pair> pairs;
		for (std::size_t upper = 1; upper < worldview::kLandLevels; ++upper) {
			for (std::size_t lower = 0; lower < upper; ++lower) {
				pairs.push_back({upper, lower});
			}
		}
		for (int row = 0; row < picture.pointsSize.y; ++row) {
			const Pair& pair = pairs[static_cast<std::size_t>(row / kRows) % pairs.size()];
			for (int column = 0; column < picture.pointsSize.x; ++column) {
				const int	 past = 4 - std::abs(column % 16 - 8); // metres into the upper one
				const bool	 isUpper = past >= 0;
				const double amount = 127.5 + std::abs(past) * 127.5 / 4.0;
				picture.points[static_cast<std::size_t>(row * picture.pointsSize.x + column)] = packGround(
					isUpper ? pair.upper : pair.lower,
					isUpper ? pair.lower : pair.upper,
					static_cast<std::uint8_t>(std::clamp(std::lround(amount), 128L, 255L))
				);
			}
		}
		std::ranges::fill(picture.squares, packSquare(kEdgeNear, ShorePicture::Water::None));
		return std::make_shared<const ChunkPicture>(std::move(picture));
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

// Ground too far from an edge for one to show is drawn without looking for it.
TEST(GlobeGroundRenderer, noEdgeIsSkippedThatShows) {
	GlFixture gl;
	SKIP_OR_FAIL_WITHOUT_GL(gl);
	Drawing	   drawing;
	const auto picture = everyEdge();
	// From far off a band is a pixel wide and has one wave of noise. Near by it has them all.
	for (const double pixelsPerMeter : {2.0, 8.0}) {
		EXPECT_EQ(drawing.skippedWrongly(picture, pixelsPerMeter), 0) << "at " << pixelsPerMeter << " pixels a metre";
	}
}

// A chunk that no whorl reaches is drawn without one. The textures' pole is 15 km from the north pole, and the whorl 1,500 m
// round it, so these are the chunk in its middle, and some that it reaches only a corner or a side of.
TEST(GlobeGroundRenderer, noWhorlIsSkippedThatShows) {
	GlFixture gl;
	SKIP_OR_FAIL_WITHOUT_GL(gl);
	Drawing						 drawing;
	const double				 radius = static_cast<double>(kEarth.radiusMillimeters()) / 1000.0;
	const double				 aside = 15'000.0 / radius;
	const geometry::globe::Frame frame(kEarth, geometry::globe::placeToward(kEarth, glm::dvec3{std::sin(aside), 0.0, std::cos(aside)}));
	for (const glm::dvec2& meters : {glm::dvec2{0.0, 0.0}, {1700.0, 0.0}, {0.0, 1700.0}, {-1700.0, 0.0}, {1200.0, 1200.0}}) {
		const auto picture = std::make_shared<const ChunkPicture>(grassAt(frame.toPlace(meters)));
		EXPECT_EQ(drawing.skippedWrongly(picture, 2.0), 0) << "the chunk " << meters.x << " m east and " << meters.y << " m south";
	}
}

// Every other row and column of pixels here is a millimetre short of the side of a square, or past it, which is where a lookup
// can round into the next. Dry squares have to look as they do with no water in the chunk, and open ones as if all of it were.
TEST(GlobeGroundRenderer, aSquareBesideAShoreIsNotTakenForIt) {
	GlFixture gl;
	SKIP_OR_FAIL_WITHOUT_GL(gl);
	Drawing			   drawing;
	const ChunkPicture river = grassAt(geometry::globe::placeAtLatitudeLongitude(kEarth, 45.0, 10.0), 40.0);
	const auto		   allOf = [&](ShorePicture::Water water) {
		ChunkPicture out = river;
		out.shore = {};
		for (std::uint8_t& square : out.squares) {
			square = packSquare(square & 15U, water);
		}
		return std::make_shared<const ChunkPicture>(std::move(out));
	};
	const auto dry = allOf(ShorePicture::Water::None);
	const auto open = allOf(ShorePicture::Water::Open);
	const auto wet = std::make_shared<const ChunkPicture>(river);
	for (const double aside : {-0.001, 0.001}) {
		const Drawing::View view{.pixelsPerMeter = 1.0, .aside = glm::dvec2(aside)};
		const auto			drawn = drawing.draw(wet, view);
		const auto			drawnDry = drawing.draw(dry, view);
		const auto			drawnOpen = drawing.draw(open, view);
		std::array<int, 2>	seen{};
		std::array<int, 2>	wrong{};
		for (int row = 0; row < Drawing::kSide; ++row) {
			for (int column = 0; column < Drawing::kSide; ++column) {
				const std::size_t pixel = static_cast<std::size_t>(row) * Drawing::kSide + static_cast<std::size_t>(column);
				const glm::dvec2  flat = glm::dvec2(column - Drawing::kSide / 2, Drawing::kSide / 2 - row) + aside;
				const glm::ivec2  square(glm::floor((flat - river.mask.origin) / river.mask.metersPerSquare));
				const bool		  isInMask =
					glm::all(glm::greaterThanEqual(square, glm::ivec2(0))) && glm::all(glm::lessThan(square, glm::ivec2(river.mask.count)));
				if (!isInMask || drawnDry[pixel].a == 0) {
					continue;
				}
				const auto water = static_cast<ShorePicture::Water>(river.squares[river.mask.at(square.x, square.y)] >> 4U);
				if (water == ShorePicture::Water::Near) {
					continue;
				}
				const bool isOpen = water == ShorePicture::Water::Open;
				++seen[isOpen ? 1 : 0];
				wrong[isOpen ? 1 : 0] += drawn[pixel] == (isOpen ? drawnOpen : drawnDry)[pixel] ? 0 : 1;
			}
		}
		EXPECT_GT(seen[0], 10'000);
		EXPECT_GT(seen[1], 1'000);
		EXPECT_EQ(wrong[0], 0) << "of " << seen[0] << " dry pixels, " << aside << " m past the squares' sides";
		EXPECT_EQ(wrong[1], 0) << "of " << seen[1] << " open ones, " << aside << " m past the squares' sides";
	}
}

TEST(GlobeGroundRenderer, whatMayShowSoonIsSentAfterWhatShows) {
	GlFixture gl;
	SKIP_OR_FAIL_WITHOUT_GL(gl);
	Drawing			   drawing;
	const GroundChunks chunks(kEarth);
	const ChunkName	   name = chunks.chunkAt(geometry::globe::placeAtLatitudeLongitude(kEarth, 45.0, 10.0));
	const auto		   one = std::make_shared<const ChunkPicture>(grassAt(chunks.frame(name).origin()));
	const auto		   other = std::make_shared<const ChunkPicture>(grassAt(chunks.frame(chunks.neighbours(name).front()).origin()));
	const auto		   newOther = std::make_shared<const ChunkPicture>(*other);
	using Drawn = std::vector<bool>;
	EXPECT_EQ(drawing.show({one}, {other}), Drawn{true});
	EXPECT_EQ(drawing.onCard(), 1U);
	EXPECT_EQ(drawing.show({one}, {other}), Drawn{true});
	EXPECT_EQ(drawing.onCard(), 2U);
	EXPECT_EQ(drawing.show({other}), Drawn{true}) << "at once";
	EXPECT_EQ(drawing.onCard(), 1U);

	drawing.show({one}, {other});
	drawing.show({one}, {other});
	EXPECT_EQ(drawing.show({one}, {newOther}), Drawn{true}); // it isn't in view, so the old one isn't kept for it
	EXPECT_EQ(drawing.onCard(), 2U);
	EXPECT_EQ(drawing.show({newOther}), Drawn{true});
}

// Each row that comes into view does so in one frame.
TEST(GlobeGroundRenderer, asManyGoToTheCardAsFit) {
	GlFixture gl;
	SKIP_OR_FAIL_WITHOUT_GL(gl);
	Drawing											 drawing;
	const GroundChunks								 chunks(kEarth);
	const ChunkName									 name = chunks.chunkAt(geometry::globe::placeAtLatitudeLongitude(kEarth, 45.0, 10.0));
	std::vector<std::shared_ptr<const ChunkPicture>> row{std::make_shared<const ChunkPicture>(grassAt(chunks.frame(name).origin()))};
	for (const ChunkName& beside : chunks.neighbours(name)) {
		row.push_back(std::make_shared<const ChunkPicture>(grassAt(chunks.frame(beside).origin())));
	}
	ASSERT_GE(row.size(), 4U);
	std::size_t bytes = 0;
	for (const auto& picture : row) {
		bytes += picture->bytes();
	}
	drawing.uploadBytes = row[0]->bytes() + row[1]->bytes();
	drawing.show(row);
	EXPECT_EQ(drawing.onCard(), 2U);
	drawing.uploadBytes = bytes;
	drawing.show(row);
	EXPECT_EQ(drawing.onCard(), row.size());
}

// The first picture of each chunk shows at once, and new ones for two that show already show together.
TEST(GlobeGroundRenderer, newPicturesChangeInOneFrame) {
	GlFixture gl;
	SKIP_OR_FAIL_WITHOUT_GL(gl);
	Drawing			   drawing;
	const GroundChunks chunks(kEarth);
	const ChunkName	   name = chunks.chunkAt(geometry::globe::placeAtLatitudeLongitude(kEarth, 45.0, 10.0));
	const auto		   one = std::make_shared<const ChunkPicture>(grassAt(chunks.frame(name).origin()));
	const auto		   other = std::make_shared<const ChunkPicture>(grassAt(chunks.frame(chunks.neighbours(name).front()).origin()));
	const auto		   newOne = std::make_shared<const ChunkPicture>(*one);
	const auto		   newOther = std::make_shared<const ChunkPicture>(*other);
	const auto		   newestOne = std::make_shared<const ChunkPicture>(*one);
	using Drawn = std::vector<bool>;
	EXPECT_EQ(drawing.show({one, other}), (Drawn{true, false}));
	EXPECT_EQ(drawing.show({one, other}), (Drawn{true, true}));
	EXPECT_EQ(drawing.show({newOne, newOther}), (Drawn{false, false}));
	EXPECT_EQ(drawing.onCard(), 3U);
	EXPECT_EQ(drawing.show({newestOne, newOther}), (Drawn{false, false})); // another came before the first was shown
	EXPECT_EQ(drawing.onCard(), 3U);
	EXPECT_EQ(drawing.show({newestOne, newOther}), (Drawn{true, true}));
	EXPECT_EQ(drawing.onCard(), 2U);
	drawing.show({one, newOther});
	EXPECT_EQ(drawing.show({newOther}), Drawn{true});
	EXPECT_EQ(drawing.onCard(), 1U);
}
