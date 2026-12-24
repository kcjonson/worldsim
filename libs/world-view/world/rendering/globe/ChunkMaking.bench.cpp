// Making a chunk of ground from a generated planet, today's against the round planet's, at the same spots of the same planet
// (docs/technical/world-coordinates.md section 13.1, step 5). Both begin with nothing but the planet and end with all the
// graphics card is given, on one thread.
//
//   today: GeneratedWorldSampler::sampleChunk, rivers and ponds with it; Chunk::generate, which also makes the tiles it is
//          drawn from; and Chunk::buildView, the distance field and the large-scale colour. 512 m square.
//   round: PlanetWater::around; makeChunkGround and the GroundAnswers over it; and makeChunkPicture, whose neighbours' ground
//          is made beforehand, as each is made once for all who ask. About as large, and not square, so the time for a hectare
//          is given too.
//
// The two put a river's bends and a shore's waves in different places, so a spot counts only where both chunks have about as
// much shore and water for their size: `shorePerHectare` and `waterShare` tell how much.
//
// WORLDSIM_PLANET names the .wsplanet, else planets/quickstart.wsplanet. Without one the rows are skipped.

#include "ChunkPicture.h"

#include <benchmark/benchmark.h>
#include <test-support/RepoRoot.h>
#include <world/chunk/Chunk.h>
#include <world/chunk/GeneratedWorldSampler.h>
#include <world/coordinates/WorldGrid.h>
#include <world/globe/GroundAnswers.h>
#include <world/planet/PlanetLocator.h>
#include <worldgen/globe/PlanetWater.h>
#include <worldgen/io/PlanetIO.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace {

	using geometry::globe::GroundPatch;
	using geometry::globe::Place;
	using world::globe::ChunkGround;
	using world::globe::ChunkName;
	using worldgen::Biome;
	using worldgen::TileId;

	enum class Kind { Land, River, Shore };

	constexpr std::size_t kSpots = 6;
	constexpr double	  kSquareMetersInHectare = 10'000.0;

	world::grove::CanopyCover canopyCover() {
		world::grove::CanopyCover out;
		for (const Biome forest :
			 {Biome::TropicalRainforest,
			  Biome::TropicalSeasonalForest,
			  Biome::TemperateDeciduousForest,
			  Biome::TemperateRainforest,
			  Biome::BorealForest,
			  Biome::MontaneForest}) {
			out.byBiome[static_cast<std::size_t>(forest)] = 1.0F;
		}
		return out;
	}

	struct World {
		explicit World(std::shared_ptr<const worldgen::GeneratedWorld> loaded)
			: planet(std::move(loaded)),
			  sheet(world::WorldGrid::planet(planet->derived.planetRadiusMeters).value()),
			  scope(sheet),
			  sampler(planet, sheet),
			  water(planet),
			  biomes(planet),
			  chunks(water.planet()) {}

		std::shared_ptr<const worldgen::GeneratedWorld> planet;
		world::WorldGrid								sheet;
		world::WorldGrid::Scope							scope;
		world::GeneratedWorldSampler					sampler;
		worldgen::globe::PlanetWater					water;
		worldgen::globe::PlanetBiomes					biomes;
		world::globe::GroundChunks						chunks;
		world::grove::CanopyCover						canopy = canopyCover();
	};

	const World* loadedWorld(benchmark::State& state) {
		static const std::unique_ptr<World> world = [] {
			const char* const			named = std::getenv("WORLDSIM_PLANET");
			const std::filesystem::path path =
				named != nullptr ? std::filesystem::path(named) : test_support::repoRoot() / "planets" / "quickstart.wsplanet";
			auto planet = std::filesystem::exists(path) ? worldgen::loadPlanet(path) : nullptr;
			return planet ? std::make_unique<World>(std::move(planet)) : nullptr;
		}();
		if (!world) {
			state.SkipWithMessage("no planet (WORLDSIM_PLANET)");
		}
		return world.get();
	}

	class Stopwatch {
	  public:
		double lapMilliseconds() {
			const auto now = std::chrono::steady_clock::now();
			return std::chrono::duration<double, std::milli>(now - std::exchange(last, now)).count();
		}

	  private:
		std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
	};

	// What a chunk turned out to have in it.
	struct Shape {
		double hectares = 0.0;
		double shorePerHectare = 0.0; // metres
		double waterShare = 0.0;
	};

	// Milliseconds.
	struct Times {
		double water = 0.0; // for today, all sampling
		double ground = 0.0;
		double picture = 0.0;
	};

	// ---- Today's ----

	struct TodaysChunk {
		std::unique_ptr<world::Chunk> chunk;
		world::ChunkView			  view;
		Times						  times;
	};

	TodaysChunk makeTodays(const World& world, world::ChunkCoordinate name) {
		TodaysChunk				 out;
		Stopwatch				 watch;
		world::ChunkSampleResult sample = world.sampler.sampleChunk(name);
		out.times.water = watch.lapMilliseconds();
		out.chunk = std::make_unique<world::Chunk>(name, std::move(sample), world.sampler.getWorldSeed(), world.sheet, world.canopy);
		out.chunk->generate();
		out.times.ground = watch.lapMilliseconds();
		out.view = out.chunk->buildView();
		out.times.picture = watch.lapMilliseconds();
		return out;
	}

	Shape shapeOf(const world::Chunk& chunk) {
		constexpr double kSide = world::kChunkSize;
		Shape			 out{.hectares = kSide * kSide / kSquareMetersInHectare};
		for (const world::TerrainRing& ring : chunk.terrainPolygons().rings) {
			for (std::size_t i = 0; i < ring.ring.size(); ++i) {
				const auto&		 from = ring.ring[i];
				const auto&		 to = ring.ring[(i + 1) % ring.ring.size()];
				const glm::dvec2 middle = glm::dvec2(from.x + to.x, from.y + to.y) / 2000.0;
				if (ring.isShoreEdge(i) && middle.x >= 0.0 && middle.y >= 0.0 && middle.x < kSide && middle.y < kSide) {
					out.shorePerHectare += glm::length(glm::dvec2(to.x - from.x, to.y - from.y)) / 1000.0 / out.hectares;
				}
			}
		}
		for (std::uint16_t y = 0; y < world::kChunkSize; ++y) {
			for (std::uint16_t x = 0; x < world::kChunkSize; ++x) {
				out.waterShare += chunk.getTile(x, y).surface == world::Surface::Water ? 1.0 / (kSide * kSide) : 0.0;
			}
		}
		return out;
	}

	// ---- The round planet's ----

	struct RoundWater {
		worldgen::globe::WaterNear				   near;
		std::vector<worldview::globe::RiverCourse> courses;
	};

	RoundWater waterFor(const World& world, ChunkName name) {
		std::vector<Place> border;
		for (const world::globe::MeshPoint& point : world.chunks.border(name)) {
			border.push_back(world.chunks.mesh().place(point));
		}
		RoundWater out;
		out.near = world.water.around(
			worldgen::globe::areaRound(world.water.planet(), world.chunks.frame(name).origin(), border, world::globe::kChunkWaterMeters)
		);
		for (const worldgen::globe::RiverLine& line : out.near.rivers) {
			worldview::globe::RiverCourse& course = out.courses.emplace_back();
			for (const worldgen::globe::RiverPoint& point : line.points) {
				course.points.push_back({.place = point.place, .halfWidthMeters = static_cast<double>(point.halfWidthMeters)});
			}
		}
		return out;
	}

	ChunkGround groundOf(const World& world, ChunkName name, const RoundWater& water) {
		return world::globe::makeChunkGround(
			{.chunks = world.chunks, .planet = world.biomes, .water = water.near.deep, .name = name, .wadedWater = water.near.waded}
		);
	}

	struct RoundChunk {
		ChunkGround					   ground;
		std::size_t					   answersBytes = 0;
		worldview::globe::ChunkPicture picture;
		Times						   times;
	};

	RoundChunk makeRound(const World& world, ChunkName name, const std::vector<ChunkGround>& neighbours) {
		std::vector<const ChunkGround*> beside;
		for (const ChunkGround& neighbour : neighbours) {
			beside.push_back(&neighbour);
		}
		Times			 times;
		Stopwatch		 watch;
		const RoundWater water = waterFor(world, name);
		times.water = watch.lapMilliseconds();
		ChunkGround						  ground = groundOf(world, name, water);
		const world::globe::GroundAnswers answers(world.chunks, ground, world::defaultSurfaceFieldParams(world.planet->params.seed));
		times.ground = watch.lapMilliseconds();
		worldview::globe::ChunkPicture picture = worldview::globe::makeChunkPicture(
			{.chunks = world.chunks,
			 .planet = world.biomes,
			 .ground = ground,
			 .neighbours = beside,
			 .rivers = water.courses,
			 .canopy = world.canopy}
		);
		times.picture = watch.lapMilliseconds();
		return {.ground = std::move(ground), .answersBytes = answers.bytes(), .picture = std::move(picture), .times = times};
	}

	std::vector<ChunkGround> groundsBeside(const World& world, ChunkName name) {
		std::vector<ChunkGround> out;
		for (const ChunkName other : world.chunks.neighbours(name)) {
			out.push_back(groundOf(world, other, waterFor(world, other)));
		}
		return out;
	}

	Shape shapeOf(const World& world, const ChunkGround& ground) {
		const geometry::globe::Frame frame = world.chunks.frame(ground.name);
		const auto					 areaUnder = [](const glm::dvec2& from, const glm::dvec2& to) {
			  return (from.x * to.y - from.y * to.x) / 2.0;
		};
		std::vector<glm::dvec2> border;
		for (const world::globe::MeshPoint& point : world.chunks.border(ground.name)) {
			border.push_back(frame.toMeters(world.chunks.mesh().place(point)));
		}
		double area = 0.0;
		for (std::size_t i = 0; i < border.size(); ++i) {
			area += areaUnder(border[i], border[(i + 1) % border.size()]);
		}
		Shape  out{.hectares = std::abs(area) / kSquareMetersInHectare};
		double wet = 0.0;
		for (const auto* links : {&ground.water.shores, &ground.water.coveredBorder}) {
			for (const geometry::globe::ShoreLink& link : *links) {
				const glm::dvec2 from = frame.toMeters(link.from);
				const glm::dvec2 to = frame.toMeters(link.to);
				wet += areaUnder(from, to);
				out.shorePerHectare += links == &ground.water.shores ? glm::length(to - from) / out.hectares : 0.0;
			}
		}
		out.waterShare = std::abs(wet / area);
		return out;
	}

	// ---- Where ----

	struct Spot {
		world::ChunkCoordinate today;
		ChunkName			   round;
		Shape				   todaysShape;
		Shape				   roundShape;
	};

	bool isAlike(Kind kind, const Shape& one, const Shape& other) {
		constexpr double kTolerance = 0.15;	 // of the shore
		constexpr double kWaterApart = 0.1;	 // of the chunk
		constexpr double kLeastShore = 20.0; // metres for a hectare: 520 m in a chunk
		if (kind == Kind::Land) {
			return one.shorePerHectare == 0.0 && other.shorePerHectare == 0.0 && one.waterShare == 0.0 && other.waterShare == 0.0;
		}
		const double more = std::max(one.shorePerHectare, other.shorePerHectare);
		const double less = std::min(one.shorePerHectare, other.shorePerHectare);
		return less >= kLeastShore && less >= more * (1.0 - kTolerance) && std::abs(one.waterShare - other.waterShare) <= kWaterApart;
	}

	// The spot of a kind in a tile: its middle, or for a shore the middle of its edge with the sea or a lake.
	std::optional<glm::dvec3> spotIn(const worldgen::GeneratedWorld& planet, Kind kind, TileId tile) {
		constexpr double kFarthestNorth = 0.8; // the sine of 53 degrees, inside today's main sheet
		const auto		 isWet = [&](TileId at) {
			  return (planet.data.flags[at] & (worldgen::kFlagOcean | worldgen::kFlagLake)) != 0;
		};
		const auto isRiver = [&](TileId at) {
			return (planet.data.flags[at] & worldgen::kFlagRiver) != 0;
		};
		const auto			  biome = static_cast<Biome>(planet.data.biome[tile]);
		const worldgen::Vec3d center = planet.grid->tileCenter(tile);
		const glm::dvec3	  middle(center.x, center.y, center.z);
		if (isWet(tile) || isRiver(tile) != (kind == Kind::River) || biome == Biome::TemperateWetland || biome == Biome::TropicalWetland ||
			std::abs(middle.z) > kFarthestNorth) {
			return std::nullopt;
		}
		std::array<TileId, 6> around{};
		const std::uint32_t	  count = planet.grid->neighbors(tile, around);
		const auto			  wet = std::find_if(around.begin(), around.begin() + count, isWet);
		const bool			  hasShore = wet != around.begin() + count;
		if (hasShore != (kind == Kind::Shore)) {
			return std::nullopt;
		}
		if (!hasShore) {
			return middle;
		}
		const worldgen::Vec3d beyond = planet.grid->tileCenter(*wet);
		return glm::normalize(middle + glm::dvec3(beyond.x, beyond.y, beyond.z));
	}

	// No two in the same biome while there are others left to find.
	std::vector<Spot> findSpots(const World& world, Kind kind) {
		constexpr double	kDegrees = 180.0 / std::numbers::pi;
		constexpr int		kMostTries = 2'000;
		const std::uint64_t tiles = world.planet->grid->tileCount();
		std::vector<Spot>	out;
		std::set<Biome>		biomes;
		int					tries = 0;
		for (std::uint64_t step = 1; step < tiles && out.size() < kSpots && tries < kMostTries; ++step) {
			const auto tile = static_cast<TileId>(step * 2'654'435'761U % tiles);
			const auto spot = spotIn(*world.planet, kind, tile);
			const auto biome = static_cast<Biome>(world.planet->data.biome[tile]);
			if (!spot || (biomes.contains(biome) && tries < kMostTries / 2)) {
				continue;
			}
			++tries;
			const worldgen::LatLon	place{std::asin(spot->z) * kDegrees, std::atan2(spot->y, spot->x) * kDegrees};
			const world::WorldPoint point = world::pointAt(world.sheet, world.planet->derived.planetRadiusMeters, place);
			Spot					found{
								   .today = point.chunk(),
								   .round = world.chunks.chunkAt(geometry::globe::placeToward(world.water.planet(), *spot)),
			   };
			found.todaysShape = shapeOf(*makeTodays(world, found.today).chunk);
			found.roundShape = shapeOf(world, groundOf(world, found.round, waterFor(world, found.round)));
			if (isAlike(kind, found.todaysShape, found.roundShape)) {
				out.push_back(found);
				biomes.insert(biome);
			}
		}
		return out;
	}

	const std::vector<Spot>* spotsOf(benchmark::State& state, Kind kind) {
		const World* const world = loadedWorld(state);
		if (world == nullptr) {
			return nullptr;
		}
		static std::array<std::vector<Spot>, 3> known;
		std::vector<Spot>&						spots = known[static_cast<std::size_t>(kind)];
		if (spots.empty()) {
			spots = findSpots(*world, kind);
		}
		if (spots.size() < kSpots) {
			state.SkipWithError("too few spots where the two are alike");
			return nullptr;
		}
		return &spots;
	}

	// ---- The rows ----

	// Per chunk, over all the spots.
	class Tally {
	  public:
		void add(const Times& times, const Shape& shape, std::size_t ground, std::size_t picture) {
			sum.water += times.water;
			sum.ground += times.ground;
			sum.picture += times.picture;
			hectares += shape.hectares;
			shore += shape.shorePerHectare;
			wet += shape.waterShare;
			mostGroundBytes = std::max(mostGroundBytes, ground);
			pictureBytes += static_cast<double>(picture);
			++made;
		}
		void report(benchmark::State& state) const {
			const double count = made;
			const double all = sum.water + sum.ground + sum.picture;
			state.counters["waterMs"] = sum.water / count;
			state.counters["groundMs"] = sum.ground / count;
			state.counters["pictureMs"] = sum.picture / count;
			state.counters["msPerHectare"] = all / hectares;
			state.counters["hectares"] = hectares / count;
			state.counters["shorePerHectare"] = shore / count;
			state.counters["waterShare"] = wet / count;
			state.counters["mostGroundKB"] = static_cast<double>(mostGroundBytes) / 1024.0;
			state.counters["pictureKB"] = pictureBytes / count / 1024.0;
		}

	  private:
		Times		sum;
		double		hectares = 0.0;
		double		shore = 0.0;
		double		wet = 0.0;
		std::size_t mostGroundBytes = 0;
		double		pictureBytes = 0.0;
		int			made = 0;
	};

	double secondsOf(const Times& times) {
		return (times.water + times.ground + times.picture) / 1000.0;
	}

	void BM_ChunkMaking_today(benchmark::State& state, Kind kind) {
		const std::vector<Spot>* const spots = spotsOf(state, kind);
		if (spots == nullptr) {
			return;
		}
		const World& world = *loadedWorld(state);
		Tally		 tally;
		for (auto _ : state) {
			double seconds = 0.0;
			for (const Spot& spot : *spots) {
				const TodaysChunk		 made = makeTodays(world, spot.today);
				const world::ChunkMemory memory = made.chunk->memoryBytes();
				tally.add(
					made.times,
					spot.todaysShape,
					memory.tiles + memory.renderTiles + memory.terrainPolygons,
					made.view.groundMacro.size() + made.view.distanceField.heapBytes() + memory.renderTiles
				);
				seconds += secondsOf(made.times);
			}
			state.SetIterationTime(seconds / static_cast<double>(spots->size()));
		}
		tally.report(state);
	}

	void BM_ChunkMaking_round(benchmark::State& state, Kind kind) {
		const std::vector<Spot>* const spots = spotsOf(state, kind);
		if (spots == nullptr) {
			return;
		}
		const World&						  world = *loadedWorld(state);
		std::vector<std::vector<ChunkGround>> beside;
		for (const Spot& spot : *spots) {
			beside.push_back(groundsBeside(world, spot.round));
		}
		Tally tally;
		for (auto _ : state) {
			double seconds = 0.0;
			for (std::size_t i = 0; i < spots->size(); ++i) {
				const RoundChunk made = makeRound(world, (*spots)[i].round, beside[i]);
				tally.add(made.times, (*spots)[i].roundShape, made.ground.bytes() + made.answersBytes, made.picture.bytes());
				seconds += secondsOf(made.times);
			}
			state.SetIterationTime(seconds / static_cast<double>(spots->size()));
		}
		tally.report(state);
	}

} // namespace

#define SIDES(row, kind)                                                                                                                   \
	BENCHMARK_CAPTURE(BM_ChunkMaking_today, row, kind)->UseManualTime()->Unit(benchmark::kMillisecond);                                    \
	BENCHMARK_CAPTURE(BM_ChunkMaking_round, row, kind)->UseManualTime()->Unit(benchmark::kMillisecond)
SIDES(land, Kind::Land);
SIDES(river, Kind::River);
SIDES(shore, Kind::Shore);
#undef SIDES
