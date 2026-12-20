// The tile pass's noise lattices (TileNoiseLattices.h, world-coordinates.md sections 7 and 8).
// Water's fractal noise is stepped from each chunk's octave origins: a C++ mirror of
// water.glsl's waterFbm, held to the GLSL by a hidden-window render, matches the field worked
// in doubles from the sheet's zero on the landing-laid sheet at any distance, agrees across a
// chunk border, and closes round a small wrapping sheet at its seam meridian. The hex cells'
// and groundcover cells' columns wrap the same way. The land warp's origins are held to the
// C++ field by SurfaceFieldGolden.test.cpp; here they start each chunk on the grid's lattices, a 26 m
// cell that doesn't divide a wrapping sheet included.

#include "world/rendering/TileNoiseLattices.h"

#include "world/rendering/GlTest.test.h"

#include <cedar/backend/gl/ShaderPreprocessor.h>

#include <GL/glew.h>
#include <glm/gtc/type_ptr.hpp>
#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

using namespace worldview;
using world::ChunkCoordinate;
using world::WorldGrid;

namespace {

	constexpr double kSeconds = 1234.5;
	constexpr float	 kTolerance = 2e-3F;

	WaterNoiseLook defaultLook() {
		WaterNoiseLook look;
		look.wavelengthM = {1.6F, 6.0F, 2.0F, 7.0F, 1.0F / 0.9F, 1.2F};
		look.driftCellsPerSecond[static_cast<size_t>(WaterNoise::Shimmer)] = {0.25F, 0.15F};
		look.driftCellsPerSecond[static_cast<size_t>(WaterNoise::Foam)] = {0.3F, 0.3F};
		return look;
	}

	float waterHash(int32_t x, int32_t y, uint32_t seed) {
		const uint32_t qx = static_cast<uint32_t>(x) * 1597334673U;
		const uint32_t qy = static_cast<uint32_t>(y) * 3812015801U;
		uint32_t	   n = (qx ^ qy ^ seed) * 1597334673U;
		n ^= n >> 16U;
		n *= 2246822519U;
		n ^= n >> 13U;
		return static_cast<float>(n >> 8U) * (1.0F / 16777216.0F);
	}

	float valueNoise(int64_t cellX, int64_t cellY, float fx, float fy, uint32_t seed, const glm::ivec2& around) {
		auto corner = [&](int64_t x, int64_t y) {
			if (around.x != 0 && x >= around.x) {
				x -= around.x;
				y -= around.y;
			} else if (around.x != 0 && x < 0) {
				x += around.x;
				y += around.y;
			}
			return waterHash(static_cast<int32_t>(x), static_cast<int32_t>(y), seed);
		};
		const float ux = fx * fx * (3.0F - 2.0F * fx);
		const float uy = fy * fy * (3.0F - 2.0F * fy);
		const float a = corner(cellX, cellY);
		const float b = corner(cellX + 1, cellY);
		const float e = corner(cellX, cellY + 1);
		const float g = corner(cellX + 1, cellY + 1);
		const float bottom = a + (b - a) * ux;
		const float top = e + (g - e) * ux;
		return (bottom + (top - bottom) * uy) * 2.0F - 1.0F;
	}

	/// water.glsl's waterFbm, expression for expression.
	float mirrorFbm(const WaterNoiseOrigins& origins, WaterNoise noise, glm::vec2 local, uint32_t seed) {
		const auto index = static_cast<size_t>(noise);
		const int  first = kWaterNoiseFirstOctave[index];
		glm::vec2  p = local * origins.cellsPerMeter[index];
		float	   sum = 0.0F;
		float	   amp = 0.5F;
		float	   norm = 0.0F;
		for (int i = 0; i < kWaterNoiseOctaves[index]; ++i) {
			const glm::ivec4 cell = origins.cell[static_cast<size_t>(first + i)];
			const glm::vec2	 q = origins.fraction[static_cast<size_t>(first + i)] + p;
			const glm::vec2	 whole = glm::floor(q);
			sum += amp * valueNoise(
							 cell.x + static_cast<int64_t>(whole.x),
							 cell.y + static_cast<int64_t>(whole.y),
							 q.x - whole.x,
							 q.y - whole.y,
							 seed + static_cast<uint32_t>(i) * 101U,
							 {cell.z, cell.w}
						 );
			norm += amp;
			p = glm::vec2(0.8F * p.x - 0.6F * p.y, 0.6F * p.x + 0.8F * p.y) * 2.0F;
			amp *= 0.5F;
		}
		return sum / norm;
	}

	/// The field as the old shader defined it, from the sheet's zero, in doubles: the
	/// value a float world coordinate only approximated, and less so with distance.
	float fieldInDoubles(const WorldGrid& grid, const WaterNoiseLook& look, WaterNoise noise, ChunkCoordinate chunk, glm::dvec2 local, uint32_t seed) {
		const auto			 index = static_cast<size_t>(noise);
		const world::Lattice lattice = grid.lattice(look.wavelengthM[index], kWaterNoiseClosing);
		glm::dvec2			 p{
			  (static_cast<double>(chunk.column()) * 512.0 + local.x) / lattice.cellMetersEast() + look.driftCellsPerSecond[index].x * kSeconds,
			  (static_cast<double>(chunk.row()) * 512.0 + local.y) / lattice.cellMetersNorth() + look.driftCellsPerSecond[index].y * kSeconds,
		  };
		double sum = 0.0;
		double amp = 0.5;
		double norm = 0.0;
		for (int i = 0; i < kWaterNoiseOctaves[index]; ++i) {
			const glm::dvec2 whole = glm::floor(p);
			sum += amp * valueNoise(
							 static_cast<int64_t>(whole.x),
							 static_cast<int64_t>(whole.y),
							 static_cast<float>(p.x - whole.x),
							 static_cast<float>(p.y - whole.y),
							 seed + static_cast<uint32_t>(i) * 101U,
							 {0, 0}
						 );
			norm += amp;
			p = glm::dvec2(0.8 * p.x - 0.6 * p.y, 0.6 * p.x + 0.8 * p.y) * 2.0;
			amp *= 0.5;
		}
		return static_cast<float>(sum / norm);
	}

	constexpr std::array kNoises = {WaterNoise::Wobble, WaterNoise::Along, WaterNoise::Streak, WaterNoise::Patch, WaterNoise::Shimmer, WaterNoise::Foam};

} // namespace

TEST(TileNoiseLatticesTest, WaterMatchesTheFieldInDoublesAtAnyDistance) {
	const WorldGrid		 grid = WorldGrid::landingLaid();
	const WaterNoiseLook look = defaultLook();
	// The landing's chunk, a negative one, and one 10,000 km out, where a float world
	// coordinate holds no fraction of a cell.
	for (const ChunkCoordinate chunk : {ChunkCoordinate{world::Sheet::Main, 0, 0}, ChunkCoordinate{world::Sheet::Main, -137, -3}, ChunkCoordinate{world::Sheet::Main, 19531, 15000}}) {
		const WaterNoiseOrigins origins = waterNoiseOrigins(grid, chunk, look, kSeconds);
		for (const WaterNoise noise : kNoises) {
			for (float y = 0.0F; y < 512.0F; y += 37.3F) {
				for (float x = 0.0F; x < 512.0F; x += 41.7F) {
					const float stepped = mirrorFbm(origins, noise, {x, y}, 11U);
					const float exact = fieldInDoubles(grid, look, noise, chunk, {x, y}, 11U);
					ASSERT_NEAR(stepped, exact, kTolerance) << "noise " << static_cast<int>(noise) << " chunk " << chunk.column() << "," << chunk.row() << " at " << x << "," << y;
				}
			}
		}
	}
}

TEST(TileNoiseLatticesTest, WaterAgreesAcrossAChunkBorder) {
	const WorldGrid			grid = WorldGrid::landingLaid();
	const WaterNoiseLook	look = defaultLook();
	const ChunkCoordinate	west{world::Sheet::Main, 4812, -77};
	const ChunkCoordinate	east{world::Sheet::Main, 4813, -77};
	const WaterNoiseOrigins westOrigins = waterNoiseOrigins(grid, west, look, kSeconds);
	const WaterNoiseOrigins eastOrigins = waterNoiseOrigins(grid, east, look, kSeconds);
	for (const WaterNoise noise : kNoises) {
		for (float y = 0.0F; y < 512.0F; y += 3.1F) {
			ASSERT_NEAR(mirrorFbm(westOrigins, noise, {512.0F, y}, 7U), mirrorFbm(eastOrigins, noise, {0.0F, y}, 7U), kTolerance)
				<< "noise " << static_cast<int>(noise) << " at y " << y;
		}
	}
}

TEST(TileNoiseLatticesTest, WaterClosesRoundAWrappingSheet) {
	const WorldGrid		 grid = WorldGrid::wrappingSheet(256, 8);
	const WaterNoiseLook look = defaultLook();
	for (const WaterNoise noise : kNoises) {
		const world::Lattice lattice = grid.lattice(look.wavelengthM[static_cast<size_t>(noise)], kWaterNoiseClosing);
		EXPECT_EQ(lattice.cellsAround() % kWaterNoiseClosing, 0);
	}
	// The last column's east edge is column 0's west edge: the seam meridian.
	for (const int32_t row : {-3, 0, 5}) {
		const WaterNoiseOrigins last = waterNoiseOrigins(grid, {world::Sheet::Main, 255, row}, look, kSeconds);
		const WaterNoiseOrigins first = waterNoiseOrigins(grid, {world::Sheet::Main, 0, row}, look, kSeconds);
		for (const WaterNoise noise : kNoises) {
			for (float y = 0.0F; y < 512.0F; y += 2.3F) {
				ASSERT_NEAR(mirrorFbm(last, noise, {512.0F, y}, 5U), mirrorFbm(first, noise, {0.0F, y}, 5U), kTolerance)
					<< "noise " << static_cast<int>(noise) << " row " << row << " at y " << y;
			}
		}
	}
}

TEST(TileNoiseLatticesTest, HexCellsWrapTheirColumns) {
	// land.glsl's groundHexId.
	auto hexId = [](const GroundHexOrigin& origin, glm::ivec2 v) {
		glm::ivec2 id = v + origin.cell;
		if (origin.columnsAround > 0) {
			const int unskewed = 2 * id.x + id.y;
			id.x += unskewed >= 2 * origin.columnsAround ? -origin.columnsAround : (unskewed < 0 ? origin.columnsAround : 0);
		}
		return id;
	};
	const GroundHexOrigin landing = groundHexOrigin(WorldGrid::landingLaid(), {world::Sheet::Main, -5, 3});
	EXPECT_EQ(landing.cell, glm::ivec2(kGroundHexColumns * -5 - kGroundHexRows / 2 * 3, kGroundHexRows * 3));
	EXPECT_EQ(landing.columnsAround, 0);

	const WorldGrid		  grid = WorldGrid::wrappingSheet(256, 8);
	const GroundHexOrigin last = groundHexOrigin(grid, {world::Sheet::Main, 255, 2});
	const GroundHexOrigin first = groundHexOrigin(grid, {world::Sheet::Main, 0, 2});
	EXPECT_EQ(groundHexOrigin(grid, {world::Sheet::Main, 256, 2}).cell, first.cell);
	for (const glm::ivec2 v : {glm::ivec2(0, 0), glm::ivec2(-1, 3), glm::ivec2(5, 147), glm::ivec2(-70, 140)}) {
		// The same place, a hex column a chunk east of the last column's vertex.
		EXPECT_EQ(hexId(last, v + glm::ivec2(kGroundHexColumns, 0)), hexId(first, v)) << v.x << "," << v.y;
	}
}

TEST(TileNoiseLatticesTest, LandWarpOriginsStartEachChunkOnTheGridsLattices) {
	const LandWarpOrigin landing = landWarpOrigin(WorldGrid::landingLaid(), {world::Sheet::Main, -137, 5}, 4, 26);
	EXPECT_EQ(landing.cell, glm::ivec4(-137 * 128, 5 * 128, -2698, 98)); // floor(-70144 / 26), floor(2560 / 26)
	EXPECT_EQ(landing.remainder, glm::vec4(0.0F, 0.0F, static_cast<float>(-70144 + 2698 * 26), static_cast<float>(2560 - 98 * 26)));
	EXPECT_EQ(landing.cellsAround, glm::ivec2(0, 0));
	const LandWarpCells landingCells = landWarpCells(WorldGrid::landingLaid(), 4, 26);
	EXPECT_EQ(landingCells.meters, glm::vec4(4.0F, 4.0F, 26.0F, 26.0F));
	EXPECT_EQ(landingCells.excess, glm::vec4(0.0F));
	EXPECT_EQ(landingCells.inverse, glm::vec4(1.0F / 4.0F, 1.0F / 4.0F, 1.0F / 26.0F, 1.0F / 26.0F));

	const WorldGrid		 grid = WorldGrid::wrappingSheet(256, 8);
	const LandWarpOrigin wrapped = landWarpOrigin(grid, {world::Sheet::Main, 256 + 3, 1}, 4, 32);
	EXPECT_EQ(wrapped.cell, glm::ivec4(3 * 128, 128, 3 * 16, 16));
	EXPECT_EQ(wrapped.cellsAround, glm::ivec2(256 * 128, 256 * 16));

	// 26 m doesn't divide the 131,072 m sheet: 5,041 cells close round it, each a hair over 26 m east to west and
	// 26 m north to south. Every chunk's corner is its cell's corner plus the remainder, and the column past the last
	// is the first.
	const LandWarpCells cells = landWarpCells(grid, 4, 26);
	EXPECT_EQ(cells.meters, glm::vec4(4.0F, 4.0F, static_cast<float>(131072.0 / 5041.0), 26.0F));
	EXPECT_EQ(cells.inverse.z, 1.0F / static_cast<float>(131072.0 / 5041.0));
	EXPECT_EQ(cells.whole, glm::ivec4(4, 4, 26, 26));
	EXPECT_EQ(cells.excess, glm::vec4(0.0F, 0.0F, static_cast<float>(131072.0 / 5041.0 - 26.0), 0.0F));
	for (const std::int32_t column : {0, 1, 100, 254, 255}) {
		const LandWarpOrigin origin = landWarpOrigin(grid, {world::Sheet::Main, column, -3}, 4, 26);
		EXPECT_EQ(origin.cellsAround, glm::ivec2(256 * 128, 5041));
		EXPECT_EQ(origin.cell.x, column * 128);
		EXPECT_GE(origin.remainder.z, 0.0F);
		EXPECT_LT(origin.remainder.z, cells.meters.z);
		EXPECT_NEAR(origin.cell.z * (131072.0 / 5041.0) + origin.remainder.z, column * 512.0, 1e-3) << column;
		EXPECT_EQ(origin.cell.w, -60); // floor(-1536 / 26)
		EXPECT_EQ(origin.remainder.w, static_cast<float>(-1536 + 60 * 26));
		EXPECT_EQ(landWarpOrigin(grid, {world::Sheet::Main, column + 256, -3}, 4, 26).cell, origin.cell);
	}
}

// hash_noise.glsl's splitNoisePoint east to west, mirrored in floats, against the cell and remainder worked in
// integers from the sheet, at every whole meter a chunk's tiles read, for 256 chunks spread round each of three
// sheets: 256 chunks round, whose count of 26 m cells rounds down (a cell a hair over 26 m); 768 round, whose count
// rounds up (a hair under, its excess over whole meters negative); and Earth's 55,296, which rounds up too. The
// noise's input is off by about a micrometer at most, the same at each tile of a chunk, so the warp has no step at
// tile lines or chunk borders that a float of it would show.
TEST(TileNoiseLatticesTest, LandWarpStepsHoldTheLatticeToAMicrometer) {
	float worst = 0.0F;
	struct TestSheet {
		std::int32_t columns;
		bool		 cellOverWholeMeters;
	};
	for (const TestSheet sheet : {TestSheet{256, true}, TestSheet{768, false}, TestSheet{55296, false}}) {
		const std::int32_t columns = sheet.columns;
		const WorldGrid		 grid = WorldGrid::wrappingSheet(columns, 8);
		const world::Lattice lattice = grid.lattice(26.0);
		const LandWarpCells	 cells = landWarpCells(grid, 4, 26);
		ASSERT_EQ(cells.excess.z > 0.0F, sheet.cellOverWholeMeters) << columns << " columns: excess " << cells.excess.z;
		ASSERT_NE(cells.excess.z, 0.0F);
		const double		 cellMeters = lattice.cellMetersEast();
		const std::int64_t	 around = lattice.cellsAround();
		for (std::int32_t column = 0; column < columns; column += columns / 256) {
			const LandWarpOrigin origin = landWarpOrigin(grid, {world::Sheet::Main, column, 0}, 4, 26);
			for (std::int32_t whole = -4; whole <= 516; ++whole) {
				const float		   k = std::floor((origin.remainder.z + static_cast<float>(whole)) * cells.inverse.z);
				const auto		   cell = static_cast<std::int32_t>(k);
				float			   base = origin.remainder.z + static_cast<float>(whole - cell * cells.whole.z) - k * cells.excess.z;
				const float		   step = (base >= cells.meters.z ? 1.0F : 0.0F) - (base < 0.0F ? 1.0F : 0.0F);
				base -= step * cells.meters.z;
				const std::int64_t q = origin.cell.z + cell + static_cast<std::int32_t>(step);

				const world::LatticeAxis exact = lattice.column((static_cast<std::int64_t>(column) * 512 + whole) * 1'000'000'000);
				std::int64_t			 apart = (q - exact.cell) % around;
				apart = apart > around / 2 ? apart - around : (apart < -around / 2 ? apart + around : apart);
				ASSERT_LE(std::abs(apart), 1) << columns << " columns, chunk " << column << ", " << whole << " m";
				const double error = static_cast<double>(apart) * cellMeters + static_cast<double>(base) - exact.remainderMeters;
				worst = std::max(worst, static_cast<float>(std::abs(error)));
			}
		}
	}
	std::printf("[land warp] worst noise input error %.3g m\n", static_cast<double>(worst));
	EXPECT_LT(worst, 4e-6F);
}

TEST(TileNoiseLatticesTest, GroundcoverCellsWrapTheirColumns) {
	const GroundcoverCell landing = groundcoverVariantCell(WorldGrid::landingLaid(), {world::Sheet::Main, 3, -2}, {12.3F, 400.1F});
	EXPECT_EQ(landing.column, static_cast<int64_t>(std::floor((3.0 * 512.0 + 12.3) * 4.0)));
	EXPECT_EQ(landing.row, static_cast<int64_t>(std::floor((-2.0 * 512.0 + 400.1) * 4.0)));

	const WorldGrid grid = WorldGrid::wrappingSheet(256, 8);
	EXPECT_EQ(groundcoverVariantCell(grid, {world::Sheet::Main, 255, 0}, {512.1F, 5.0F}).column, groundcoverVariantCell(grid, {world::Sheet::Main, 0, 0}, {0.1F, 5.0F}).column);
}

// water.glsl's waterFbm on the GPU against the mirror above.
namespace {

	struct GlWindow {
		GLFWwindow* window = nullptr;
		bool		ok = false;
		std::string failure;

		GlWindow() {
			failure = worldsim::test::startGlfw();
			if (!failure.empty()) {
				return;
			}
			window = worldsim::test::createHiddenWindow(64, "tile-noise-lattices", failure);
			if (window == nullptr) {
				return;
			}
			glfwMakeContextCurrent(window);
			glewExperimental = GL_TRUE;
			if (glewInit() != GLEW_OK) {
				failure = "glewInit failed";
				glfwDestroyWindow(window);
				window = nullptr;
				return;
			}
			ok = true;
		}

		~GlWindow() {
			if (window != nullptr) {
				glfwDestroyWindow(window);
			}
		}

		GlWindow(const GlWindow&) = delete;
		GlWindow& operator=(const GlWindow&) = delete;
	};

	constexpr int	kPixels = 64;
	constexpr float kStepM = 8.0F;

	constexpr const char* kVertexSource = R"(#version 410 core
void main() {
	vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
	gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

	constexpr const char* kFragmentMain = R"(
uniform float u_step;
uniform int	  u_noise;
uniform int	  u_octaves;
uniform uint  u_seed;
layout(location = 0) out vec4 outSample;
void main() {
	outSample = vec4(waterFbm(u_noise, gl_FragCoord.xy * u_step, u_octaves, u_seed), 0.0, 0.0, 1.0);
}
)";

	GLuint compile(GLenum type, const std::string& source, std::string& error) {
		const GLuint shader = glCreateShader(type);
		const char*	 text = source.c_str();
		glShaderSource(shader, 1, &text, nullptr);
		glCompileShader(shader);
		GLint ok = 0;
		glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
		if (ok == 0) {
			GLint length = 0;
			glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
			std::string log(static_cast<size_t>(std::max(length, 1)), '\0');
			glGetShaderInfoLog(shader, length, nullptr, log.data());
			glDeleteShader(shader);
			error = log;
			return 0;
		}
		return shader;
	}

} // namespace

TEST(TileNoiseLatticesTest, GlslWaterNoiseMatchesTheMirror) {
	GlWindow gl;
	SKIP_OR_FAIL_WITHOUT_GL(gl);

	const auto includes = test_support::repoRoot() / "libs" / "world-view" / "world" / "rendering" / "shaders" / "includes";
	const std::optional<std::string> land = cedar::ShaderPreprocessor::process(includes / "land.glsl");
	const std::optional<std::string> water = cedar::ShaderPreprocessor::process(includes / "water.glsl");
	ASSERT_TRUE(land.has_value() && water.has_value());
	std::string	 error;
	const GLuint vs = compile(GL_VERTEX_SHADER, kVertexSource, error);
	const GLuint fs = compile(GL_FRAGMENT_SHADER, std::string("#version 410 core\n") + *land + *water + kFragmentMain, error);
	ASSERT_NE(fs, 0U) << error;
	const GLuint program = glCreateProgram();
	glAttachShader(program, vs);
	glAttachShader(program, fs);
	glLinkProgram(program);
	glDeleteShader(vs);
	glDeleteShader(fs);
	GLint linked = 0;
	glGetProgramiv(program, GL_LINK_STATUS, &linked);
	ASSERT_NE(linked, 0);
	glUseProgram(program);
	auto at = [program](const char* name) { return glGetUniformLocation(program, name); };

	GLuint target = 0;
	glGenTextures(1, &target);
	glBindTexture(GL_TEXTURE_2D, target);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, kPixels, kPixels, 0, GL_RGBA, GL_FLOAT, nullptr);
	GLuint framebuffer = 0;
	glGenFramebuffers(1, &framebuffer);
	glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target, 0);
	ASSERT_EQ(glCheckFramebufferStatus(GL_FRAMEBUFFER), static_cast<GLenum>(GL_FRAMEBUFFER_COMPLETE));
	GLuint vao = 0;
	glGenVertexArrays(1, &vao);
	glBindVertexArray(vao);
	glViewport(0, 0, kPixels, kPixels);
	glUniform1f(at("u_step"), kStepM);

	const WaterNoiseLook look = defaultLook();
	struct Case {
		WorldGrid		grid;
		ChunkCoordinate chunk;
	};
	const std::array cases = {
		Case{WorldGrid::landingLaid(), {world::Sheet::Main, 19531, -15000}},
		Case{WorldGrid::wrappingSheet(256, 8), {world::Sheet::Main, 255, 3}},
	};
	std::vector<float> pixels(static_cast<size_t>(kPixels) * kPixels * 4);
	for (const Case& c : cases) {
		const WaterNoiseOrigins origins = waterNoiseOrigins(c.grid, c.chunk, look, kSeconds);
		glUniform4iv(at("u_waterNoiseCell"), static_cast<GLsizei>(kWaterNoiseOctaveCount), glm::value_ptr(origins.cell[0]));
		glUniform2fv(at("u_waterNoiseFraction"), static_cast<GLsizei>(kWaterNoiseOctaveCount), glm::value_ptr(origins.fraction[0]));
		glUniform2fv(at("u_waterNoiseCellsPerMeter"), static_cast<GLsizei>(kWaterNoiseCount), glm::value_ptr(origins.cellsPerMeter[0]));
		for (const WaterNoise noise : kNoises) {
			const auto index = static_cast<size_t>(noise);
			glUniform1i(at("u_noise"), static_cast<GLint>(index));
			glUniform1i(at("u_octaves"), kWaterNoiseOctaves[index]);
			glUniform1ui(at("u_seed"), 41U);
			glClear(GL_COLOR_BUFFER_BIT);
			glDrawArrays(GL_TRIANGLES, 0, 3);
			glReadPixels(0, 0, kPixels, kPixels, GL_RGBA, GL_FLOAT, pixels.data());
			for (int j = 0; j < kPixels; ++j) {
				for (int i = 0; i < kPixels; ++i) {
					const glm::vec2 local{(static_cast<float>(i) + 0.5F) * kStepM, (static_cast<float>(j) + 0.5F) * kStepM};
					ASSERT_NEAR(pixels[(static_cast<size_t>(j) * kPixels + static_cast<size_t>(i)) * 4], mirrorFbm(origins, noise, local, 41U), kTolerance)
						<< "noise " << index << " chunk " << c.chunk.column() << "," << c.chunk.row() << " pixel " << i << "," << j;
				}
			}
		}
	}

	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glDeleteFramebuffers(1, &framebuffer);
	glDeleteVertexArrays(1, &vao);
	glDeleteTextures(1, &target);
	glDeleteProgram(program);
}
