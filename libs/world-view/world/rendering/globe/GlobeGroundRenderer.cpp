#include "GlobeGroundRenderer.h"

#include "world/rendering/GroundPairs.h"

#include <cedar/primitives/Primitives.h>
#include <cedar/utils/Log.h>
#include <world/chunk/SurfaceFieldParams.h>
#include <world/globe/GroundAmounts.h>

#include <GL/glew.h>
#include <glm/geometric.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace worldview::globe {

	namespace {

		constexpr std::size_t kLevels = world::globe::kGroundSurfaces.size();
		static_assert(kLevels == kLandLevels);

		enum Unit : int { Squares, Tints, Points, Rows, ShoreTiles, ShoreDistances, ShoreLooks, ShoreChannels, GroundTiles };

		constexpr double kClockSeconds = 3600.0;

		// The textures are lit from the north and have ripples and blades that go by it, so each cell is laid with north up. At a
		// pole north turns with every step, and they would circle it and show where it is. So they go by a pole of their own,
		// this far from the real one. By 50 km, where building begins, they are 17 degrees off north at most, and by 500 km 2.
		constexpr double kTexturePoleMeters = 15'000.0;
		constexpr double kWhorlMeters = 1500.0; // this near it a noise turns them, as globe_land.glsl has it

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

		template <typename Texel>
		cedar::GLTexture makeSheet(const TileSheet<Texel>& sheet, const Format& format) {
			return sheet.texels.empty() ? cedar::GLTexture() : makeTexture(sheet.size, format, sheet.texels.data());
		}

	} // namespace

	std::vector<std::uint16_t> withoutFan(std::span<const ChunkPicture::Corner> corners, std::span<const std::uint16_t> triangles) {
		const auto							   middle = static_cast<std::uint16_t>(corners.size() - 1);
		std::vector<std::uint16_t>			   out;
		std::map<std::uint16_t, std::uint16_t> after;
		for (std::size_t i = 0; i + 2 < triangles.size(); i += 3) {
			const std::uint16_t one = triangles[i];
			const std::uint16_t two = triangles[i + 1];
			const std::uint16_t three = triangles[i + 2];
			if (three == middle) {
				after[one] = two;
			} else {
				out.insert(out.end(), {one, two, three});
			}
		}
		std::vector<std::uint16_t> ring;
		for (auto at = after.begin(); at != after.end() && ring.size() < after.size(); at = after.find(at->second)) {
			ring.push_back(at->first);
		}
		// A chunk too small for a fan is one polygon.
		if (ring.size() < 3 || ring.size() < after.size() || after.at(ring.back()) != ring.front()) {
			return {triangles.begin(), triangles.end()};
		}

		const auto height = [&](std::uint16_t from, std::uint16_t tip, std::uint16_t to) {
			const glm::dvec2 side = glm::dvec2(corners[to].flat) - glm::dvec2(corners[from].flat);
			const glm::dvec2 way = glm::dvec2(corners[tip].flat) - glm::dvec2(corners[from].flat);
			return (way.x * side.y - way.y * side.x) / glm::length(side);
		};
		// A border goes up to a metre aside from row to row, and the ring with it, so a triangle may fold back this far over the
		// rim round it, which is the same ground. The rim is 4 m wide, or as wide as the ring's nearest corner is far in a
		// smaller chunk (outlineOf).
		double nearest = std::numeric_limits<double>::max();
		for (const std::uint16_t corner : ring) {
			nearest = std::min(nearest, glm::length(glm::dvec2(corners[corner].flat)));
		}
		const double fold = std::min(1.0, 0.25 * nearest);
		const double outward = height(ring[0], ring[1], middle) > 0.0 ? 1.0 : -1.0;
		while (ring.size() > 3) {
			std::vector<std::uint16_t> left{ring.front()};
			std::size_t				   count = ring.size();
			for (std::size_t i = 1; i < ring.size(); ++i) {
				const std::uint16_t next = ring[(i + 1) % ring.size()];
				const bool			isCut = count > 3 && left.back() == ring[i - 1] && outward * height(left.back(), ring[i], next) > -fold;
				if (isCut) {
					out.insert(out.end(), {left.back(), ring[i], next});
					--count;
				} else {
					left.push_back(ring[i]);
				}
			}
			if (left.size() == ring.size()) {
				return {triangles.begin(), triangles.end()};
			}
			ring = std::move(left);
		}
		out.insert(out.end(), ring.begin(), ring.end());
		return outward * height(ring[0], ring[1], ring[2]) > -fold ? out : std::vector(triangles.begin(), triangles.end());
	}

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
		const std::vector<std::uint16_t> triangles = withoutFan(picture->corners, picture->triangles);
		out.indexCount = static_cast<GLsizei>(triangles.size());
		out.triangles = cedar::GLBuffer(
			GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(triangles.size() * sizeof(std::uint16_t)), triangles.data(), GL_STATIC_DRAW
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
		if (shore.tileCount > 0) {
			out.shoreTiles = makeTexture(shore.tiles.count, whole16, shore.tileAt.data());
			out.shoreDistances = makeSheet(shore.distances, {GL_R16_SNORM, GL_RED, GL_SHORT, GL_LINEAR});
			out.shoreLooks = makeSheet(shore.looks, share8);
			out.shoreChannels = makeSheet(shore.channels, {GL_RGBA16_SNORM, GL_RGBA, GL_SHORT, GL_LINEAR});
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

		// How far into a ground the band where it meets any other can reach, with the noise moving both as far as it goes.
		std::array<float, kLevels> edgeReach{};
		for (std::size_t upper = 1; upper < kLevels; ++upper) {
			for (std::size_t lower = 0; lower < upper; ++lower) {
				const float*	band = &pairs[landPairIndex(upper, lower) * kLandPairVec4s * 4];
				const glm::vec4 apart = glm::abs(wobble[upper] - wobble[lower]);
				const float		moved = waves > 0 ? 0.5F * (apart.x + apart.y + apart.z) : 0.0F;
				edgeReach[upper] = std::max(edgeReach[upper], (1.0F - band[1]) / band[0] + moved);
				edgeReach[lower] = std::max(edgeReach[lower], band[1] / band[0] + moved);
			}
		}
		if (!args.skips) {
			edgeReach.fill(std::numeric_limits<float>::max());
		}
		glUniform1fv(uniform("u_groundEdgeReach"), kCount, edgeReach.data());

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

	void GlobeGroundRenderer::setChunk(const Textures& textures, const RenderArgs& args) {
		const GroundCamera& camera = args.camera;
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
		std::array<glm::uvec2, 5> name{};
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
			// In wrapping sums, as the names are.
			const glm::uvec2 at(face.origin);
			name[i] = face.first * static_cast<std::uint32_t>(picture.latticeSteps) + at.x * face.stepU + at.y * face.stepV;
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
		glUniform2uiv(uniform("u_faceName"), faces, glm::value_ptr(name.front()));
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
		const double	 aside = kTexturePoleMeters / radius;
		const glm::dvec3 texturePole{std::sin(aside), 0.0, std::cos(aside)};
		const glm::dvec2 north = glm::dvec2{glm::dot(picture.east, texturePole), glm::dot(picture.south, texturePole)} * radius;
		const double	 perMeterNorth = glm::dot(picture.up, texturePole);
		glUniform3f(uniform("u_textureNorth"), static_cast<float>(north.x), static_cast<float>(north.y), static_cast<float>(perMeterNorth));
		const double cellReach = picture.reachMeters + 2.0 * kGroundCellMeters; // to the middle of any cell that shows
		const bool	 hasWhorl = glm::length(north) - std::abs(perMeterNorth) * cellReach < kWhorlMeters;
		glUniform1i(uniform("u_hasWhorl"), hasWhorl || !args.skips ? 1 : 0);

		const ShorePicture& shore = picture.shore;
		const auto			setShare = [&](const char* name, const glm::ivec2& size) {
			 glUniform2fv(uniform(name), 1, glm::value_ptr(1.0F / glm::vec2(glm::max(size, 1))));
		};
		setShare("u_squaresShare", picture.mask.count);
		setShare("u_tintsShare", picture.mask.count + 1);
		setShare("u_pointsShare", picture.pointsSize);
		setShare("u_shoreTilesShare", shore.tiles.count);
		setShare("u_shoreDistancesShare", shore.distances.size);
		setShare("u_shoreLooksShare", shore.looks.size);
		setShare("u_shoreChannelsShare", shore.channels.size);
		glUniform2fv(uniform("u_squaresOrigin"), 1, glm::value_ptr(glm::vec2(picture.mask.origin)));
		glUniform2fv(uniform("u_shoreOrigin"), 1, glm::value_ptr(glm::vec2(shore.tiles.origin)));
		glUniform1i(uniform("u_shoreFirst"), shore.firstShore);
		glUniform1i(uniform("u_shoreColumns"), shore.distances.columns);
		glUniform1i(uniform("u_channelCount"), shore.channelCount);
		glUniform1i(uniform("u_channelColumns"), shore.channels.columns);
		bind(Squares, GL_TEXTURE_2D, textures.squares);
		bind(Tints, GL_TEXTURE_2D, textures.tints);
		bind(Points, GL_TEXTURE_2D, textures.points);
		bind(Rows, GL_TEXTURE_2D, textures.rows);
		bind(ShoreTiles, GL_TEXTURE_2D, textures.shoreTiles);
		bind(ShoreDistances, GL_TEXTURE_2D, textures.shoreDistances);
		bind(ShoreLooks, GL_TEXTURE_2D, textures.shoreLooks);
		bind(ShoreChannels, GL_TEXTURE_2D, textures.shoreChannels);
	}

	void GlobeGroundRenderer::uploadSome(const RenderArgs& args) {
		std::size_t sent = 0;
		const auto	sendTo = [&](std::map<world::globe::ChunkName, Textures>&		  to,
								 std::span<const std::shared_ptr<const ChunkPicture>> pictures) {
			 for (const std::shared_ptr<const ChunkPicture>& picture : pictures) {
				 const bool isDue = &to == &next ? !has(*picture) && !next.contains(picture->name) : !onCard.contains(picture->name);
				 if (!isDue) {
					 continue;
				 }
				 if (sent > 0 && sent + picture->bytes() > args.uploadBytes) {
					 return false;
				 }
				 sent += picture->bytes();
				 to.emplace(picture->name, upload(picture));
			 }
			 return true;
		};
		static_cast<void>(sendTo(onCard, args.chunks) && sendTo(next, args.chunks) && sendTo(onCard, args.soon));
	}

	bool GlobeGroundRenderer::render(const RenderArgs& args) {
		if (!start() || !tiles.ready()) {
			return false;
		}
		const auto isAmong = [](std::span<const std::shared_ptr<const ChunkPicture>> pictures, world::globe::ChunkName name) {
			return std::ranges::any_of(pictures, [name](const auto& picture) { return picture->name == name; });
		};
		// Out of view an old picture and its new one needn't change together: the old one goes, and the new one is sent as a first.
		std::erase_if(onCard, [&](const auto& entry) {
			return !isAmong(args.chunks, entry.first) && std::ranges::find(args.soon, entry.second.picture) == args.soon.end();
		});
		std::erase_if(next, [&](const auto& entry) { return std::ranges::find(args.chunks, entry.second.picture) == args.chunks.end(); });
		uploadSome(args);
		const auto isOld = [&](const auto& picture) {
			return !has(*picture) && !next.contains(picture->name);
		};
		if (!next.empty() && std::ranges::none_of(args.chunks, isOld)) {
			for (auto& [name, textures] : next) {
				onCard.insert_or_assign(name, std::move(textures));
			}
			next.clear();
		}
		if (args.chunks.empty()) {
			return true;
		}

		cedar::Primitives::flush();
		glDisable(GL_BLEND);
		shader.use();
		setLook(args);
		for (const auto& [name, textures] : onCard) {
			if (!isAmong(args.chunks, name)) {
				continue;
			}
			setChunk(textures, args);
			textures.shape.bind();
			glDrawElements(GL_TRIANGLES, textures.indexCount, GL_UNSIGNED_SHORT, nullptr);
		}
		cedar::GLVertexArray::unbind();
		glActiveTexture(GL_TEXTURE0);
		return true;
	}

	bool GlobeGroundRenderer::has(const ChunkPicture& picture) const {
		const auto found = onCard.find(picture.name);
		return found != onCard.end() && found->second.picture.get() == &picture;
	}

	std::vector<GlobeGroundRenderer::Chunk> GlobeGroundRenderer::uploaded() const {
		std::vector<Chunk> out;
		for (const auto* some : {&onCard, &next}) {
			for (const auto& [name, textures] : *some) {
				out.push_back({.name = name, .bytes = textures.picture->bytes(), .waterBytes = textures.picture->shore.bytes()});
			}
		}
		return out;
	}

} // namespace worldview::globe
