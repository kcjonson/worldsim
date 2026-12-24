#include "GlobeGroundRenderer.h"

#include "world/rendering/GroundPairs.h"

#include <cedar/primitives/Primitives.h>
#include <cedar/utils/Log.h>
#include <world/chunk/SurfaceField.h>
#include <world/globe/GroundAmounts.h>

#include <GL/glew.h>
#include <glm/geometric.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace worldview::globe {

	namespace {

		constexpr std::size_t kLevels = world::globe::kGroundSurfaces.size();
		static_assert(kLevels == kLandLevels);

		enum Unit : int { Squares, Tints, Points, Rows, ShoreTiles, ShoreDistances, ShoreLooks, ShoreChannels, GroundTiles };

		// Tiles of a shore side by side, as many as a texture's width always allows.
		constexpr int kMostColumns = 64;

		constexpr double kClockSeconds = 3600.0;

		// The amounts bring an edge's shape down to a metre or two, and this adds the rest, so it is less than the whole warp of
		// today's edges.
		constexpr float kWobbleShare = 0.55F;
		constexpr int	kWobbleWaves = 3;
		constexpr float kLongestWobbleMeters = 2.0F;

		// As far apart as nine ways can be, near enough, so that no two grounds' edges are moved alike.
		glm::vec3 wobbleWay(std::size_t level) {
			const double height = 1.0 - (2.0 * static_cast<double>(level) + 1.0) / static_cast<double>(kLevels);
			const double turn = 2.399963229728653 * static_cast<double>(level);
			const double ring = std::sqrt(1.0 - height * height);
			return {static_cast<float>(ring * std::cos(turn)), static_cast<float>(ring * std::sin(turn)), static_cast<float>(height)};
		}

		void bind(Unit unit, GLenum target, GLuint texture) {
			glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
			glBindTexture(target, texture);
		}

		struct Format {
			GLenum internal;
			GLenum channels;
			GLenum type;
			GLint  filter;
		};
		cedar::GLTexture makeTexture(const glm::ivec2& size, const Format& format, const void* data) {
			cedar::GLTexture texture(size.x, size.y, format.internal, format.channels, format.type, data);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, format.filter);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, format.filter);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
			return texture;
		}

		// Square tiles that come one after another, laid out `columns` to a row.
		template <typename Texel>
		cedar::GLTexture makeTiles(const std::vector<Texel>& texels, int side, int columns, const Format& format) {
			const std::size_t perTile = static_cast<std::size_t>(side) * static_cast<std::size_t>(side);
			const int		  count = static_cast<int>(texels.size() / perTile);
			const glm::ivec2  size{columns * side, (count + columns - 1) / columns * side};
			cedar::GLTexture  texture = makeTexture(size, format, nullptr);
			for (int tile = 0; tile < count; ++tile) {
				glTexSubImage2D(
					GL_TEXTURE_2D,
					0,
					tile % columns * side,
					tile / columns * side,
					side,
					side,
					format.channels,
					format.type,
					texels.data() + static_cast<std::size_t>(tile) * perTile
				);
			}
			return texture;
		}

	} // namespace

	GlobeGroundRenderer::GlobeGroundRenderer(const GroundTileBank& tiles)
		: tiles(tiles) {}

	bool GlobeGroundRenderer::start() {
		if (!tried) {
			tried = true;
			if (!shader.LoadFromFile("globe_ground.vert", "globe_ground.frag")) {
				LOG_ERROR(Renderer, "GlobeGroundRenderer: the ground's shader doesn't build");
			} else {
				look = GroundLook::get();
				lookUniforms = groundLookUniforms(shader.getProgram(), "u_wetlandMudGain"); // no wider mud in wetlands here
			}
		}
		return shader.IsValid();
	}

	int GlobeGroundRenderer::uniform(const char* name) {
		const auto [found, isNew] = uniforms.try_emplace(name, -1);
		if (isNew) {
			found->second = glGetUniformLocation(shader.getProgram(), name);
			if (found->second < 0) {
				LOG_WARNING(Renderer, "GlobeGroundRenderer: the shader doesn't read %s", name);
			}
		}
		return found->second;
	}

	GlobeGroundRenderer::Textures GlobeGroundRenderer::upload(std::shared_ptr<const ChunkPicture> picture) {
		Textures out;
		GLint	 alignment = 4;
		glGetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		glActiveTexture(GL_TEXTURE0);

		out.shape = cedar::GLVertexArray::create();
		out.shape.bind();
		out.corners = cedar::GLBuffer(
			GL_ARRAY_BUFFER,
			static_cast<GLsizeiptr>(picture->corners.size() * sizeof(ChunkPicture::Corner)),
			picture->corners.data(),
			GL_STATIC_DRAW
		);
		out.triangles = cedar::GLBuffer(
			GL_ELEMENT_ARRAY_BUFFER,
			static_cast<GLsizeiptr>(picture->triangles.size() * sizeof(std::uint16_t)),
			picture->triangles.data(),
			GL_STATIC_DRAW
		);
		glEnableVertexAttribArray(0);
		glVertexAttribPointer(
			0, 2, GL_FLOAT, GL_FALSE, sizeof(ChunkPicture::Corner), reinterpret_cast<const void*>(offsetof(ChunkPicture::Corner, flat))
		);
		glEnableVertexAttribArray(1);
		glVertexAttribPointer(
			1, 2, GL_FLOAT, GL_FALSE, sizeof(ChunkPicture::Corner), reinterpret_cast<const void*>(offsetof(ChunkPicture::Corner, outward))
		);
		cedar::GLVertexArray::unbind();

		const Format whole8{GL_R8UI, GL_RED_INTEGER, GL_UNSIGNED_BYTE, GL_NEAREST};
		const Format whole16{GL_R16UI, GL_RED_INTEGER, GL_UNSIGNED_SHORT, GL_NEAREST};
		const Format share8{GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, GL_LINEAR};
		out.squares = makeTexture(picture->mask.count, whole8, picture->squares.data());
		out.tints = makeTexture(picture->mask.count + 1, share8, picture->tints.data());
		out.points = makeTexture(picture->pointsSize, whole16, picture->points.data());
		out.rows =
			makeTexture({static_cast<int>(picture->rows.size()), 1}, {GL_RGBA32F, GL_RGBA, GL_FLOAT, GL_NEAREST}, picture->rows.data());

		const ShorePicture& shore = picture->shore;
		if (shore.any()) {
			out.shoreColumns = std::min(static_cast<int>(shore.tileCount), kMostColumns);
			out.shoreTiles = makeTexture(shore.tiles.count, whole16, shore.tileAt.data());
			out.shoreDistances =
				makeTiles(shore.distances, ShorePicture::kDistanceSide, out.shoreColumns, {GL_R16_SNORM, GL_RED, GL_SHORT, GL_LINEAR});
			out.shoreLooks = makeTiles(shore.looks, ShorePicture::kLookSide, out.shoreColumns, share8);
			if (!shore.channels.empty()) {
				out.shoreChannels = makeTiles(
					shore.channels, ShorePicture::kChannelSide, out.shoreColumns, {GL_RGBA16_SNORM, GL_RGBA, GL_SHORT, GL_LINEAR}
				);
			}
		}
		glPixelStorei(GL_UNPACK_ALIGNMENT, alignment);
		out.picture = std::move(picture);
		return out;
	}

	void GlobeGroundRenderer::setLook(const RenderArgs& args) {
		const auto	pixelsPerMeter = static_cast<float>(args.camera.pixelsPerMeter());
		const float drawnPerMeter = pixelsPerMeter * args.framebufferScale;
		setGroundLook(lookUniforms);

		std::array<glm::ivec4, kLevels>			layers{};
		std::array<glm::vec4, kLevels>			params{};
		std::array<glm::vec3, kLevels>			tintBase{};
		std::array<glm::vec3, kLevels>			tintLush{};
		std::array<glm::vec3, kLevels>			floorTint{};
		std::array<glm::vec4, kLevels>			wobble{};
		std::array<float, world::kSurfaceCount> mipLevels{};
		const float								bias = *look.lodBias;
		const float								tintShare = *look.macroAmp;
		const int								grasses = tiles.surface(world::Surface::Grass).hashSurface;
		const world::SurfaceFieldTunables&		field = world::SurfaceFieldTunables::get();
		for (std::size_t level = 0; level < kLevels; ++level) {
			const world::Surface		   surface = world::globe::kGroundSurfaces[level];
			const auto					   id = static_cast<std::size_t>(surface);
			const GroundTileBank::Surface& tile = tiles.surface(surface);
			mipLevels[id] = tile.texelsPerMeter > 0.0F ? std::log2(tile.texelsPerMeter / drawnPerMeter) + bias : 0.0F;
			layers[level] = {
				tile.array, tile.firstLayer, std::max(tile.layerCount, 1), groundRotateCode(tile.rotate) | tile.hashSurface << 2
			};
			params[level] = {tile.invPeriod, mipLevels[id], 0.0F, 0.0F};
			const float share = tile.macro.amplitude * tintShare;
			for (int c = 0; c < 3; ++c) {
				const auto channel = static_cast<std::size_t>(c);
				tintBase[level][c] = 1.0F + share * (tile.macro.dry[channel] - 1.0F);
				tintLush[level][c] = share * (tile.macro.lush[channel] - tile.macro.dry[channel]);
				floorTint[level][c] = tile.hashSurface == grasses ? kForestFloorTint[channel] : 1.0F;
			}
			wobble[level] = glm::vec4(wobbleWay(level) * (*field.warpFineM[id] * kWobbleShare), 0.0F);
		}
		constexpr auto kCount = static_cast<GLsizei>(kLevels);
		glUniform4iv(uniform("u_groundLayers"), kCount, glm::value_ptr(layers.front()));
		glUniform4fv(uniform("u_groundParams"), kCount, glm::value_ptr(params.front()));
		glUniform3fv(uniform("u_groundTintBase"), kCount, glm::value_ptr(tintBase.front()));
		glUniform3fv(uniform("u_groundTintLush"), kCount, glm::value_ptr(tintLush.front()));
		glUniform3fv(uniform("u_groundFloorTint"), kCount, glm::value_ptr(floorTint.front()));
		glUniform4fv(uniform("u_groundWobble"), kCount, glm::value_ptr(wobble.front()));
		std::array<float, kLandPairFloats> pairs{};
		packGroundPairs(tiles.pairs(), mipLevels, 1.0F / drawnPerMeter, pairs);
		glUniform4fv(uniform("u_landPair"), static_cast<GLsizei>(kLandPairs * kLandPairVec4s), pairs.data());
		const float mid = *look.macroMidAmp;
		const float fine = *look.macroFineAmp;
		glUniform3f(uniform("u_groundTintValue"), 1.0F - mid - fine, 2.0F * mid, 2.0F * fine);
		glUniform1ui(uniform("u_groundSeed"), args.seed);
		glUniform1i(uniform("u_groundMixes"), drawnPerMeter >= *look.hexMinPxPerMeter ? 1 : 0);
		glUniform1f(uniform("u_groundBlendGainK"), look.blendGainExponent(drawnPerMeter));

		// A wave of a few pixels would only roughen an edge.
		int waves = 0;
		while (waves < kWobbleWaves &&
			   kLongestWobbleMeters / static_cast<float>(1 << waves) * pixelsPerMeter >= world::kLandLodMinWavelengthPx) {
			++waves;
		}
		glUniform1i(uniform("u_wobbleWaves"), waves);

		glUniform1f(uniform("u_metersPerPixel"), 1.0F / pixelsPerMeter);
		glUniform1f(uniform("u_time"), static_cast<float>(std::fmod(args.seconds, kClockSeconds)));
		glUniform2f(
			uniform("u_clipPerMeter"),
			static_cast<float>(2.0 * args.camera.pixelsPerMeter() / args.camera.viewport().x),
			static_cast<float>(2.0 * args.camera.pixelsPerMeter() / args.camera.viewport().y)
		);
		glUniform1f(uniform("u_overlapMeters"), 0.1F / pixelsPerMeter);

		constexpr std::array<std::pair<const char*, Unit>, 8> kSamplers = {{
			{"u_squares", Squares},
			{"u_tints", Tints},
			{"u_points", Points},
			{"u_rows", Rows},
			{"u_shoreTiles", ShoreTiles},
			{"u_shoreDistances", ShoreDistances},
			{"u_shoreLooks", ShoreLooks},
			{"u_shoreChannels", ShoreChannels},
		}};
		for (const auto& [name, unit] : kSamplers) {
			glUniform1i(uniform(name), unit);
		}
		constexpr std::array<const char*, GroundTileBank::kMaxArrays> kTileSamplers = {
			"u_groundTiles0", "u_groundTiles1", "u_groundTiles2", "u_groundTiles3"
		};
		const std::span<const GroundTileBank::Array> arrays = tiles.arrays();
		for (std::size_t i = 0; i < kTileSamplers.size(); ++i) {
			const auto unit = static_cast<Unit>(GroundTiles + static_cast<int>(i));
			bind(unit, GL_TEXTURE_2D_ARRAY, i < arrays.size() ? arrays[i].texture : 0);
			glUniform1i(uniform(kTileSamplers[i]), unit);
		}
	}

	void GlobeGroundRenderer::setChunk(const Textures& textures, const GroundCamera& camera) {
		const ChunkPicture& picture = *textures.picture;
		const double		radius = picture.radiusMeters;
		const auto			along = [&](const glm::dvec3& axis) {
			 return glm::vec3(glm::dvec3{glm::dot(picture.east, axis), glm::dot(picture.south, axis), glm::dot(picture.up, axis) * radius});
		};
		glUniform3fv(uniform("u_viewRight"), 1, glm::value_ptr(along(camera.east())));
		glUniform3fv(uniform("u_viewDown"), 1, glm::value_ptr(along(camera.south())));
		const glm::vec3 depth(
			glm::dvec3{
				glm::dot(picture.east, camera.up()) / radius,
				glm::dot(picture.south, camera.up()) / radius,
				glm::dot(picture.up, camera.up())
			}
		);
		glUniform3fv(uniform("u_viewDepth"), 1, glm::value_ptr(depth));

		std::array<glm::vec4, 5>  perMeter{};
		std::array<glm::vec4, 5>  grow{};
		std::array<glm::vec4, 5>  meters{};
		std::array<glm::ivec2, 5> origin{};
		std::array<glm::uvec2, 5> first{};
		std::array<glm::uvec2, 5> stepU{};
		std::array<glm::uvec2, 5> stepV{};
		const std::size_t		  count = std::min(picture.faces.size(), perMeter.size());
		for (std::size_t i = 0; i < count; ++i) {
			const GlobeLattice::Face& face = picture.faces[i];
			const glm::dmat2		  back = glm::inverse(face.perMeter);
			perMeter[i] = glm::vec4(face.perMeter[0], face.perMeter[1]);
			grow[i] = glm::vec4(face.grow, face.fraction);
			meters[i] = glm::vec4(back[0], back[1]);
			origin[i] = face.origin;
			first[i] = face.first;
			stepU[i] = face.stepU;
			stepV[i] = face.stepV;
		}
		const auto faces = static_cast<GLsizei>(count);
		glUniform1i(uniform("u_faceCount"), faces);
		glUniform4fv(uniform("u_facePerMeter"), faces, glm::value_ptr(perMeter.front()));
		glUniform4fv(uniform("u_faceGrow"), faces, glm::value_ptr(grow.front()));
		glUniform4fv(uniform("u_faceMeters"), faces, glm::value_ptr(meters.front()));
		glUniform2iv(uniform("u_faceOrigin"), faces, glm::value_ptr(origin.front()));
		glUniform2uiv(uniform("u_faceFirst"), faces, glm::value_ptr(first.front()));
		glUniform2uiv(uniform("u_faceStepU"), faces, glm::value_ptr(stepU.front()));
		glUniform2uiv(uniform("u_faceStepV"), faces, glm::value_ptr(stepV.front()));
		glUniform1i(uniform("u_latticeSteps"), picture.latticeSteps);

		const double sine = picture.up.z;
		const double cosine = std::sqrt(picture.up.x * picture.up.x + picture.up.y * picture.up.y);
		glUniform4f(
			uniform("u_rowFrame"),
			static_cast<float>(sine),
			static_cast<float>(cosine),
			static_cast<float>(radius * cosine),
			static_cast<float>(1.0 / radius)
		);
		glUniform4f(
			uniform("u_rowStrips"),
			picture.originRow,
			picture.firstStripMeters,
			picture.lastStripMeters,
			static_cast<float>(picture.rows.size())
		);
		glUniform2f(uniform("u_north"), static_cast<float>(picture.south.z), static_cast<float>(picture.up.z / radius));

		glUniform2fv(uniform("u_squaresOrigin"), 1, glm::value_ptr(glm::vec2(picture.mask.origin)));
		glUniform2fv(uniform("u_shoreOrigin"), 1, glm::value_ptr(glm::vec2(picture.shore.tiles.origin)));
		glUniform1i(uniform("u_shoreColumns"), textures.shoreColumns);
		glUniform1i(uniform("u_hasChannels"), textures.shoreChannels.isValid() ? 1 : 0);
		bind(Squares, GL_TEXTURE_2D, textures.squares);
		bind(Tints, GL_TEXTURE_2D, textures.tints);
		bind(Points, GL_TEXTURE_2D, textures.points);
		bind(Rows, GL_TEXTURE_2D, textures.rows);
		bind(ShoreTiles, GL_TEXTURE_2D, textures.shoreTiles);
		bind(ShoreDistances, GL_TEXTURE_2D, textures.shoreDistances);
		bind(ShoreLooks, GL_TEXTURE_2D, textures.shoreLooks);
		bind(ShoreChannels, GL_TEXTURE_2D, textures.shoreChannels);
	}

	bool GlobeGroundRenderer::render(const RenderArgs& args) {
		if (!start() || !tiles.ready()) {
			return false;
		}
		std::erase_if(onCard, [&](const auto& entry) {
			return std::ranges::none_of(args.chunks, [&](const auto& picture) { return picture == entry.second.picture; });
		});
		if (args.chunks.empty()) {
			return true;
		}
		for (const std::shared_ptr<const ChunkPicture>& picture : args.chunks) {
			if (!onCard.contains(picture->name)) {
				onCard.emplace(picture->name, upload(picture));
			}
		}

		cedar::Primitives::flush();
		glDisable(GL_BLEND);
		shader.use();
		setLook(args);
		for (const auto& [name, textures] : onCard) {
			setChunk(textures, args.camera);
			textures.shape.bind();
			glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(textures.picture->triangles.size()), GL_UNSIGNED_SHORT, nullptr);
		}
		cedar::GLVertexArray::unbind();
		glActiveTexture(GL_TEXTURE0);
		return true;
	}

	std::vector<GlobeGroundRenderer::Chunk> GlobeGroundRenderer::uploaded() const {
		std::vector<Chunk> out;
		for (const auto& [name, textures] : onCard) {
			out.push_back({.name = name, .bytes = textures.picture->bytes(), .waterBytes = textures.picture->shore.bytes()});
		}
		return out;
	}

} // namespace worldview::globe
