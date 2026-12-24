#include "TerrainPolygonOverlay.h"

#include <assets/placement/RenderFrame.h>
#include <cedar/primitives/Primitives.h>
#include <world/chunk/Chunk.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/chunk/TerrainPolygons.h>

#include <algorithm>
#include <array>
#include <limits>
#include <string>

namespace world_sim {

	namespace {
		constexpr cedar::Color kRingEdge{0.2F, 0.9F, 0.95F, 0.85F};	  // cyan
		constexpr cedar::Color kSyntheticEdge{0.95F, 0.2F, 0.9F, 0.85F}; // magenta: apron closure, not a real shore (D4)
		constexpr cedar::Color kFordableCutEdge{1.0F, 0.55F, 0.1F, 0.9F}; // orange: butt edge between channel pieces (D7)
		constexpr float				kFordableAlphaScale = 0.4F;				   // a fordable ring, which blocks no movement, drawn dimmer
		constexpr cedar::Color kNavRingEdge{1.0F, 0.9F, 0.15F, 0.8F};	  // yellow
		constexpr cedar::Color kChunkOutline{1.0F, 1.0F, 1.0F, 0.18F};	  // faint white

		constexpr int kZChunkOutline = 40;
		constexpr int kZRingEdge = 42;
		constexpr int kZNavRingEdge = 44;
		constexpr int kZVertexDot = 46;

		// Ring vertices are integer mm in their chunk's frame (TerrainPolygons.h): metres from the chunk's corner, drawn
		// from that corner's place in the render frame.
		constexpr float kMmToMeters = 0.001F;

		glm::vec2 toMeters(const geometry::Vec2i64& v) {
			return glm::vec2{static_cast<float>(v.x) * kMmToMeters, static_cast<float>(v.y) * kMmToMeters};
		}

		// Whether a ring's box, in the render frame, meets the view, so a ring far from the camera (in another corner
		// of a large chunk's apron) is skipped before projecting every vertex to screen space.
		bool ringInView(const geometry::Ring& ring, world::ChunkCoordinate chunk, const assets::RenderFrame& frame, const assets::VisibleBounds& view) {
			float minX = std::numeric_limits<float>::max();
			float minY = std::numeric_limits<float>::max();
			float maxX = std::numeric_limits<float>::lowest();
			float maxY = std::numeric_limits<float>::lowest();
			for (const auto& v : ring) {
				const glm::vec2 p = frame.meters(chunk, toMeters(v));
				minX = std::min(minX, p.x);
				minY = std::min(minY, p.y);
				maxX = std::max(maxX, p.x);
				maxY = std::max(maxY, p.y);
			}
			return minX <= view.maxX && maxX >= view.minX && minY <= view.maxY && maxY >= view.minY;
		}
	} // namespace

	TerrainPolygonOverlay::TerrainPolygonOverlay(const Args& args)
		: camera(args.camera),
		  chunks(args.chunks) {}

	void TerrainPolygonOverlay::render(int viewportW, int viewportH) {
		if (!active || camera == nullptr || chunks == nullptr) {
			return;
		}

		const assets::RenderFrame	 frame(*camera, viewportW, viewportH, kPixelsPerMeter);
		const assets::VisibleBounds view = frame.visible(0.0F);
		const bool			   drawVertexDots = camera->worldDistanceToScreen(1.0F, kPixelsPerMeter) >= kVertexDotMinPixelsPerMeter;

		const world::GroundBox				   area = camera->visibleGround(viewportW, viewportH, kPixelsPerMeter).boxFrom(camera->center());
		const std::vector<const world::Chunk*> visible = chunks->getVisibleChunks(camera->center() + area.low, area.size);

		// Draw one ring set (rings or navRings): every edge, colored by kind, with
		// small vertex dots once zoomed in enough to make them useful rather than
		// clutter. Synthetic apron-closure edges (D4) and fordable cuts between
		// channel pieces (D7) get their own colors so they are never mistaken for
		// real shore; fordable rings, which nav skips, are dimmer.
		auto drawRings = [&](const std::vector<world::TerrainRing>& rings,
							 world::ChunkCoordinate						coord,
							 const std::string&								idBase,
							 const char*									tag,
							 cedar::Color								edgeColor,
							 float											lineWidth,
							 int											zIndex,
							 bool											readProfileFlags) {
			for (std::size_t ri = 0; ri < rings.size(); ++ri) {
				const world::TerrainRing& terrainRing = rings[ri];
				const geometry::Ring&			  ring = terrainRing.ring;
				if (ring.size() < 2 || !ringInView(ring, coord, frame, view)) {
					continue;
				}

				const std::string ringIdBase = idBase + "_" + tag + "_" + std::to_string(ri);
				const std::size_t n = ring.size();
				for (std::size_t i = 0; i < n; ++i) {
					const std::size_t	   next = (i + 1) % n;
					const cedar::Vec2 start = frame.toScreen(frame.meters(coord, toMeters(ring[i])));
					const cedar::Vec2 end = frame.toScreen(frame.meters(coord, toMeters(ring[next])));

					const bool hasProfiles = readProfileFlags && terrainRing.profiles.size() == n;
					auto	   flagged = [&](std::size_t v, uint8_t flag) {
						  return hasProfiles && (terrainRing.profiles[v].flags & flag) != 0;
					};
					const bool synthetic = flagged(i, world::ShoreProfile::kFlagSynthetic);
					const bool fordableCut = flagged(i, world::ShoreProfile::kFlagFordableCut) &&
											 flagged(next, world::ShoreProfile::kFlagFordableCut);
					cedar::Color color = synthetic ? kSyntheticEdge : (fordableCut ? kFordableCutEdge : edgeColor);
					if (!terrainRing.blocksMovement) {
						color.a *= kFordableAlphaScale;
					}

					const std::string edgeId = ringIdBase + "_e" + std::to_string(i);
					cedar::Primitives::drawLine(
						cedar::Primitives::LineArgs{
							.start = start,
							.end = end,
							.style =
								cedar::LineStyle{
									.color = color,
									.width = lineWidth,
								},
							.id = edgeId.c_str(),
							.key = zIndex,
						}
					);

					if (drawVertexDots) {
						const std::string dotId = ringIdBase + "_v" + std::to_string(i);
						cedar::Primitives::drawCircle(
							cedar::Primitives::CircleArgs{
								.center = start,
								.radius = 2.5F,
								.style = cedar::CircleStyle{.fill = edgeColor},
								.id = dotId.c_str(),
								.key = kZVertexDot,
							}
						);
					}
				}
			}
		};

		for (const world::Chunk* chunk : visible) {
			const world::ChunkCoordinate coord = chunk->coordinate();
			const std::string					 idBase = "terrainpoly_" + std::to_string(coord.column()) + "_" + std::to_string(coord.row());

			// Chunk square outline, thin and faint, so seams between chunks are
			// easy to spot.
			const std::array<cedar::Vec2, 4> squareCorners = {
				frame.toScreen(frame.origin(coord)),
				frame.toScreen(frame.meters(coord, {world::kChunkWorldSize, 0.0F})),
				frame.toScreen(frame.meters(coord, {world::kChunkWorldSize, world::kChunkWorldSize})),
				frame.toScreen(frame.meters(coord, {0.0F, world::kChunkWorldSize})),
			};
			for (int i = 0; i < 4; ++i) {
				const std::string edgeId = idBase + "_sq" + std::to_string(i);
				cedar::Primitives::drawLine(
					cedar::Primitives::LineArgs{
						.start = squareCorners[i],
						.end = squareCorners[(i + 1) % 4],
						.style =
							cedar::LineStyle{
								.color = kChunkOutline,
								.width = 1.0F,
							},
						.id = edgeId.c_str(),
						.key = kZChunkOutline,
					}
				);
			}

			const world::ChunkTerrainPolygons& polys = chunk->terrainPolygons();
			drawRings(polys.rings, coord, idBase, "ring", kRingEdge, 1.5F, kZRingEdge, /*readProfileFlags=*/true);
			drawRings(polys.navRings, coord, idBase, "nav", kNavRingEdge, 1.0F, kZNavRingEdge, /*readProfileFlags=*/false);
		}
	}

} // namespace world_sim
