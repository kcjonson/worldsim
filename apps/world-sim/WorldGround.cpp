#include "WorldGround.h"

#include <world/chunk/HoldKind.h>
#include <world/chunk/SurfaceFieldParams.h>
#include <world/coordinates/WorldGrid.h>
#include <world/globe/ChunksNear.h>
#include <world/rendering/globe/ChunkPicture.h>

#include <algorithm>
#include <span>
#include <utility>

namespace world_sim {

	namespace {

		worldview::globe::GroundCamera groundCamera(const WorldGround::View& view) {
			const geometry::globe::Place above = view.camera.center().place();
			return worldview::globe::GroundCamera(
				{.above = glm::dvec3(above.x, above.y, above.z),
				 .radiusMeters = world::WorldGrid::active().planet().radiusMillimeters() * 1.0e-3,
				 .pixelsPerMeter = static_cast<double>(view.pixelsPerMeter * view.camera.zoom()),
				 .viewport = glm::dvec2(view.viewport)}
			);
		}

		worldview::globe::ChunkPicture makePicture(
			const world::PlanetGround& planet,
			const world::grove::CanopyCover& canopy,
			const world::globe::ChunkGround& ground,
			std::span<const world::globe::ChunkGround* const> neighbours
		) {
			std::vector<worldview::globe::RiverCourse> rivers;
			for (const worldgen::globe::RiverLine& line : planet.waterNear(ground.name).rivers) {
				worldview::globe::RiverCourse& course = rivers.emplace_back();
				course.points.reserve(line.points.size());
				for (const worldgen::globe::RiverPoint& point : line.points) {
					course.points.push_back({.place = point.place, .halfWidthMeters = static_cast<double>(point.halfWidthMeters)});
				}
			}
			return worldview::globe::makeChunkPicture(
				{.chunks = *planet.chunks(),
				 .planet = planet.biomes(),
				 .ground = ground,
				 .neighbours = neighbours,
				 .rivers = rivers,
				 .canopy = canopy}
			);
		}

		// The grid's own chunks, which it keeps.
		std::shared_ptr<const world::globe::GroundChunks> gridChunks() {
			return {std::shared_ptr<void>(), &world::WorldGrid::active().chunks()};
		}

	} // namespace

	WorldGround::WorldGround(
		std::shared_ptr<const worldgen::GeneratedWorld> world,
		const world::grove::CanopyCover&				canopy,
		const worldview::GroundTileBank&				tiles,
		const Landing&									landing
	)
		: planet(std::make_shared<const world::PlanetGround>(world, gridChunks())),
		  seed(world->params.seed),
		  kept(
			  {.chunks = planet->chunks(),
			   .make = [planet = planet](world::globe::ChunkName name) { return planet->make(name); },
			   .field = world::defaultSurfaceFieldParams()}
		  ),
		  pictures(
			  {.keeper = kept,
			   .make = [planet = planet, canopy](
						   const world::globe::ChunkGround& ground, std::span<const world::globe::ChunkGround* const> neighbours
					   ) { return makePicture(*planet, canopy, ground, neighbours); }}
		  ),
		  renderer(tiles) {
		landingHold = kept.hold(
			{.kind = world::HoldKind::Landing, .outline = {landing.drop}, .takeMeters = landing.meters, .keepMeters = landing.meters}
		);
		for (const world::globe::ChunkNear& chunk : kept.loader().near(std::span(&landing.drop, 1), landing.meters)) {
			landingChunks.push_back(chunk.name);
		}
	}

	void WorldGround::letGoOfLanding() {
		if (landingHold) {
			kept.release(*landingHold);
			landingHold.reset();
			landingChunks.clear();
		}
	}

	WorldGround::Readiness WorldGround::readiness() const {
		const auto placed = [this](const std::vector<world::ChunkCoordinate>& chunks, world::globe::GroundScope scope) {
			return static_cast<std::size_t>(
				std::ranges::count_if(chunks, [&](world::ChunkCoordinate chunk) { return kept.isPlaced(chunk, scope); })
			);
		};
		return {
			.ready = placed(seen, world::globe::GroundScope::View) + pictures.of(seen).size() +
					 placed(landingChunks, world::globe::GroundScope::Simulation),
			.wanted = 2 * seen.size() + landingChunks.size(),
		};
	}

	void WorldGround::update(const View& view) {
		const worldview::globe::GroundCamera camera = groundCamera(view);
		pictures.look(camera, view.metersPerSecond, view.canShow);
		pictures.standBy(view.mayJumpTo);
		kept.update();
		pictures.update();
		seen = pictures.inView(camera);
	}

	void WorldGround::draw(const View& view, float framebufferScale) {
		const worldview::globe::GroundCamera camera = groundCamera(view);
		const auto							 made = pictures.of(seen);
		const auto							 soon = pictures.all();
		shown.clear();
		const bool isDrawn = renderer.render(
			{.camera = camera,
			 .chunks = made,
			 .soon = soon,
			 .seed = static_cast<std::uint32_t>(seed),
			 .seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - startedAt).count(),
			 .framebufferScale = framebufferScale}
		);
		if (!isDrawn) {
			return;
		}
		const auto onCard = renderer.uploaded();
		std::ranges::copy_if(seen, std::back_inserter(shown), [&](world::ChunkCoordinate chunk) {
			return std::ranges::find(onCard, chunk, &worldview::globe::GlobeGroundRenderer::Chunk::name) != onCard.end();
		});
	}

	std::size_t WorldGround::cardBytes(world::ChunkCoordinate chunk) const {
		std::size_t bytes = 0;
		for (const auto& uploaded : renderer.uploaded()) {
			bytes += uploaded.name == chunk ? uploaded.bytes : 0;
		}
		return bytes;
	}

	assets::AsyncChunkProcessor::Args WorldGround::placingWith(assets::PlacementExecutor& placement) {
		return {
			.ground = kept,
			.planet = planet,
			.placement = placement,
			.worldSeed = seed,
			.field = world::defaultSurfaceFieldParams(),
		};
	}

	std::map<world::ChunkCoordinate, std::string> WorldGround::failures() const {
		std::map<world::ChunkCoordinate, std::string> out = kept.failures();
		out.insert(pictures.failures().begin(), pictures.failures().end());
		return out;
	}

} // namespace world_sim
