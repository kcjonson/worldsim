#include "world/rendering/WallViews.h"

#include <assets/ConstructionRegistry.h>
#include <assets/DetailLevels.h>
#include <cedar/graphics/Rect.h>
#include <cedar/primitives/Primitives.h>
#include <cedar/utils/Log.h>
#include <utils/WorldHash.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <string>

namespace worldview {

	namespace {

		cedar::Color colorOf(const assets::StyleColor& color) {
			return {color.r, color.g, color.b, color.a};
		}

		/// A wall material's colour, its wall palette's front entry, or `fallback` without one.
		cedar::Color materialColor(const std::string& name, const assets::StyleColor& fallback) {
			const assets::MaterialDef* material = assets::ConstructionRegistry::Get().getMaterial(name);
			if (material != nullptr && !material->wallPattern.palette.empty()) {
				const auto& color = material->wallPattern.palette.front();
				return {static_cast<float>(color.r) / 255.0F, static_cast<float>(color.g) / 255.0F, static_cast<float>(color.b) / 255.0F, 1.0F};
			}
			return colorOf(fallback);
		}

		std::uint64_t hashFloat(std::uint64_t hash, float value) {
			std::uint32_t bits = 0;
			std::memcpy(&bits, &value, sizeof(bits));
			return foundation::hashCombine(hash, bits);
		}

		/// A level's view, on a builder thread: the graph's snapshot at the level's own density.
		std::optional<WallView> buildLevel(const WallViewKey& key) {
			WallBuild build = *key.snapshot;
			build.pixelsPerMeter = key.pixelsPerMeter;
			return buildWallView(build);
		}

	} // namespace

	std::size_t WallViewKey::Hash::operator()(const WallViewKey& key) const noexcept {
		return static_cast<std::size_t>(foundation::hashCombine(foundation::hashCombine(key.graph, key.viewKey), key.level));
	}

	WallViews::WallViews()
		: builder(buildLevel) {}

	WallViews::WallViews(std::uint32_t chunkVertexBudget, std::uint32_t chunkVertexLimit)
		: chunkVertexBudget(chunkVertexBudget),
		  chunkVertexLimit(chunkVertexLimit),
		  builder(buildLevel) {
		assert(chunkVertexLimit <= kWallChunkVertexLimit);
	}

	WallViews::Graph* WallViews::graphOf(std::uint64_t serial) {
		const auto found = graphBySerial.find(serial);
		return found != graphBySerial.end() ? &graphs[found->second] : nullptr;
	}

	void WallViews::sync(const WallViewsSync& input) {
		const float heightMeters = assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
		const float nextLift = wallLiftFor(input.look, input.config);
		// The look sets the lift and where an opening's notch stops (section 5.5), so a view follows both.
		const bool sameLook = input.look == look;
		look = input.look;
		// Section 9: at rest nothing here runs.
		if (input.world.version() == shapesVersion && input.viewRevision == shapesViewRevision && input.renderingRevision == keysRenderingRevision &&
			nextLift == lift && sameLook && heightMeters == keysHeightMeters) {
			return;
		}
		lift = nextLift;
		keysRenderingRevision = input.renderingRevision;
		keysHeightMeters = heightMeters;
		// The level list may have moved, and with it which level is the reference: the next draw walks them all.
		nextReleaseFrame = 0;

		if (input.world.version() != shapesVersion || input.viewRevision != shapesViewRevision) {
			levels = input.config.walls.detailLevels;
			assert(!levels.empty() && levels.size() <= assets::kMaxDetailLevels);
			referenceLevel = assets::referenceDetailLevel(levels);
			std::vector<construction::WallGraphShape> shapes = construction::wallGraphShapes(input.world, input.config.walls.taperFraction);
			std::unordered_multimap<std::uint64_t, std::size_t> previous;
			for (std::size_t index = 0; index < graphs.size(); ++index) {
				previous.emplace(graphs[index].shape.shapeHash, index);
			}
			std::vector<Graph> next;
			next.reserve(shapes.size());
			for (construction::WallGraphShape& shape : shapes) {
				if (!shape.accepted()) {
					continue; // the committed pass draws its centrelines
				}
				const auto found = previous.find(shape.shapeHash);
				if (found != previous.end()) {
					next.push_back(std::move(graphs[found->second]));
					previous.erase(found);
				} else {
					next.emplace_back();
					next.back().serial = nextSerial++;
				}
				Graph& graph = next.back();
				graph.shape = std::move(shape);
				// This slice draws a built wall at its full height and every other wall flat (section 14.4).
				graph.steps.assign(graph.shape.segments.size(), 0);
				for (std::size_t segment = 0; segment < graph.steps.size(); ++segment) {
					graph.steps[segment] = graph.shape.built[segment] != 0U ? 1 : 0;
				}
			}
			graphs = std::move(next); // a graph gone releases its meshes here
			graphBySerial.clear();
			for (std::size_t index = 0; index < graphs.size(); ++index) {
				graphBySerial.emplace(graphs[index].serial, index);
			}
			shapesVersion = input.world.version();
			shapesViewRevision = input.viewRevision;
		}

		for (Graph& graph : graphs) {
			++keyComputations;
			std::uint64_t base = foundation::hashCombine(foundation::kFnvOffset, graph.shape.shapeHash);
			base = foundation::hashBytes(graph.steps.data(), graph.steps.size() * sizeof(std::uint16_t), base);
			base = hashFloat(base, lift);
			base = foundation::hashCombine(base, static_cast<std::uint64_t>(look));
			base = hashFloat(base, heightMeters);
			bool moved = false;
			for (std::size_t level = 0; level < assets::kMaxDetailLevels; ++level) {
				const bool			listed = level < levels.size();
				const std::uint64_t form = listed ? hashFloat(base, levels[level]) : 0;
				const std::uint64_t key =
					listed ? foundation::hashCombine(foundation::hashCombine(form, input.viewRevision), input.renderingRevision) : 0;
				if (form != graph.formKeys[level]) {
					// Its meshes are another wall's shape. The reference level's stay until the view built below takes
					// their place at the next draw; another level's go, and the reference level draws.
					LevelView& levelView = graph.levelViews[level];
					std::vector<cedar::InstancedMeshHandle> kept;
					if (level == referenceLevel) {
						kept = std::move(levelView.handles);
					}
					levelView = LevelView{};
					levelView.handles = std::move(kept);
				}
				moved = moved || key != graph.viewKeys[level];
				graph.formKeys[level] = form;
				graph.viewKeys[level] = key;
			}
			if (moved) {
				graph.regions = construction::wallRegions(graph.shape, graph.steps);
				buildView(graph, input);
			}
		}

		std::vector<construction::SegmentId> segments;
		for (const Graph& graph : graphs) {
			if (!graph.view.error.empty()) {
				segments.insert(segments.end(), graph.shape.segments.begin(), graph.shape.segments.end());
			}
		}
		std::sort(segments.begin(), segments.end());
		undrawable = std::move(segments);
	}

	void WallViews::buildView(Graph& graph, const WallViewsSync& input) {
		const assets::ConstructionRegistry& registry = assets::ConstructionRegistry::Get();
		const assets::RenderingConfig&		rendering = registry.rendering();

		WallBuild build;
		build.shape = graph.shape;
		build.regions = graph.regions;
		build.config = input.config;
		build.look = look;
		build.wallLift = lift;
		build.pixelsPerMeter = levels[referenceLevel];
		build.wallHeightMeters = registry.constraints().wallHeightMeters;
		build.fullHeightSteps = 1;
		build.chunkVertexBudget = chunkVertexBudget;
		build.chunkVertexLimit = chunkVertexLimit;
		build.openingStyle = rendering.opening;
		build.blueprintLineColor = {
			rendering.wall.outlineColor.r, rendering.wall.outlineColor.g, rendering.wall.outlineColor.b, rendering.wall.outlineAlphaMin
		};
		build.blueprintLineWidthPixels = rendering.wall.outlineWidthBlueprint;
		for (const construction::SegmentId id : graph.shape.segments) {
			const construction::WallSegment* segment = input.world.getSegment(id);
			build.segmentColors.push_back(materialColor(segment != nullptr ? segment->material : std::string(), rendering.wall.fallbackColor));
		}
		for (const construction::WallNotchSpec& notch : graph.shape.notches) {
			WallOpeningLook				  look;
			const construction::Opening*  opening = input.world.getOpening(notch.opening);
			const assets::OpeningTypeDef* type = opening != nullptr ? registry.getOpeningType(opening->type) : nullptr;
			look.window = !notch.door;
			look.color = materialColor(type != nullptr ? type->material : std::string(), rendering.opening.doorFallbackColor);
			build.openings.push_back(look);
		}

		graph.view = buildWallView(build);
		++builds;
		if (!graph.view.error.empty()) {
			LOG_WARNING(Engine, "%s", graph.view.error.c_str());
		}
		if (!graph.view.warning.empty()) {
			LOG_WARNING(Engine, "%s", graph.view.warning.c_str());
		}
		graph.viewRevision = input.viewRevision;
		graph.renderingRevision = input.renderingRevision;
		if (graph.view.chunks.empty()) {
			// Nothing replaces the old views' meshes, so they go now, at every level.
			for (LevelView& levelView : graph.levelViews) {
				levelView = LevelView{};
			}
		}
		const float wallHeightMeters = build.wallHeightMeters;
		graph.snapshot = std::make_shared<const WallBuild>(std::move(build));

		// Strokes are widest in metres at the coarsest level, and the box holds every level's view.
		const float reach = wallStrokeReachMeters(input.config, levels.front());
		float		minX = std::numeric_limits<float>::max();
		float		minY = std::numeric_limits<float>::max();
		float		maxX = std::numeric_limits<float>::lowest();
		float		maxY = std::numeric_limits<float>::lowest();
		for (const geometry::OutlineEdge& edge : graph.shape.footprint) {
			const auto x = static_cast<float>(static_cast<double>(edge.from.x) * 0.001);
			const auto y = static_cast<float>(static_cast<double>(edge.from.y) * 0.001);
			minX = std::min(minX, x);
			maxX = std::max(maxX, x);
			minY = std::min(minY, y);
			maxY = std::max(maxY, y);
		}
		graph.minX = minX - reach;
		graph.maxX = maxX + reach;
		graph.minY = minY - reach - lift * wallHeightMeters;
		graph.maxY = maxY + reach;
	}

	void WallViews::collectFinished() {
		for (LevelBuilder<WallViewKey, WallView>::Finished& done : builder.takeFinished()) {
			Graph* graph = graphOf(done.key.graph);
			if (graph == nullptr || graph->viewKeys[done.key.level] != done.key.viewKey) {
				continue; // the graph went, or was keyed anew while this built; wanted again, it is asked for again
			}
			LevelView& levelView = graph->levelViews[done.key.level];
			if (!done.result.has_value() || !done.result->error.empty() || done.result->chunks.empty()) {
				// A build that threw, the builder logged. The nearest level draws while this key stands, and a view the
				// level kept from an older config goes: nothing will take its place.
				if (done.result.has_value() && !done.result->error.empty()) {
					LOG_WARNING(Engine, "At %g px a metre: %s", static_cast<double>(done.key.pixelsPerMeter), done.result->error.c_str());
				}
				levelView.failedKey = done.key.viewKey;
				levelView.handles.clear();
				levelView.residentKey = 0;
				continue;
			}
			++levelBuilds;
			levelView.built = std::move(done.result);
			levelView.builtKey = done.key.viewKey;
			uploadQueue.push_back({.graph = done.key.graph, .level = done.key.level});
		}
	}

	void WallViews::uploadWaiting(UploadBudget& uploads) {
		while (!uploadQueue.empty()) {
			const Waiting next = uploadQueue.front();
			Graph*		  graph = graphOf(next.graph);
			LevelView*	  levelView = graph != nullptr ? &graph->levelViews[next.level] : nullptr;
			if (levelView == nullptr || !levelView->built.has_value() || levelView->builtKey != graph->viewKeys[next.level]) {
				// The graph went, or was keyed anew while the view waited; a view keyed since has its own place in the queue.
				if (levelView != nullptr && levelView->builtKey != graph->viewKeys[next.level]) {
					levelView->built.reset();
				}
				uploadQueue.pop_front();
				continue;
			}
			if (!uploads.take(levelView->built->vertexCount)) {
				break;
			}
			uploadQueue.pop_front();
			std::vector<cedar::InstancedMeshHandle> handles;
			for (const WallViewChunk& chunk : levelView->built->chunks) {
				handles.push_back(cedar::Primitives::uploadInstancedMesh(chunk.mesh, 1));
			}
			levelView->handles = std::move(handles); // a view under an older config goes as this one takes its place
			levelView->residentKey = levelView->builtKey;
			levelView->lastDrawnFrame = frame;
			levelView->built.reset();
			nextReleaseFrame = std::min(nextReleaseFrame, frame + kEvictAfterFrames + 1);
		}
	}

	void WallViews::wantLevel(Graph& graph, std::uint8_t level) {
		const LevelView&	levelView = graph.levelViews[level];
		const std::uint64_t key = graph.viewKeys[level];
		if (levelView.residentKey == key || levelView.failedKey == key || (levelView.built.has_value() && levelView.builtKey == key)) {
			return;
		}
		builder.want({.graph = graph.serial, .viewKey = key, .level = level, .pixelsPerMeter = levels[level], .snapshot = graph.snapshot});
	}

	void WallViews::releaseUndrawn() {
		// Nothing can be due before the frame the last walk, or an upload since, set.
		if (frame < nextReleaseFrame) {
			return;
		}
		nextReleaseFrame = std::numeric_limits<std::uint64_t>::max();
		for (Graph& graph : graphs) {
			for (std::size_t level = 0; level < levels.size(); ++level) {
				LevelView& levelView = graph.levelViews[level];
				if (level == referenceLevel || levelView.handles.empty()) {
					continue;
				}
				if (frame - levelView.lastDrawnFrame > kEvictAfterFrames) {
					levelView.handles.clear();
					levelView.residentKey = 0;
				} else {
					nextReleaseFrame = std::min(nextReleaseFrame, levelView.lastDrawnFrame + kEvictAfterFrames + 1);
				}
			}
		}
	}

	void WallViews::draw(const WallViewsDraw& input) {
		++frame;
		chunksDrawn = 0;
		levelsAwaited = 0;
		// What the builder finished goes up first, so a level ready by this frame draws in it.
		collectFinished();
		uploadWaiting(input.uploads);

		cameraLevel = assets::detailLevelFor(levels, input.pixelsPerMeter * input.camera.zoom());
		const cedar::Rect visible = input.camera.getVisibleRect(input.viewportWidth, input.viewportHeight, input.pixelsPerMeter);
		const cedar::Primitives::WorldCamera camera{
			.position = {input.camera.position().x, input.camera.position().y},
			.zoom = input.camera.zoom(),
			.pixelsPerMeter = input.pixelsPerMeter,
		};
		for (Graph& graph : graphs) {
			if (graph.view.chunks.empty()) {
				continue;
			}
			if (graph.maxX < visible.x || graph.minX > visible.x + visible.width || graph.maxY < visible.y || graph.minY > visible.y + visible.height) {
				continue;
			}
			// The reference level is on the GPU before anything of the graph draws, outside the budget, so a wall is in
			// every frame from the one it is built in.
			LevelView& reference = graph.levelViews[referenceLevel];
			if (reference.residentKey != graph.viewKeys[referenceLevel]) {
				std::vector<cedar::InstancedMeshHandle> handles;
				for (const WallViewChunk& chunk : graph.view.chunks) {
					handles.push_back(cedar::Primitives::uploadInstancedMesh(chunk.mesh, 1));
				}
				reference.handles = std::move(handles); // the old view's meshes are released as the new one takes their place
				reference.residentKey = graph.viewKeys[referenceLevel];
			}
			if (cameraLevel != referenceLevel) {
				wantLevel(graph, cameraLevel);
				const LevelView& wanted = graph.levelViews[cameraLevel];
				const std::uint64_t key = graph.viewKeys[cameraLevel];
				levelsAwaited += wanted.residentKey != key && wanted.failedKey != key ? 1U : 0U;
			}
			// One level draws: the camera's, or until that is uploaded the nearest that is, the finer of two as near.
			std::uint8_t ready = 0;
			for (std::size_t level = 0; level < levels.size(); ++level) {
				ready = static_cast<std::uint8_t>(ready | (graph.levelViews[level].handles.empty() ? 0U : 1U << level));
			}
			graph.drawnLevel = assets::nearestReadyLevel(ready, cameraLevel).value_or(referenceLevel);
			LevelView& drawn = graph.levelViews[graph.drawnLevel];
			drawn.lastDrawnFrame = frame;
			const cedar::InstanceData instance(
				{static_cast<float>(static_cast<double>(graph.shape.origin.x) * 0.001), static_cast<float>(static_cast<double>(graph.shape.origin.y) * 0.001)},
				0.0F,
				1.0F,
				cedar::Color{1.0F, 1.0F, 1.0F, 1.0F}
			);
			for (const cedar::InstancedMeshHandle& handle : drawn.handles) {
				if (handle.isValid()) {
					cedar::Primitives::drawInstanced(handle, &instance, 1, camera);
					++chunksDrawn;
				}
			}
		}
		builder.endFrame();
		releaseUndrawn();
	}

	WallViewsReport WallViews::report() const {
		WallViewsReport report;
		report.look = look;
		report.lift = lift;
		report.chunksDrawn = chunksDrawn;
		report.viewBuilds = builds;
		report.levelBuilds = levelBuilds;
		report.viewKeys = keyComputations;
		report.pending = levelsAwaited;
		report.level = cameraLevel < levels.size() ? levels[cameraLevel] : 0.0F;
		for (const float density : levels) {
			report.levels.push_back({.pixelsPerMeter = density, .viewsResident = 0});
		}
		for (const Graph& graph : graphs) {
			std::size_t resident = 0;
			for (std::size_t level = 0; level < levels.size(); ++level) {
				if (!graph.levelViews[level].handles.empty()) {
					++resident;
					++report.levels[level].viewsResident;
				}
			}
			const std::uint8_t level = graph.levelViews[graph.drawnLevel].handles.empty() ? referenceLevel : graph.drawnLevel;
			const std::size_t  drawnChunks = graph.levelViews[level].handles.size();
			report.graphs.push_back({
				.segments = graph.shape.segments.size(),
				.chunks = drawnChunks != 0 ? drawnChunks : graph.view.chunks.size(),
				.strips = 0,
				.regions = graph.regions.size(),
				.level = level < levels.size() ? levels[level] : 0.0F,
				.viewsResident = resident,
			});
		}
		return report;
	}

	std::vector<const WallView*> WallViews::views() const {
		std::vector<const WallView*> out;
		for (const Graph& graph : graphs) {
			out.push_back(&graph.view);
		}
		return out;
	}

	std::vector<std::pair<std::uint64_t, std::uint64_t>> WallViews::viewRevisions() const {
		std::vector<std::pair<std::uint64_t, std::uint64_t>> out;
		for (const Graph& graph : graphs) {
			out.emplace_back(graph.viewRevision, graph.renderingRevision);
		}
		return out;
	}

} // namespace worldview
