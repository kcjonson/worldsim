#include "world/rendering/WallViews.h"

#include <assets/ConstructionRegistry.h>
#include <assets/DetailLevels.h>
#include <graphics/Rect.h>
#include <primitives/Primitives.h>
#include <utils/Log.h>
#include <utils/WorldHash.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <set>
#include <string>
#include <unordered_map>

namespace worldview {

	namespace {

		Foundation::Color colorOf(const assets::StyleColor& color) {
			return {color.r, color.g, color.b, color.a};
		}

		/// A material's colour, its palette's front entry, or `fallback` without one.
		Foundation::Color materialColor(const std::string& name, const assets::StyleColor& fallback) {
			const assets::MaterialDef* material = assets::ConstructionRegistry::Get().getMaterial(name);
			if (material != nullptr && !material->pattern.palette.empty()) {
				const auto& color = material->pattern.palette.front();
				return {static_cast<float>(color.r) / 255.0F, static_cast<float>(color.g) / 255.0F, static_cast<float>(color.b) / 255.0F, 1.0F};
			}
			return colorOf(fallback);
		}

		std::uint64_t hashFloat(std::uint64_t hash, float value) {
			std::uint32_t bits = 0;
			std::memcpy(&bits, &value, sizeof(bits));
			return foundation::hashCombine(hash, bits);
		}

	} // namespace

	void WallViews::sync(const WallViewsSync& input) {
		const float heightMeters = assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
		const float nextLift = wallLiftFor(input.look, input.config);
		look = input.look;
		// Section 9: at rest nothing here runs.
		if (input.world.version() == shapesVersion && input.viewRevision == shapesViewRevision && input.renderingRevision == keysRenderingRevision &&
			nextLift == lift && heightMeters == keysHeightMeters) {
			return;
		}
		lift = nextLift;
		keysRenderingRevision = input.renderingRevision;
		keysHeightMeters = heightMeters;

		if (input.world.version() != shapesVersion || input.viewRevision != shapesViewRevision) {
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
			shapesVersion = input.world.version();
			shapesViewRevision = input.viewRevision;
		}

		for (Graph& graph : graphs) {
			++keyComputations;
			std::uint64_t key = foundation::hashCombine(foundation::kFnvOffset, graph.shape.shapeHash);
			key = foundation::hashBytes(graph.steps.data(), graph.steps.size() * sizeof(std::uint16_t), key);
			key = hashFloat(key, lift);
			key = hashFloat(key, heightMeters);
			key = hashFloat(key, assets::kReferencePixelsPerMeter);
			key = foundation::hashCombine(key, input.viewRevision);
			key = foundation::hashCombine(key, input.renderingRevision);
			if (key != graph.viewKey) {
				graph.regions = construction::wallRegions(graph.shape, graph.steps);
				buildView(graph, input, key);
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

	void WallViews::buildView(Graph& graph, const WallViewsSync& input, std::uint64_t viewKey) {
		const assets::ConstructionRegistry& registry = assets::ConstructionRegistry::Get();
		const assets::RenderingConfig&		rendering = registry.rendering();

		WallBuild build;
		build.shape = graph.shape;
		build.regions = graph.regions;
		build.config = input.config;
		build.wallLift = lift;
		build.pixelsPerMeter = assets::kReferencePixelsPerMeter;
		build.wallHeightMeters = registry.constraints().wallHeightMeters;
		build.fullHeightSteps = 1;
		build.chunkVertexBudget = chunkVertexBudget;
		build.chunkVertexLimit = chunkVertexLimit;
		build.openingStyle = rendering.opening;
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
		graph.viewKey = viewKey;
		graph.viewRevision = input.viewRevision;
		graph.renderingRevision = input.renderingRevision;
		graph.resident = false;
		if (graph.view.chunks.empty()) {
			graph.handles.clear(); // nothing replaces the old view's meshes, so they go now
		}

		const float reach = wallStrokeReachMeters(input.config, build.pixelsPerMeter);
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
		graph.minY = minY - reach - lift * build.wallHeightMeters;
		graph.maxY = maxY + reach;
	}

	void WallViews::draw(const WallViewsDraw& input) {
		chunksDrawn = 0;
		const Foundation::Rect visible = input.camera.getVisibleRect(input.viewportWidth, input.viewportHeight, input.pixelsPerMeter);
		const Renderer::Primitives::WorldCamera camera{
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
			if (!graph.resident) {
				std::vector<Renderer::InstancedMeshHandle> handles;
				for (const WallViewChunk& chunk : graph.view.chunks) {
					handles.push_back(Renderer::Primitives::uploadInstancedMesh(chunk.mesh, 1));
				}
				graph.handles = std::move(handles); // the old view's meshes are released as the new one takes their place
				graph.resident = true;
			}
			const Renderer::InstanceData instance(
				{static_cast<float>(static_cast<double>(graph.shape.origin.x) * 0.001), static_cast<float>(static_cast<double>(graph.shape.origin.y) * 0.001)},
				0.0F,
				1.0F,
				Foundation::Color{1.0F, 1.0F, 1.0F, 1.0F}
			);
			for (const Renderer::InstancedMeshHandle& handle : graph.handles) {
				if (handle.isValid()) {
					Renderer::Primitives::drawInstanced(handle, &instance, 1, camera);
					++chunksDrawn;
				}
			}
		}
	}

	WallViewsReport WallViews::report() const {
		WallViewsReport report;
		report.look = look;
		report.lift = lift;
		report.chunksDrawn = chunksDrawn;
		report.viewBuilds = builds;
		report.viewKeys = keyComputations;
		for (const Graph& graph : graphs) {
			report.graphs.push_back({
				.segments = graph.shape.segments.size(),
				.chunks = graph.view.chunks.size(),
				.strips = 0,
				.regions = graph.regions.size(),
				.level = assets::kReferencePixelsPerMeter,
				.viewsResident = graph.resident ? std::size_t{1} : std::size_t{0},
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
