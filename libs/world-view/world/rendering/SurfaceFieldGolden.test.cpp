// The land field in GLSL (shaders/includes/land.glsl) against its C++ evaluation
// (SurfaceField.cpp), terrain-polygons-architecture.md D16 step 6. The real include
// is compiled into a thin test shader whose main writes evaluateLand() for each
// pixel's world point (surface id, field, warp); the same points go through
// evaluateSurfaceField over the same render tiles, and the two must agree: the warp
// and the field within kTolerance, the surface exactly wherever no field is within
// kIdMargin of flipping it. Two chunks sit 70 km out on either side of the origin,
// where a float world coordinate would already have lost the warp's finest octave,
// and a third's far corner reads across zero, so the noise's floor division and
// hashing run on negative tiles as well as positive. Two more sit either side of the
// seam meridian of a small wrapping sheet, whose 26 m low warp lattice closes round
// it on cells a hair over 26 m: the shader steps that fractional cell in floats from
// the chunk's origin, the C++ finds it in integers, and the two reads cross the seam
// on the lattice. A second test holds the band's distance to the painted boundary,
// and a third the far-zoom LOD (D16 step 7) under the pixel it is drawn at.
//
// Needs a GL 4.1 context; skips on a headless box, like the other GL tests.

#include "world/chunk/SurfaceField.h"
#include "world/coordinates/WorldPointTestSupport.h"
#include "world/rendering/GlTest.test.h"
#include "world/rendering/TileNoiseLattices.h"

#include <cedar/backend/gl/ShaderPreprocessor.h>
#include <core/IntegerDivision.h>
#include <random/HashNoise.h>

#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

using namespace world;

namespace {

	constexpr uint64_t		  kSeed = 0x5EEDF00DULL;
	const ChunkCoordinate kChunk{Sheet::Main, 136, 2};			// tile origin (69632, 1024)
	const ChunkCoordinate kNegativeChunk{Sheet::Main, -137, -3}; // tile origin (-70144, -1536)
	const ChunkCoordinate kChunkBelowZero{Sheet::Main, -1, -1};	// tile origin (-512, -512)
	// On the seam sheet: its last column, and its first.
	const ChunkCoordinate kLastColumn{Sheet::Main, 255, 2};
	const ChunkCoordinate kFirstColumn{Sheet::Main, 0, 2};

	/// 256 chunks round, 131,072 m: 5,041 low warp cells of 26.0016 m close round it.
	WorldGrid seamSheet() {
		return WorldGrid::wrappingSheet(256, 8);
	}
	constexpr int			  kPixels = 256;  // per side of each rendered region
	constexpr float			  kStepM  = 0.125F;

	/// Largest warp or field difference accepted between GLSL and C++ (fused
	/// multiply-adds on the GPU are the only expected source of any).
	constexpr float kTolerance = 1e-4F;
	/// Surfaces must agree wherever every field is at least this far from flipping one
	/// (ten times the largest field difference seen on a desktop GPU, ~1.4e-6).
	constexpr float kIdMargin = 1e-5F;

	// A world with every land surface, open water (for beds), blocks, lone tiles,
	// and 1-wide straight and diagonal paths, broken by plain 24 m squares where
	// tiles are interior.
	uint8_t syntheticSurface(int64_t tx, int64_t ty) {
		static constexpr std::array kLand = {
			Surface::Grass, Surface::Dirt, Surface::Sand, Surface::Rock, Surface::Snow,
			Surface::Mud, Surface::GrassTall, Surface::GrassShort, Surface::GrassMeadow,
		};
		const auto hash = [](int64_t x, int64_t y, uint32_t salt) {
			return foundation::hash3(static_cast<int32_t>(x), static_cast<int32_t>(y), 0, salt);
		};
		const uint32_t plain = hash(geometry::floorDiv(tx, 24), geometry::floorDiv(ty, 24), 5U);
		if (plain % 4U == 0U) {
			return static_cast<uint8_t>(kLand[(plain / 4U) % kLand.size()]);
		}
		if ((tx + ty) % 23 == 0) {
			return static_cast<uint8_t>(Surface::Dirt);
		}
		if (geometry::floorDiv(ty, 17) * 17 + 5 == ty) {
			return static_cast<uint8_t>(Surface::Sand);
		}
		if (hash(tx, ty, 7U) % 31U == 0U) {
			return static_cast<uint8_t>(kLand[hash(tx, ty, 8U) % kLand.size()]);
		}
		const uint32_t block = hash(geometry::floorDiv(tx, 6), geometry::floorDiv(ty, 5), 99U);
		if (block % 13U == 0U) {
			return static_cast<uint8_t>(Surface::Water);
		}
		return static_cast<uint8_t>(kLand[block % kLand.size()]);
	}

	/// A chunk's render tiles, built the way Chunk::computeRenderData builds them.
	std::vector<TileRenderData> syntheticRenderTiles(ChunkCoordinate chunk) {
		constexpr int32_t kPaintMargin	 = kRenderApronTiles + kInteriorReachTiles;
		constexpr int32_t kSurfaceMargin = kRenderSurfaceReachTiles;
		constexpr int32_t kPaintSide	 = kChunkSize + 2 * kPaintMargin;
		constexpr int32_t kSurfaceSide	 = kChunkSize + 2 * kSurfaceMargin;
		const int64_t	  originX		 = static_cast<int64_t>(chunk.column()) * kChunkSize - kSurfaceMargin;
		const int64_t	  originY		 = static_cast<int64_t>(chunk.row()) * kChunkSize - kSurfaceMargin;
		std::vector<uint8_t> surfaces(static_cast<size_t>(kSurfaceSide) * kSurfaceSide);
		for (int32_t y = 0; y < kSurfaceSide; ++y) {
			for (int32_t x = 0; x < kSurfaceSide; ++x) {
				surfaces[static_cast<size_t>(y) * kSurfaceSide + static_cast<size_t>(x)] = syntheticSurface(originX + x, originY + y);
			}
		}
		return buildRenderTiles(paintSurfaces(surfaces, kPaintSide, kPaintSide), kRenderTilesSide, kRenderTilesSide);
	}

	std::filesystem::path landInclude() {
		return test_support::repoRoot() / "libs" / "world-view" / "world" / "rendering" / "shaders" / "includes" / "land.glsl";
	}

	constexpr const char* kVertexSource = R"(#version 410 core
void main() {
	vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
	gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

	constexpr const char* kFragmentMain = R"(
uniform vec2  u_regionOrigin; // chunk-local meters at the region's pixel (0, 0) corner
uniform float u_step;		  // meters per pixel
uniform int	  u_fineOctaves;  // fine warp octaves summed
layout(location = 0) out vec4 outSample;
void main() {
	vec2	 local = u_regionOrigin + gl_FragCoord.xy * u_step;
	ivec2	 tile  = ivec2(floor(local));
	LandEval e	   = evaluateLand(tile, local - vec2(tile), u_fineOctaves);
	outSample	   = vec4(float(e.painted), e.field, e.warp);
}
)";

	/// The edge look's view of the same points: surface id, the surface across the
	/// nearest boundary, and the meters to it.
	constexpr const char* kBandMain = R"(
uniform vec2  u_regionOrigin;
uniform float u_step;
uniform int	  u_fineOctaves;
layout(location = 0) out vec4 outSample;
void main() {
	vec2	 local = u_regionOrigin + gl_FragCoord.xy * u_step;
	ivec2	 tile  = ivec2(floor(local));
	LandEval e	   = evaluateLand(tile, local - vec2(tile), u_fineOctaves);
	outSample	   = vec4(float(e.painted), float(e.across), e.distance, 0.0);
}
)";

	GLuint compile(GLenum type, const std::string& source, std::string& log) {
		const GLuint shader = glCreateShader(type);
		const char*	 text	= source.c_str();
		glShaderSource(shader, 1, &text, nullptr);
		glCompileShader(shader);
		GLint ok = 0;
		glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
		if (ok == 0) {
			GLint length = 0;
			glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
			log.resize(static_cast<size_t>(std::max(length, 1)));
			glGetShaderInfoLog(shader, length, nullptr, log.data());
			glDeleteShader(shader);
			return 0;
		}
		return shader;
	}

	// A hidden GL 4.1 core context for the test's lifetime; `ok` is false on a
	// headless box.
	struct GlContext {
		GLFWwindow* window = nullptr;
		bool		ok	   = false;
		std::string failure;

		GlContext() {
			failure = worldsim::test::startGlfw();
			if (!failure.empty()) {
				return;
			}
			window = worldsim::test::createHiddenWindow(64, "surface-field-golden", failure);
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

		~GlContext() {
			if (window != nullptr) {
				glfwDestroyWindow(window);
			}
		}

		GlContext(const GlContext&)			   = delete;
		GlContext& operator=(const GlContext&) = delete;
	};

	struct Region {
		ChunkCoordinate chunk;
		float			originX; // chunk-local meters
		float			originY;
		const char*		name;
		bool			onSeamSheet = false;
	};

	WorldGrid gridOf(const Region& region) {
		return region.onSeamSheet ? seamSheet() : test::earthSheet();
	}

	// The middle of the chunk, and two corners, where the field reads the apron; the
	// middle of its mirror across the origin; and the far corner of the chunk below
	// zero, whose warp and block read tiles on both sides of it; and the two corners at
	// the seam sheet's seam, each reading the lattice across it.
	const std::array<Region, 7> kRegions = {{
		{kChunk, 200.0F, 312.0F, "middle"},
		{kChunk, 0.0F, 0.0F, "origin corner"},
		{kChunk, 480.0F, 480.0F, "far corner"},
		{kNegativeChunk, 200.0F, 312.0F, "negative middle"},
		{kChunkBelowZero, 480.0F, 480.0F, "corner at zero"},
		{kLastColumn, 480.0F, 200.0F, "west of the seam", true},
		{kFirstColumn, 0.0F, 200.0F, "east of the seam", true},
	}};

	/// The test shader (`main`, kFragmentMain or kBandMain) over each region's synthetic
	/// chunk's render tiles, uploaded as the game uploads them, with the field's uniforms
	/// set as ChunkRenderer::applyLandUniforms sets them. Needs a current context;
	/// `error` is empty once it is ready.
	class LandProgram {
	  public:
		explicit LandProgram(const char* main = kFragmentMain)
			: params(defaultSurfaceFieldParams(kSeed)) {
			const std::optional<std::string> land = cedar::ShaderPreprocessor::process(landInclude());
			if (!land) {
				error = "cannot read " + landInclude().string();
				return;
			}
			const GLuint vs = compile(GL_VERTEX_SHADER, kVertexSource, error);
			const GLuint fs = vs == 0 ? 0 : compile(GL_FRAGMENT_SHADER, std::string("#version 410 core\n") + *land + main, error);
			if (fs == 0) {
				glDeleteShader(vs);
				return;
			}
			program = glCreateProgram();
			glAttachShader(program, vs);
			glAttachShader(program, fs);
			glLinkProgram(program);
			glDeleteShader(vs);
			glDeleteShader(fs);
			GLint linked = 0;
			glGetProgramiv(program, GL_LINK_STATUS, &linked);
			if (linked == 0) {
				error = "link failed";
				return;
			}

			glActiveTexture(GL_TEXTURE0);
			for (const Region& region : kRegions) {
				if (find(region.chunk) != nullptr) {
					continue;
				}
				ChunkTiles& chunk = chunks.emplace_back(ChunkTiles{.coord = region.chunk, .tiles = syntheticRenderTiles(region.chunk)});
				glGenTextures(1, &chunk.texture);
				glBindTexture(GL_TEXTURE_2D, chunk.texture);
				glTexImage2D(GL_TEXTURE_2D, 0, GL_RG8UI, kRenderTilesSide, kRenderTilesSide, 0, GL_RG_INTEGER, GL_UNSIGNED_BYTE, chunk.tiles.data());
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
			}

			glUseProgram(program);
			glUniform1i(at("u_tileData"), 0);
			glUniform1fv(at("u_landWarpFine"), static_cast<GLsizei>(kSurfaceCount), params.warpFineM.data());
			glUniform1fv(at("u_landWarpLow"), static_cast<GLsizei>(kSurfaceCount), params.warpLowM.data());
			glUniform1f(at("u_landWarpFineGain"), params.warpFineGain);
			glUniform2ui(at("u_landWarpSeeds"), params.seeds.fine, params.seeds.low);
			glUniform1f(at("u_landThinFloor"), params.thinFloor);
			glUniform1f(at("u_landThinCeil"), params.thinCeil);
			glUniform1f(at("u_step"), kStepM);

			glGenTextures(1, &target);
			glBindTexture(GL_TEXTURE_2D, target);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, kPixels, kPixels, 0, GL_RGBA, GL_FLOAT, nullptr);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
			glGenFramebuffers(1, &framebuffer);
			glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
			glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target, 0);
			if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
				error = "framebuffer incomplete";
				return;
			}
			glGenVertexArrays(1, &vao);
			glBindVertexArray(vao);
			glViewport(0, 0, kPixels, kPixels);
			glDisable(GL_BLEND);
			glActiveTexture(GL_TEXTURE0);
		}

		~LandProgram() {
			glBindFramebuffer(GL_FRAMEBUFFER, 0);
			glDeleteFramebuffers(1, &framebuffer);
			glDeleteVertexArrays(1, &vao);
			glDeleteTextures(1, &target);
			for (const ChunkTiles& chunk : chunks) {
				glDeleteTextures(1, &chunk.texture);
			}
			glDeleteProgram(program);
		}

		LandProgram(const LandProgram&)			   = delete;
		LandProgram& operator=(const LandProgram&) = delete;

		/// Each pixel's four outputs, fine warp summed over `fineOctaves`.
		[[nodiscard]] std::vector<float> render(const Region& region, int fineOctaves) const {
			glBindTexture(GL_TEXTURE_2D, find(region.chunk)->texture);
			const worldview::LandWarpOrigin warp =
				worldview::landWarpOrigin(gridOf(region), region.chunk, params.warpFineWavelengthM, params.warpLowWavelengthM);
			const worldview::LandWarpCells cells = worldview::landWarpCells(gridOf(region), params.warpFineWavelengthM, params.warpLowWavelengthM);
			glUniform4f(at("u_landWarpCellMeters"), cells.meters.x, cells.meters.y, cells.meters.z, cells.meters.w);
			glUniform4i(at("u_landWarpCellWhole"), cells.whole.x, cells.whole.y, cells.whole.z, cells.whole.w);
			glUniform4f(at("u_landWarpCellExcess"), cells.excess.x, cells.excess.y, cells.excess.z, cells.excess.w);
			glUniform4f(at("u_landWarpInverse"), cells.inverse.x, cells.inverse.y, cells.inverse.z, cells.inverse.w);
			glUniform4i(at("u_landWarpCell"), warp.cell.x, warp.cell.y, warp.cell.z, warp.cell.w);
			glUniform4f(at("u_landWarpRemainder"), warp.remainder.x, warp.remainder.y, warp.remainder.z, warp.remainder.w);
			glUniform2i(at("u_landWarpAround"), warp.cellsAround.x, warp.cellsAround.y);
			glUniform2f(at("u_regionOrigin"), region.originX, region.originY);
			glUniform1i(at("u_fineOctaves"), fineOctaves);
			glClear(GL_COLOR_BUFFER_BIT);
			glDrawArrays(GL_TRIANGLES, 0, 3);
			std::vector<float> pixels(static_cast<size_t>(kPixels) * kPixels * 4);
			glReadPixels(0, 0, kPixels, kPixels, GL_RGBA, GL_FLOAT, pixels.data());
			return pixels;
		}

		/// The C++ evaluation at pixel (i, j) of a region.
		[[nodiscard]] SurfaceFieldSample cpuAt(const Region& region, int i, int j) const {
			// gl_FragCoord is the pixel center, (i + 0.5, j + 0.5): exact in float at this step.
			const float	  localX = region.originX + (static_cast<float>(i) + 0.5F) * kStepM;
			const float	  localY = region.originY + (static_cast<float>(j) + 0.5F) * kStepM;
			const auto	  tileX	 = static_cast<int64_t>(std::floor(localX));
			const auto	  tileY	 = static_cast<int64_t>(std::floor(localY));
			const TilePoint p{
				tileOrigin(region.chunk.column()) + tileX, tileOrigin(region.chunk.row()) + tileY, localX - static_cast<float>(tileX), localY - static_cast<float>(tileY)
			};
			return evaluateSurfaceField(chunkRenderTiles(region.chunk, find(region.chunk)->tiles), p, params, landWarpLattices(gridOf(region), params));
		}

		[[nodiscard]] const SurfaceFieldParams& fieldParams() const { return params; }

		std::string error;

	  private:
		struct ChunkTiles {
			ChunkCoordinate				coord;
			std::vector<TileRenderData> tiles;
			GLuint						texture = 0;
		};

		static int64_t tileOrigin(int32_t chunk) { return static_cast<int64_t>(chunk) * kChunkSize; }
		GLint		   at(const char* name) const { return glGetUniformLocation(program, name); }
		[[nodiscard]] const ChunkTiles* find(ChunkCoordinate coord) const {
			const auto it = std::find_if(chunks.begin(), chunks.end(), [coord](const ChunkTiles& c) { return c.coord == coord; });
			return it == chunks.end() ? nullptr : &*it;
		}

		std::vector<ChunkTiles> chunks;
		SurfaceFieldParams		params;
		GLuint					program		= 0;
		GLuint					target		= 0;
		GLuint					framebuffer = 0;
		GLuint					vao			= 0;
	};

	/// The near-interior shortcut reports no warp. Where its test (the low warp
	/// against a bound) falls within rounding on one side only, one side reports the
	/// shortcut's zero and the other the full warp, and both read one surface: the
	/// field is exactly 1 either way, so the warp there isn't compared.
	bool shortcutSplit(const float* gpu, const SurfaceFieldSample& cpu) {
		const bool gpuShortcut = gpu[2] == 0.0F && gpu[3] == 0.0F;
		const bool cpuShortcut = cpu.warpXM == 0.0F && cpu.warpYM == 0.0F;
		return gpuShortcut != cpuShortcut && gpu[1] == 1.0F && cpu.field == 1.0F;
	}

} // namespace

TEST(SurfaceFieldGoldenTest, GlslMatchesCpp) {
	GlContext gl;
	SKIP_OR_FAIL_WITHOUT_GL(gl);
	const LandProgram land;
	ASSERT_TRUE(land.error.empty()) << land.error;

	for (const Region& region : kRegions) {
		// Every fine octave: the field placement evaluates.
		const std::vector<float> pixels = land.render(region, kWarpFineOctaves);
		ASSERT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));

		int	  boundaries	  = 0;
		int	  undecided		  = 0;
		int	  undecidedDiffer = 0;
		int	  surfaceDiff	  = 0;
		int	  interior		  = 0;
		int	  split			  = 0;
		float worstWarp		  = 0.0F;
		float worstField	  = 0.0F;
		for (int j = 0; j < kPixels; ++j) {
			for (int i = 0; i < kPixels; ++i) {
				const SurfaceFieldSample cpu = land.cpuAt(region, i, j);

				const float* gpu	  = &pixels[(static_cast<size_t>(j) * kPixels + static_cast<size_t>(i)) * 4];
				const auto	 gpuId	  = static_cast<int>(std::lround(gpu[0]));
				const float	 warpDiff = std::max(std::abs(gpu[2] - cpu.warpXM), std::abs(gpu[3] - cpu.warpYM));
				if (shortcutSplit(gpu, cpu)) {
					++split;
				} else {
					worstWarp = std::max(worstWarp, warpDiff);
					EXPECT_LE(warpDiff, kTolerance) << region.name << " pixel (" << i << ", " << j << ")";
				}
				interior += cpu.warpXM == 0.0F && cpu.warpYM == 0.0F && cpu.field == 1.0F ? 1 : 0;

				if (cpu.margin < kIdMargin) {
					++undecided;
					undecidedDiffer += gpuId != static_cast<int>(cpu.surface) ? 1 : 0;
					continue;
				}
				boundaries += cpu.margin < 0.25F ? 1 : 0;
				if (gpuId != static_cast<int>(cpu.surface)) {
					++surfaceDiff;
					ADD_FAILURE() << region.name << " pixel (" << i << ", " << j << "): GLSL surface " << gpuId << ", C++ "
								  << static_cast<int>(cpu.surface) << " (margin " << cpu.margin << ")";
					continue;
				}
				const float fieldDiff = std::abs(gpu[1] - cpu.field);
				worstField			  = std::max(worstField, fieldDiff);
				EXPECT_LE(fieldDiff, kTolerance) << region.name << " pixel (" << i << ", " << j << ")";
			}
		}
		std::printf(
			"[golden] %s: worst warp diff %.3g m, worst field diff %.3g, %d near boundaries, %d interior or near-interior (%d "
			"split), %d within the id margin (%d of them differ), %d surface mismatches\n",
			region.name,
			static_cast<double>(worstWarp),
			static_cast<double>(worstField),
			boundaries,
			interior,
			split,
			undecided,
			undecidedDiffer,
			surfaceDiff
		);
		EXPECT_GT(boundaries, kPixels * kPixels / 20) << region.name << ": the region should cross plenty of edges";
	}
}

// The edge look's band is placed by the field's `distance` (ground-textures.md,
// "Band cap"), so on the two sides of a painted boundary each pixel has to name the
// other's surface and read about zero. Neighbors' reads sit at most a couple of
// steps apart once the warp stretches them. Where three surfaces meet, no
// surface's own isoline is the boundary; measuring from one put the band up to half
// a meter off the painted edge, a sliver of bare sand between grass and its tufts.
TEST(SurfaceFieldGoldenTest, BandDistanceMeetsAtThePaintedBoundary) {
	GlContext gl;
	SKIP_OR_FAIL_WITHOUT_GL(gl);
	const LandProgram land(kBandMain);
	ASSERT_TRUE(land.error.empty()) << land.error;

	constexpr float kBoundaryReachM = 2.0F * kStepM;
	int				pairs			= 0;
	int				meet			= 0;
	int				far				= 0;
	float			worst			= 0.0F;
	for (const Region& region : kRegions) {
		const std::vector<float> pixels = land.render(region, kWarpFineOctaves);
		ASSERT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
		const auto at = [&](int i, int j) { return &pixels[(static_cast<size_t>(j) * kPixels + static_cast<size_t>(i)) * 4]; };
		for (int j = 0; j + 1 < kPixels; ++j) {
			for (int i = 0; i + 1 < kPixels; ++i) {
				const float* a = at(i, j);
				for (const float* b : {at(i + 1, j), at(i, j + 1)}) {
					if (a[0] == b[0]) {
						continue;
					}
					++pairs;
					// A third surface's boundary can be nearer to one of them at a junction.
					if (a[1] != b[0] || b[1] != a[0]) {
						continue;
					}
					++meet;
					const float distance = std::max(a[2], b[2]);
					worst				 = std::max(worst, distance);
					if (distance > kBoundaryReachM && ++far <= 5) {
						ADD_FAILURE() << region.name << " pixel (" << i << ", " << j << "): surfaces " << a[0] << " and " << b[0] << " meet at " << a[2]
									  << " m and " << b[2] << " m";
					}
				}
			}
		}
	}
	std::printf("[band] %d painted boundary pairs, %d naming each other, worst distance %.3f m, %d over %.2f m\n", pairs, meet,
				static_cast<double>(worst), far, static_cast<double>(kBoundaryReachM));
	EXPECT_GT(meet, pairs * 9 / 10) << "most boundaries are between two surfaces";
	EXPECT_EQ(far, 0);
}

// At zoom 0.25 (0.5 m a pixel) the shader sums two of the four fine octaves. The
// dropped ones carry (0.6^2 + 0.6^3) / (1 + 0.6 + 0.6^2 + 0.6^3) of the fine term,
// and the gradient noise stays within +-1, so the warp moves by at most that share of
// the widest fine amplitude, 0.146 m at the defaults: under a third of a pixel.
TEST(SurfaceFieldGoldenTest, FarZoomLodMovesEdgesUnderAPixel) {
	GlContext gl;
	SKIP_OR_FAIL_WITHOUT_GL(gl);
	const LandProgram land;
	ASSERT_TRUE(land.error.empty()) << land.error;

	constexpr float			 kMetersPerPixel = 0.5F;
	const SurfaceFieldParams& params		  = land.fieldParams();
	const int				 octaves		  = landWarpFineOctaves(kMetersPerPixel, params.warpFineWavelengthM);
	ASSERT_EQ(octaves, 2);
	float dropped = 0.0F;
	float norm	  = 0.0F;
	float amp	  = 1.0F;
	for (int i = 0; i < kWarpFineOctaves; ++i) {
		dropped += i < octaves ? 0.0F : amp;
		norm += amp;
		amp *= params.warpFineGain;
	}
	const float bound = *std::max_element(params.warpFineM.begin(), params.warpFineM.end()) * dropped / norm;
	EXPECT_LT(bound, kMetersPerPixel / 3.0F);

	float worstWarp = 0.0F;
	for (const Region& region : kRegions) {
		const std::vector<float> pixels = land.render(region, octaves);
		ASSERT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
		for (int j = 0; j < kPixels; ++j) {
			for (int i = 0; i < kPixels; ++i) {
				const SurfaceFieldSample cpu = land.cpuAt(region, i, j);
				const float*			 gpu = &pixels[(static_cast<size_t>(j) * kPixels + static_cast<size_t>(i)) * 4];
				if (!shortcutSplit(gpu, cpu)) {
					worstWarp = std::max(worstWarp, std::max(std::abs(gpu[2] - cpu.warpXM), std::abs(gpu[3] - cpu.warpYM)));
				}
			}
		}
	}
	std::printf("[lod] %d fine octaves at %.2f m a pixel: worst warp change %.3f m (bound %.3f m)\n", octaves,
				static_cast<double>(kMetersPerPixel), static_cast<double>(worstWarp), static_cast<double>(bound));
	EXPECT_GT(worstWarp, 0.0F) << "the dropped octaves should move something";
	EXPECT_LE(worstWarp, bound + kTolerance);
}
