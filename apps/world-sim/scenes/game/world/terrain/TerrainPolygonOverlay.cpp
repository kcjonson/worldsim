#include "TerrainPolygonOverlay.h"

#include <assets/placement/RenderFrame.h>
#include <cedar/primitives/Primitives.h>
#include <world/coordinates/WorldGrid.h>

#include <algorithm>
#include <span>
#include <string>

namespace world_sim {

	namespace {
		constexpr cedar::Color kShore{0.2F, 0.9F, 0.95F, 0.85F};		  // cyan
		constexpr cedar::Color kWadedShore{0.2F, 0.9F, 0.95F, 0.35F};
		constexpr cedar::Color kCoveredBorder{0.95F, 0.2F, 0.9F, 0.85F}; // magenta
		constexpr cedar::Color kChunkOutline{1.0F, 1.0F, 1.0F, 0.18F};	  // faint white

		constexpr int kZChunkOutline = 40;
		constexpr int kZShore = 42;
		constexpr int kZDot = 46;
	} // namespace

	TerrainPolygonOverlay::TerrainPolygonOverlay(const Args& args)
		: camera(args.camera),
		  ground(args.ground) {}

	void TerrainPolygonOverlay::render(int viewportW, int viewportH) {
		if (!active || camera == nullptr || ground == nullptr) {
			return;
		}

		const assets::RenderFrame	 frame(*camera, viewportW, viewportH, kPixelsPerMeter);
		const assets::VisibleBounds view = frame.visible(0.0F);
		const bool					 drawsDots = camera->worldDistanceToScreen(1.0F, kPixelsPerMeter) >= kVertexDotMinPixelsPerMeter;

		const auto drawLine = [&](world::WorldPoint from, world::WorldPoint to, cedar::Color color, float width, int key, const std::string& name) {
			const glm::vec2 start = frame.meters(from);
			const glm::vec2 end = frame.meters(to);
			if (std::max(start.x, end.x) < view.minX || std::min(start.x, end.x) > view.maxX || std::max(start.y, end.y) < view.minY ||
				std::min(start.y, end.y) > view.maxY) {
				return;
			}
			cedar::Primitives::drawLine(cedar::Primitives::LineArgs{
				.start = frame.toScreen(start),
				.end = frame.toScreen(end),
				.style = cedar::LineStyle{.color = color, .width = width},
				.id = name.c_str(),
				.key = key,
			});
			if (drawsDots && key == kZShore) {
				const std::string dot = name + "_dot";
				cedar::Primitives::drawCircle(cedar::Primitives::CircleArgs{
					.center = frame.toScreen(start),
					.radius = 2.5F,
					.style = cedar::CircleStyle{.fill = color},
					.id = dot.c_str(),
					.key = kZDot,
				});
			}
		};

		for (const world::ChunkCoordinate chunk : ground->inView()) {
			const std::string		name = "water_" + world::chunkText(chunk);
			const world::PointRing outline = world::WorldGrid::active().outline(chunk);
			for (std::size_t i = 0; i < outline.size(); ++i) {
				drawLine(outline[i], outline[(i + 1) % outline.size()], kChunkOutline, 1.0F, kZChunkOutline, name + "_edge" + std::to_string(i));
			}
			const auto made = ground->keeper().ground(chunk, world::globe::GroundScope::View);
			if (made == nullptr) {
				continue;
			}
			const auto drawLinks = [&](std::span<const geometry::globe::ShoreLink> links, cedar::Color color, const char* kind) {
				for (std::size_t i = 0; i < links.size(); ++i) {
					drawLine(links[i].from, links[i].to, color, 1.5F, kZShore, name + kind + std::to_string(i));
				}
			};
			const bool hasWaded = !made->wadedWater.shores.empty() || !made->wadedWater.coveredBorder.empty();
			drawLinks(hasWaded ? made->deepWater.shores : made->water.shores, kShore, "_shore");
			drawLinks(made->wadedWater.shores, kWadedShore, "_waded");
			drawLinks(made->water.coveredBorder, kCoveredBorder, "_covered");
		}
	}

} // namespace world_sim
