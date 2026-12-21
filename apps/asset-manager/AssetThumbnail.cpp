#include "AssetThumbnail.h"

#include "PartsPreview.h"

#include <cedar/CoordinateSystem/CoordinateSystem.h>
#include <assets/AssetRegistry.h>
#include <assets/AssetRenderer.h>
#include <assets/MotionEval.h>
#include <assets/ViewConfig.h>
#include <assets/figure/FigureLook.h>
#include <assets/figure/FigureMesh.h>
#include <cedar/graphics/Color.h>
#include <cedar/math/Types.h>
#include <cedar/primitives/Primitives.h>
#include <theme/Tokens.h>
#include <sitka/Context.h>
#include <cedar/utils/Log.h>
#include <cedar/vector/MeshBounds.h>
#include <world/rendering/ScreenStateGuard.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace asset_manager {

	// Meshes plus the raw (pre-fit) bounds they were built from, so the same fit
	// transform can be replayed for overlays (e.g. collision outlines).
	struct ThumbnailMesh {
		std::vector<cedar::TessellatedMesh> meshes;
		cedar::Rect					   sourceBounds{0.0F, 0.0F, 0.0F, 0.0F};
		std::optional<cedar::Rect>		   clip;
	};

	// The frames are built as the sweep first reaches them: a whole cycle at once would stall the pane.
	struct FigureCycle {
		std::string										   clipName;
		assets::FigureLook								   look;
		const assets::ClipDef*							   clip = nullptr;
		std::vector<std::optional<cedar::TessellatedMesh>> frames;
		cedar::Rect										   bounds{0.0F, 0.0F, 0.0F, 0.0F}; // of the whole cycle, so the figure does not swim in its box
	};

	namespace {

		// A figure's cycle is drawn in this many steps, and its box is measured over this many of them.
		constexpr size_t kFigureCycleSteps = 32;
		constexpr size_t kFigureBoundsSteps = 8;

		// What the cache may hold before it drops the least recently fetched meshes. A thumbnail drawing one
		// keeps it alive through its own reference.
		constexpr size_t kMeshCacheBudget = size_t{128} * 1024 * 1024;

		struct CacheEntry {
			std::shared_ptr<const ThumbnailMesh> mesh;
			size_t								 bytes = 0;
			uint64_t							 lastFetch = 0;
		};

		// Shared across all thumbnails so rebuilt rows reuse meshes (no re-tessellation). The
		// asset-manager is single-threaded -- reload runs synchronously on the UI loop, never
		// concurrent with render -- so this cache needs no locking.
		struct MeshCache {
			std::unordered_map<std::string, CacheEntry> entries;
			size_t										bytes = 0;
			uint64_t									fetches = 0;
			// Bumped on every clear, so a thumbnail that fetched before a reload fetches the new art.
			uint64_t generation = 0;
		};

		MeshCache& meshCache() {
			static MeshCache cache;
			return cache;
		}

		size_t meshBytes(const ThumbnailMesh& mesh) {
			size_t bytes = 0;
			for (const cedar::TessellatedMesh& m : mesh.meshes) {
				bytes += (m.vertices.size() * sizeof(cedar::Vec2)) + (m.colors.size() * sizeof(cedar::Color)) +
						 (m.indices.size() * sizeof(uint16_t));
			}
			return bytes;
		}

		// Drops the least recently fetched entries, but never `keep`, until the cache fits its budget.
		void trimMeshCache(const std::string& keep) {
			MeshCache& cache = meshCache();
			while (cache.bytes > kMeshCacheBudget && cache.entries.size() > 1) {
				auto oldest = cache.entries.end();
				for (auto it = cache.entries.begin(); it != cache.entries.end(); ++it) {
					if (it->first != keep && (oldest == cache.entries.end() || it->second.lastFetch < oldest->second.lastFetch)) {
						oldest = it;
					}
				}
				cache.bytes -= oldest->second.bytes;
				cache.entries.erase(oldest);
			}
		}

		// Wall-clock phase [0,1) for the preview sweep: a timed clip at its own period (seconds, 0 for none), a clip
		// paced by travel at ~0.8 cycles a second, which reads as a relaxed walk.
		float sweepPhase(float period) {
			static const auto start = std::chrono::steady_clock::now();
			const float		  secs = std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count();
			const float		  p = period > 0.0F ? secs / period : secs * 0.8F;
			return p - std::floor(p);
		}

		const cedar::TessellatedMesh& figureFrame(FigureCycle& cycle, size_t step) {
			std::optional<cedar::TessellatedMesh>& frame = cycle.frames[step];
			if (!frame.has_value()) {
				// Standing where a preview has no item to pin him to, facing the viewer, at the figure's finest level.
				frame = assets::buildFigureMesh({
					.figure = *cycle.look.figure,
					.body = cycle.look.body,
					.outfit = cycle.look.outfit,
					.clip = *cycle.clip,
					.phase = static_cast<float>(step) / static_cast<float>(cycle.frames.size()),
					.level = static_cast<uint8_t>(cycle.look.figure->detailLevels.size() - 1),
					.view = assets::GameViewConfig::Get().config(),
				}).mesh;
			}
			return *frame;
		}

		// Draw one mesh, its parts posed by `xforms` (meter space) in the preview space that `src`
		// was fit into `dst`, and faded by `fade`.
		void drawMesh(
			const cedar::TessellatedMesh&							  mesh,
			const std::unordered_map<std::string, assets::PartTransform>& xforms,
			const cedar::Rect&										  src,
			const cedar::Rect&										  dst,
			float														  fade,
			int32_t														  key
		) {
			if (mesh.indices.empty()) {
				return;
			}
			// Reused across frames/instances so posing the verts doesn't allocate each frame.
			thread_local std::vector<cedar::Vec2> posed;
			const cedar::Vec2*					   verts = mesh.vertices.data();
			if (!xforms.empty() && !mesh.parts.empty()) {
				posed.assign(mesh.vertices.begin(), mesh.vertices.end());
				const float		s = std::min(dst.width / src.width, dst.height / src.height);
				const glm::vec2 srcC{src.x + (src.width * 0.5F), src.y + (src.height * 0.5F)};
				const glm::vec2 dstC{dst.x + (dst.width * 0.5F), dst.y + (dst.height * 0.5F)};
				for (const auto& part : mesh.parts) {
					if (part.name.empty()) {
						continue;
					}
					auto it = xforms.find(part.name);
					if (it == xforms.end()) {
						continue;
					}
					const assets::PartTransform pt = it->second.inSpace(s, dstC - srcC * s);
					const uint32_t end = std::min<uint32_t>(part.vertexStart + part.vertexCount, static_cast<uint32_t>(posed.size()));
					for (uint32_t i = part.vertexStart; i < end; ++i) {
						const glm::vec2 r = pt.apply({posed[i].x, posed[i].y});
						posed[i] = {r.x, r.y};
					}
				}
				verts = posed.data();
			}

			const cedar::Color*					colors = mesh.hasColors() ? mesh.colors.data() : nullptr;
			thread_local std::vector<cedar::Color> faded;
			if (colors != nullptr && fade < 1.0F) {
				faded.assign(mesh.colors.begin(), mesh.colors.end());
				for (cedar::Color& color : faded) {
					color.a *= fade;
				}
				colors = faded.data();
			}
			cedar::Primitives::drawTriangles({
				.vertices = verts,
				.indices = mesh.indices.data(),
				.vertexCount = mesh.vertices.size(),
				.indexCount = mesh.indices.size(),
				.color = cedar::Color(0.7F, 0.7F, 0.7F, fade),
				.colors = colors,
				.key = key,
			});
		}

	} // namespace

	AssetThumbnail::AssetThumbnail(const Args& args)
		: defName(args.defName),
		  seed(args.seed),
		  animated(args.animated),
		  collider(args.collider),
		  tiles(std::max(1, args.tiles)),
		  coordinateSystem(args.coordinateSystem) {
		// A layout pass runs between the frame's update and its render, so a thumbnail the tree or the
		// detail pane just built draws its picture before its first frame instead of a frame late.
		setOnLayout([this](sitka::Component&) { refreshPicture(); });
	}

	void AssetThumbnail::clearCache() {
		MeshCache& cache = meshCache();
		cache.entries.clear();
		cache.bytes = 0;
		++cache.generation;
	}

	float AssetThumbnail::pixelScale() const {
		const float ratio = coordinateSystem != nullptr ? coordinateSystem->getPixelRatio() : 1.0F;
		return ratio * (getContext() != nullptr ? getContext()->getScale() : 1.0F);
	}

	void AssetThumbnail::setClip(std::string name) {
		clipName = std::move(name);
	}

	FigureCycle* AssetThumbnail::figureCycle() {
		if (!animated) {
			return nullptr;
		}
		if (cycle != nullptr && cycle->clipName == clipName) {
			return cycle.get();
		}
		cycle.reset();
		const assets::AssetRegistry&   registry = assets::AssetRegistry::Get();
		const assets::AssetDefinition* def = registry.getDefinition(defName);
		if (def == nullptr || def->figure == nullptr) {
			return nullptr;
		}
		const assets::ClipDef* picked = def->figure->clip(clipName);
		if (picked == nullptr) {
			picked = def->figure->clip("stand"); // every figure has one
		}
		cycle = std::make_shared<FigureCycle>(FigureCycle{.clipName = clipName, .look = *assets::figureLook(*def, registry), .clip = picked});
		const bool held = std::ranges::all_of(picked->drives, [](const assets::ClipDrive& drive) { return drive.amp == 0.0F; });
		cycle->frames.resize(held ? 1 : kFigureCycleSteps);
		for (size_t step = 0; step < cycle->frames.size(); step += std::max<size_t>(1, cycle->frames.size() / kFigureBoundsSteps)) {
			const cedar::Rect box = cedar::computeBounds(figureFrame(*cycle, step));
			if (cycle->bounds.width <= 0.0F) {
				cycle->bounds = box;
				continue;
			}
			const float left = std::min(cycle->bounds.x, box.x);
			const float top = std::min(cycle->bounds.y, box.y);
			const float right = std::max(cycle->bounds.x + cycle->bounds.width, box.x + box.width);
			const float bottom = std::max(cycle->bounds.y + cycle->bounds.height, box.y + box.height);
			cycle->bounds = {left, top, right - left, bottom - top};
		}
		const float roomX = cycle->bounds.width * (kFitMargin - 1.0F) * 0.5F;
		const float roomY = cycle->bounds.height * (kFitMargin - 1.0F) * 0.5F;
		cycle->bounds = {cycle->bounds.x - roomX, cycle->bounds.y - roomY, cycle->bounds.width * kFitMargin, cycle->bounds.height * kFitMargin};
		return cycle.get();
	}

	void AssetThumbnail::drawFigure(FigureCycle& drawn) {
		// The collider overlay places itself by the same fit.
		sourceBounds = drawn.bounds;
		if (sourceBounds.width <= 0.0F || sourceBounds.height <= 0.0F) {
			return;
		}
		const size_t step = static_cast<size_t>(sweepPhase(drawn.clip->period) * static_cast<float>(drawn.frames.size())) % drawn.frames.size();
		const cedar::TessellatedMesh& frame = figureFrame(drawn, step);
		if (frame.indices.empty()) {
			return;
		}
		thread_local std::vector<cedar::Vec2>  placed;
		thread_local std::vector<cedar::Color> faded;
		placed.clear();
		placed.reserve(frame.vertices.size());
		for (const cedar::Vec2& vertex : frame.vertices) {
			placed.push_back(meshToLocal({vertex.x, vertex.y}));
		}
		faded.assign(frame.colors.begin(), frame.colors.end());
		for (cedar::Color& color : faded) {
			color.a *= opacity();
		}
		cedar::Primitives::drawTriangles({
			.vertices = placed.data(),
			.indices = frame.indices.data(),
			.vertexCount = placed.size(),
			.indexCount = frame.indices.size(),
			.color = cedar::Color(0.7F, 0.7F, 0.7F, opacity()),
			.colors = faded.data(),
			.key = drawKey(),
		});
	}

	void AssetThumbnail::setMark(std::string kind) {
		if (kind != markKind) {
			markKind = std::move(kind);
			dirty = true;
		}
	}

	void AssetThumbnail::setAsset(std::string name, uint32_t assetSeed) {
		if (name != defName || assetSeed != seed) {
			defName = std::move(name);
			seed = assetSeed;
			dirty = true;
		}
	}

	bool AssetThumbnail::ensureMesh() {
		// Refetch when dirty, resized, rescaled, or after a reload cleared the cache, which means the art may
		// have changed. A rescale redraws the picture at the new density from the same mesh, unless the mesh is a
		// ground tile's, which is built at the density it lands at.
		const cedar::Vec2 size = getSize();
		const float			   scale = pixelScale();
		MeshCache&			   cache = meshCache();
		if (!dirty && cacheGen == cache.generation && fetchedSize.x == size.x && fetchedSize.y == size.y && fetchedScale == scale) {
			return false;
		}
		dirty = false;
		cacheGen = cache.generation;
		fetchedSize = size;
		fetchedScale = scale;
		mesh.reset();
		repeat = 1;
		sourceBounds = {0.0F, 0.0F, 0.0F, 0.0F};
		targetRect = {0.0F, 0.0F, size.x, size.y};
		clip.reset();
		if (defName.empty() || size.x <= 0.0F || size.y <= 0.0F) {
			return true;
		}
		// A tiled ground tile fits its centre tile; render() repeats it around that one.
		const assets::AssetDefinition* def = assets::AssetRegistry::Get().getDefinition(defName);
		const bool					   ground = def != nullptr && def->role == assets::AssetRole::Ground;
		repeat = ground ? tiles : 1;
		if (repeat > 1) {
			const float cell = std::min(size.x, size.y) / static_cast<float>(repeat);
			const float mid = static_cast<float>(repeat / 2);
			targetRect = {
				((size.x - (cell * static_cast<float>(repeat))) * 0.5F) + (mid * cell),
				((size.y - (cell * static_cast<float>(repeat))) * 0.5F) + (mid * cell),
				cell,
				cell
			};
		}
		const std::string key = defName + "@" + std::to_string(static_cast<int>(size.x)) + "x" + std::to_string(static_cast<int>(size.y)) +
								"#" + std::to_string(seed) + "*" + std::to_string(repeat) + (ground ? "/" + std::to_string(scale) : "") + "!" + markKind;
		auto it = cache.entries.find(key);
		if (it == cache.entries.end()) {
			assets::PreparedAsset prepared = assets::prepareAsset(defName, targetRect, seed, scale, markKind);
			auto				  built = std::make_shared<ThumbnailMesh>();
			built->meshes = std::move(prepared.meshes);
			built->sourceBounds = prepared.sourceBounds;
			built->clip = prepared.clip;
			const size_t bytes = meshBytes(*built);
			it = cache.entries.emplace(key, CacheEntry{.mesh = std::move(built), .bytes = bytes}).first;
			cache.bytes += bytes;
		}
		it->second.lastFetch = ++cache.fetches;
		mesh = it->second.mesh;
		sourceBounds = mesh->sourceBounds;
		clip = mesh->clip;
		trimMeshCache(key);
		return true;
	}

	const assets::MotionClip* AssetThumbnail::motionClip() const {
		if (!animated || sourceBounds.width <= 0.0F || sourceBounds.height <= 0.0F) {
			return nullptr;
		}
		const assets::MotionDef* motion = assets::AssetRegistry::Get().getMotion(defName);
		if (motion == nullptr || motion->clips.empty()) {
			return nullptr;
		}
		// A facing sprite's def is named for its side ("RedDeer_left"), which is the side its clips are written for.
		const std::size_t		  side = defName.rfind('_');
		const std::string_view	  variant = side == std::string::npos ? std::string_view{} : std::string_view(defName).substr(side);
		const assets::MotionClip* picked = motion->findClip(clipName, variant);
		const assets::MotionClip* chosen = picked != nullptr ? picked : &motion->clips.front();
		return chosen->drivers.empty() ? nullptr : chosen;
	}

	// Replays fitToRect (see cedar::fitToRect): scale to fit the source bounds into this box
	// preserving aspect, and centre.
	cedar::Vec2 AssetThumbnail::meshToLocal(const glm::vec2& point) const {
		const cedar::Rect& src = sourceBounds;
		const cedar::Rect& dst = targetRect;
		// Degenerate source: fitToRect leaves verts untransformed, so the overlay must too.
		if (src.width <= 0.0F || src.height <= 0.0F) {
			return {point.x, point.y};
		}
		const float scale = std::min(dst.width / src.width, dst.height / src.height);
		const float srcCenterX = src.x + (src.width * 0.5F);
		const float srcCenterY = src.y + (src.height * 0.5F);
		return {
			dst.x + (dst.width * 0.5F) + ((point.x - srcCenterX) * scale), dst.y + (dst.height * 0.5F) + ((point.y - srcCenterY) * scale)
		};
	}

	void AssetThumbnail::render() {
		if (ensureMesh()) {
			pictureStale = true;
			cycle.reset();
		}
		if (FigureCycle* figure = figureCycle()) {
			drawFigure(*figure);
		} else if (mesh != nullptr && !mesh->meshes.empty()) {
			if (const assets::MotionClip* motion = motionClip()) {
				// Sweep the clip's phase over time, posing the part vertex ranges in the fitted preview space.
				std::unordered_map<std::string, assets::PartTransform> xforms;
				assets::evaluateClip(*motion, sweepPhase(motion->timed() ? motion->period : 0.0F), xforms);
				drawMeshes(xforms, opacity(), drawKey());
			} else {
				if (pictureStale) {
					requestUpdate(); // the old picture, if any, stands in until update() draws the new one
				}
				drawPicture();
			}
		}
		if (collider) {
			drawCollider();
		}
	}

	void AssetThumbnail::update(float /*dt*/) {
		refreshPicture();
	}

	void AssetThumbnail::refreshPicture() {
		if (ensureMesh()) {
			pictureStale = true;
			cycle.reset();
		}
		if (!pictureStale || mesh == nullptr || mesh->meshes.empty() || motionClip() != nullptr || figureCycle() != nullptr) {
			return;
		}
		pictureStale = false;
		if (coordinateSystem == nullptr) {
			// The pass couldn't put the screen's projection back without it.
			LOG_ERROR(Engine, "AssetThumbnail: %s has no coordinate system to draw its picture with", defName.c_str());
			return;
		}
		// A ground tile's copies are one clipped square, so the picture is that square; anything else is the box.
		const cedar::Rect region = clip.value_or(cedar::Rect{0.0F, 0.0F, fetchedSize.x, fetchedSize.y});
		const int			   width = std::max(1, static_cast<int>(std::lround(region.width * fetchedScale)));
		const int			   height = std::max(1, static_cast<int>(std::lround(region.height * fetchedScale)));
		if (!picture.isValid() || picture.width() != width || picture.height() != height) {
			picture = cedar::RenderTarget::create(width, height);
			if (!picture.isValid()) {
				LOG_ERROR(Engine, "AssetThumbnail: could not create a %dx%d render target for %s", width, height, defName.c_str());
				return;
			}
		}

		const worldview::ScreenStateGuard guard(coordinateSystem);
		picture.begin();
		// The screen-space fallback projection (no coordinate system) matches the target exactly. After
		// begin(), so the size is the target's, not remembered as the backbuffer's.
		cedar::Primitives::setCoordinateSystem(nullptr);
		cedar::Primitives::setViewport(width, height);
		cedar::Primitives::clear(cedar::Color(0.0F, 0.0F, 0.0F, 0.0F));
		cedar::Primitives::beginFrame();
		cedar::Mat4 toPixels = glm::scale(
			cedar::Mat4(1.0F), glm::vec3(static_cast<float>(width) / region.width, static_cast<float>(height) / region.height, 1.0F)
		);
		toPixels = glm::translate(toPixels, glm::vec3(-region.x, -region.y, 0.0F));
		cedar::Primitives::PushTransform(toPixels);
		if (clip.has_value()) {
			cedar::Primitives::pushClip(*clip); // the art crossing the square's edges shows only where the wrap put it
		}
		drawMeshes({}, 1.0F, 0);
		if (clip.has_value()) {
			cedar::Primitives::popClip();
		}
		cedar::Primitives::PopTransform();
		cedar::Primitives::endFrame();
		picture.end();
	}

	void AssetThumbnail::drawMeshes(const std::unordered_map<std::string, assets::PartTransform>& xforms, float fade, int32_t key) {
		for (const cedar::TessellatedMesh& part : mesh->meshes) {
			drawMesh(part, xforms, sourceBounds, targetRect, fade, key);
		}
	}

	// The picture over its region, or a ground tile's tiles x tiles copies edge to edge around the centre one.
	void AssetThumbnail::drawPicture() {
		if (!picture.isValid()) {
			return;
		}
		const cedar::Rect region = clip.value_or(cedar::Rect{0.0F, 0.0F, fetchedSize.x, fetchedSize.y});
		const int			   copies = clip.has_value() ? repeat : 1;
		const int			   mid = copies / 2;
		for (int row = 0; row < copies; ++row) {
			for (int col = 0; col < copies; ++col) {
				cedar::Primitives::drawImage({
					.texture = picture.texture(),
					.bounds =
						{region.x + (static_cast<float>(col - mid) * region.width),
						 region.y + (static_cast<float>(row - mid) * region.height),
						 region.width,
						 region.height},
					.uvMin = {0.0F, 1.0F}, // a target holds its bottom row at row 0
					.uvMax = {1.0F, 0.0F},
					.tint = cedar::Color(1.0F, 1.0F, 1.0F, opacity()),
					.id = "am_thumbnail",
					.key = drawKey(),
				});
			}
		}
	}

	// The asset's collision shape over the art, re-resolved from the name each frame, since a reload
	// clears the registry and a stored definition would dangle.
	void AssetThumbnail::drawCollider() {
		const assets::AssetDefinition* def = assets::AssetRegistry::Get().getDefinition(defName);
		if (def == nullptr) {
			return;
		}
		const assets::CollisionShape& collision = def->collisionFor(0);
		if (!collision.blocks()) {
			cedar::Color faint = getContext()->getTheme().get(theme::tokens::theme::color::textFaint);
			faint.a *= opacity();
			cedar::Primitives::drawText({
				.text = "no collider",
				.position = {8.0F, 8.0F},
				.scale = 12.0F / 16.0F,
				.color = faint,
				.id = "am_no_collider",
				.key = drawKey(),
			});
			return;
		}
		if (mesh == nullptr || mesh->meshes.empty()) {
			return;
		}
		// The collider is in the def's pivot frame, the frame the mesh is in.
		std::vector<glm::vec2> points;
		if (collision.type == assets::CollisionShapeType::Rect) {
			const std::array<glm::vec2, 4> corners = collision.rectCornersLocal();
			points.assign(corners.begin(), corners.end());
		} else {
			points = collision.pointsMeters;
		}
		if (points.size() < 2) {
			return;
		}
		const cedar::Color outline{0.0F, 1.0F, 1.0F, opacity()}; // bright cyan, high contrast on art
		for (std::size_t i = 0; i < points.size(); ++i) {
			const glm::vec2& a = points[i];
			const glm::vec2& b = points[(i + 1) % points.size()];
			cedar::Primitives::drawLine({
				.start = meshToLocal(a),
				.end = meshToLocal(b),
				.style = {.color = outline, .width = 2.0F},
				.id = "am_collision_edge",
				.key = drawKey(),
			});
		}
	}

} // namespace asset_manager
