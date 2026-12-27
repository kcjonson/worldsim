// Records real ground of the Quick Start planet for the nav mesh prototype, through the game's own loading and nav input
// code: GroundKeeper and AsyncChunkProcessor make and place the chunks, and nav's builders make the outlines.
//
//   mesh-prototype-country [--only river,dry,shore,forest] [--forest-at east,south] [--planet file] [--out folder]
//
// It writes <out>/<name>.country, by default in build/mesh-prototype/ of the checkout.

#include "Country.h"

#include <assets/AssetBootstrap.h>
#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/placement/AsyncChunkProcessor.h>
#include <assets/placement/BiomeProvisions.h>
#include <assets/placement/PlacementExecutor.h>
#include <construction/ConstructionWorld.h>
#include <globe/Frame.h>
#include <nav/NavInputBuilder.h>
#include <nav/PlacedObstacle.h>
#include <nav/globe/NavOutlines.h>
#include <test-support/RepoRoot.h>
#include <world/chunk/SurfaceFieldParams.h>
#include <world/coordinates/WorldGrid.h>
#include <world/globe/ChunksNear.h>
#include <world/globe/GroundKeeper.h>
#include <world/planet/LandingSearch.h>
#include <world/planet/PlanetGround.h>
#include <worldgen/io/PlanetIO.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <future>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_set>
#include <utility>

namespace {

	using geometry::globe::Frame;
	using geometry::globe::Place;
	using geometry::globe::ShoreLink;
	using prototype::Building;
	using prototype::Country;
	using prototype::CountryChunk;
	using world::globe::ChunkGround;
	using world::globe::ChunkName;
	using world::globe::GroundChunks;
	using worldgen::TileId;

	struct Region {
		const char* name;
		double		placedMeters; // round the middle: chunks with all that stands on them
		double		bareMeters;	  // chunks with their water only, which is all sparse ground has
	};

	constexpr Region kRegions[] = {
		{"river", 1100.0, 5600.0},
		{"dry", 1100.0, 1700.0},
		{"shore", 1100.0, 2600.0},
		{"forest", 1500.0, 1800.0},
	};

	// East and south, by the most solid things a chunk and the least water, of what --forest-at has shown.
	constexpr glm::dvec2 kForestFromLanding{3000.0, 0.0};

	struct Planet {
		std::shared_ptr<const worldgen::GeneratedWorld> made;
		std::shared_ptr<const world::PlanetGround>		ground;
		std::uint64_t									seed = 0;
		Place											landing{0, 0, 0};

		const GroundChunks& chunks() const { return *ground->chunks(); }
	};

	glm::dvec3 upAt(const Place& place) {
		return glm::normalize(glm::dvec3(geometry::globe::directionOf(place)));
	}

	bool isWet(worldgen::Biome biome) {
		return worldgen::isWater(biome) || biome == worldgen::Biome::TemperateWetland || biome == worldgen::Biome::TropicalWetland;
	}

	// The nearest tile to the landing, by steps from tile to tile, that is as wanted.
	std::optional<Place> nearestTile(const Planet& planet, const std::function<std::optional<Place>(TileId)>& wanted) {
		const worldgen::SphereGrid& grid = *planet.made->grid;
		const glm::dvec3			up = upAt(planet.landing);
		std::vector<TileId>			queue{grid.fromUnitVector({up.x, up.y, up.z})};
		std::unordered_set<TileId>	seen(queue.begin(), queue.end());
		for (std::size_t at = 0; at < queue.size() && at < 4'000'000; ++at) {
			if (const std::optional<Place> found = wanted(queue[at])) {
				return found;
			}
			std::array<TileId, 6> beside{};
			const std::uint32_t	  count = grid.neighbors(queue[at], beside);
			for (std::uint32_t i = 0; i < count; ++i) {
				if (seen.insert(beside[i]).second) {
					queue.push_back(beside[i]);
				}
			}
		}
		return std::nullopt;
	}

	Place middleOf(const Planet& planet, TileId tile) {
		const auto up = planet.made->grid->tileCenter(tile);
		return placeToward(planet.chunks().mesh().planet(), glm::dvec3(up.x, up.y, up.z));
	}

	std::vector<ChunkName> chunksRound(const Planet& planet, const Place& middle, double meters) {
		std::vector<ChunkName> names;
		for (const world::globe::ChunkNear& chunk : world::globe::chunksNear(planet.chunks(), std::span(&middle, 1), meters)) {
			names.push_back(chunk.name);
		}
		return names;
	}

	Place centreOf(const Planet& planet, const std::string& name, const glm::dvec2& forestAt) {
		const auto& chunks = planet.chunks();
		if (name == "river") {
			return planet.landing;
		}
		if (name == "forest") {
			return Frame(chunks.mesh().planet(), planet.landing).toPlace(forestAt);
		}
		const auto& biomes = planet.ground->biomes();
		if (name == "dry") {
			const auto found = nearestTile(planet, [&](TileId tile) -> std::optional<Place> {
				const worldgen::Biome biome = biomes.biomeOf(tile);
				if (biome != worldgen::Biome::TemperateGrassland && biome != worldgen::Biome::SemiDesert &&
					biome != worldgen::Biome::XericShrubland && biome != worldgen::Biome::TropicalSavanna) {
					return std::nullopt;
				}
				const Place middle = middleOf(planet, tile);
				for (const ChunkName chunk : chunksRound(planet, middle, 1700.0)) {
					const auto water = planet.ground->waterNear(chunk);
					if (!water.deep.empty() || !water.waded.empty()) {
						return std::nullopt;
					}
					for (const auto& share : biomes.at(chunks.frame(chunk).up()).all()) {
						if (isWet(share.biome)) {
							return std::nullopt;
						}
					}
				}
				return middle;
			});
			return found.value();
		}
		// A chunk that is about half sea.
		const auto found = nearestTile(planet, [&](TileId tile) -> std::optional<Place> {
			if (biomes.biomeOf(tile) != worldgen::Biome::Ocean) {
				return std::nullopt;
			}
			for (const ChunkName chunk : chunksRound(planet, middleOf(planet, tile), 2500.0)) {
				float wet = 0.0F;
				for (const auto& share : biomes.at(chunks.frame(chunk).up()).all()) {
					wet += share.biome == worldgen::Biome::Ocean ? share.share : 0.0F;
				}
				if (wet > 0.42F && wet < 0.58F) {
					return chunks.frame(chunk).origin();
				}
			}
			return std::nullopt;
		});
		return found.value();
	}

	// The border without the points only two chunks share, but for those by water that goes on over it.
	std::vector<Place> thinnedBorder(const GroundChunks& chunks, ChunkName name, const ChunkGround& ground, std::size_t& whole) {
		const std::vector<world::globe::MeshPoint> points = chunks.border(name);
		whole = points.size();
		std::map<Place, int> others;
		std::vector<Place>	 places;
		for (const world::globe::MeshPoint& point : points) {
			places.push_back(chunks.mesh().place(point));
			others.emplace(places.back(), 0);
		}
		for (const ChunkName beside : chunks.neighbours(name)) {
			std::set<Place> theirs;
			for (const world::globe::MeshPoint& point : chunks.border(beside)) {
				theirs.insert(chunks.mesh().place(point));
			}
			for (const Place& place : theirs) {
				if (const auto found = others.find(place); found != others.end()) {
					++found->second;
				}
			}
		}
		std::vector<bool> isKept(places.size());
		for (std::size_t at = 0; at < places.size(); ++at) {
			isKept[at] = others.at(places[at]) >= 2;
		}
		const auto& planet = chunks.mesh().planet();
		for (const auto* water : {&ground.water, &ground.deepWater, &ground.wadedWater}) {
			for (const ShoreLink& link : water->coveredBorder) {
				for (const Place& end : {link.from, link.to}) {
					// The shore meets the border between two of its points: both ends of that step stay.
					std::size_t nearest = 0;
					double		least = std::numeric_limits<double>::max();
					for (std::size_t at = 0; at < places.size(); ++at) {
						const double meters = glm::length(glm::dvec3(directionOf(places[at]) - directionOf(end)));
						if (meters < least) {
							least = meters;
							nearest = at;
						}
					}
					isKept[nearest] = true;
					if (least > 0.0) {
						const std::size_t	before = (nearest + places.size() - 1) % places.size();
						const std::size_t	after = (nearest + 1) % places.size();
						const Frame			frame(planet, end);
						const glm::dvec2	toNearest = frame.toMeters(places[nearest]);
						isKept[glm::dot(frame.toMeters(places[before]), toNearest) < 0.0 ? before : after] = true;
					}
				}
			}
		}
		std::vector<Place> kept;
		for (std::size_t at = 0; at < places.size(); ++at) {
			if (isKept[at]) {
				kept.push_back(places[at]);
			}
		}
		return kept;
	}

	bool holds(const Frame& frame, const std::vector<Place>& ring, const glm::dvec2& spot) {
		bool isIn = false;
		for (std::size_t at = 0, last = ring.size() - 1; at < ring.size(); last = at++) {
			const glm::dvec2 a = frame.toMeters(ring[at]);
			const glm::dvec2 b = frame.toMeters(ring[last]);
			if ((a.y > spot.y) != (b.y > spot.y) && spot.x < (b.x - a.x) * (spot.y - a.y) / (b.y - a.y) + a.x) {
				isIn = !isIn;
			}
		}
		return isIn;
	}

	// Huts 6 m by 5 m, on the clearest dry spots of a seeded lot of them.
	void addBuildings(Country& country, std::size_t count) {
		std::mt19937_64						   random(77);
		std::uniform_real_distribution<double> gap(-420.0, 420.0);
		const Frame							   round(country.planet, country.centre);
		std::vector<Place>					   middles;
		construction::ConstructionWorld		   construction;
		while (country.buildings.size() < count) {
			std::optional<Building> best;
			for (int tries = 0; tries < 60; ++tries) {
				Building	building{.middle = round.toPlace(glm::dvec2(gap(random), gap(random)))};
				const Frame frame(country.planet, building.middle);
				bool		isGood = std::ranges::all_of(country.buildings, [&](const Building& other) {
					   return groundDistanceMeters(country.planet, other.middle, building.middle) > 40.0;
				   });
				for (const CountryChunk& chunk : country.chunks) {
					if (!isGood || groundDistanceMeters(country.planet, chunk.middle, building.middle) > 420.0) {
						continue;
					}
					for (const auto& water : chunk.water) {
						for (const Place& corner : water.ring) {
							isGood = isGood && glm::length(frame.toMeters(corner)) > 12.0;
						}
						isGood = isGood && !holds(frame, water.ring, glm::dvec2(0.0));
					}
					for (const auto& obstacle : chunk.obstacles) {
						const glm::dvec2 at = glm::abs(frame.toMeters(obstacle.key.place));
						if (at.x < 5.5 && at.y < 5.0) {
							building.cleared.push_back(obstacle.key);
						}
					}
				}
				if (isGood && (!best || building.cleared.size() < best->cleared.size())) {
					best = std::move(building);
				}
			}
			if (!best) {
				throw std::runtime_error("no room for a hut");
			}
			const world::Frame				 frame = world::Frame::at(world::WorldPoint(best->middle));
			const std::vector<geometry::Vec2i64> corners{{-3000, -2500}, {3000, -2500}, {3000, 2500}, {-3000, 2500}};
			std::set<construction::SegmentId>	 mine;
			const auto							 noteStage = [&] {
				   nav::globe::StructureOutlines all;
				   for (const construction::StructureGroup& structure : construction.structures()) {
					   if (!std::ranges::any_of(mine, [&](construction::SegmentId wall) { return structure.holdsWall(wall); })) {
						   continue;
					   }
					   std::vector<geometry::nav::NavInputPolygon> polygons;
					   std::vector<geometry::nav::DoorPortal>	   portals;
					   nav::extractWalls(construction, structure, assets::ConstructionRegistry::Get(), polygons, portals);
					   nav::appendSeamClosures(construction, structure, polygons);
					   // Its doors are every structure's, so only those on its own walls are its.
					   std::erase_if(portals, [&](const geometry::nav::DoorPortal& portal) {
						   const auto* opening = construction.getOpening(static_cast<construction::OpeningId>(portal.openingId));
						   return opening == nullptr || !structure.holdsWall(opening->segment);
					   });
					   nav::globe::StructureOutlines part = nav::globe::outlinesOf(structure.frame.globe(), polygons, portals);
					   std::ranges::move(part.walls, std::back_inserter(all.walls));
					   std::ranges::move(part.doors, std::back_inserter(all.doors));
				   }
				   best->stages.push_back(std::move(all));
			};
			construction::SegmentId front{};
			for (std::size_t side = 0; side < corners.size(); ++side) {
				const auto commit = construction.commitSegment(
					frame, corners[side], corners[(side + 1) % corners.size()], "Wood", "Standard", construction::kInvalidFoundation,
					construction.version()
				);
				for (const auto wall : commit.createdSegments) {
					construction.setSegmentState(wall, construction::FoundationState::Built);
					mine.insert(wall);
					front = side == 0 ? wall : front;
				}
				noteStage();
			}
			const auto door = construction.addOpening(front, 0.5F, "Door", "Wood", "Regular");
			construction.setOpeningState(door, construction::FoundationState::Built);
			noteStage();
			if (best->stages.back().doors.empty() || best->stages.front().walls.empty()) {
				throw std::runtime_error("a hut came out without its walls or its door");
			}
			country.buildings.push_back(std::move(*best));
		}
	}

	Country record(const Planet& planet, const Region& region, const glm::dvec2& forestAt) {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		Country						 country{
								  .name = region.name,
								  .planet = planet.chunks().mesh().planet(),
								  .centre = centreOf(planet, region.name, forestAt),
								  .obstacleReachMeters = static_cast<double>(nav::placedObstacleReachMeters(registry)) + 0.002,
								  .walkMeters = std::min(region.placedMeters - 80.0, region.bareMeters - 270.0),
		  };

		assets::PlacementExecutor placement(registry);
		placement.initialize();
		const world::SurfaceFieldParams field = world::defaultSurfaceFieldParams();
		world::globe::GroundKeeper		keeper(
			 {.chunks = planet.ground->chunks(), .make = [&](ChunkName name) { return planet.ground->make(name); }, .field = field, .workers = 6}
		 );
		assets::AsyncChunkProcessor processor(
			{.ground = keeper, .planet = planet.ground, .placement = placement, .worldSeed = planet.seed, .field = field}
		);
		keeper.hold(
			{.kind = world::HoldKind::Mover, .outline = {country.centre}, .takeMeters = region.placedMeters, .keepMeters = region.placedMeters}
		);
		keeper.finish();
		processor.update(assets::AsyncChunkProcessor::kAll);
		processor.waitAll();
		if (!keeper.failures().empty() || processor.hasPending()) {
			throw std::runtime_error("some chunks could not be made");
		}

		const std::vector<ChunkName>							names = chunksRound(planet, country.centre, region.bareMeters);
		std::vector<std::shared_ptr<const world::globe::KeptGround>> placed;
		for (const ChunkName name : names) {
			placed.push_back(keeper.ground(name, world::globe::GroundScope::Simulation));
		}
		country.chunks.resize(names.size());
		std::atomic<std::size_t>	   next = 0;
		std::vector<std::future<void>> workers;
		for (int worker = 0; worker < 6; ++worker) {
			workers.push_back(std::async(std::launch::async, [&] {
				for (std::size_t at = next++; at < names.size(); at = next++) {
					CountryChunk&					 chunk = country.chunks[at];
					const std::optional<ChunkGround> bare =
						placed[at] == nullptr ? std::optional(planet.ground->make(names[at])) : std::nullopt;
					const ChunkGround& ground = bare ? *bare : *placed[at];
					chunk.name = names[at];
					chunk.middle = planet.chunks().frame(names[at]).origin();
					chunk.border = thinnedBorder(planet.chunks(), names[at], ground, chunk.borderPoints);
					nav::globe::appendChunkWater(ground, chunk.water);
				}
			}));
		}
		for (std::future<void>& worker : workers) {
			worker.get();
		}

		for (std::size_t at = 0; at < names.size(); ++at) {
			CountryChunk& chunk = country.chunks[at];
			const auto*	  things = placement.getChunkIndex(names[at]);
			chunk.hasObstacles = placed[at] != nullptr && things != nullptr;
			if (!chunk.hasObstacles) {
				continue;
			}
			for (const assets::PlacementExecutor::PlacedHit& hit :
				 placement.placedNear(chunk.middle, 420.0F)) { // to a chunk's farthest corner and more
				if (hit.chunk != names[at]) {
					continue;
				}
				const assets::AssetDefinition* definition = registry.getDefinition(hit.entity->defName);
				if (definition == nullptr) {
					continue;
				}
				const assets::CollisionShape& collider = definition->collisionFor(hit.entity->traits.ageClass);
				if (!collider.blocks()) {
					continue;
				}
				chunk.obstacles.push_back(
					{.key = {hit.point.place(), registry.getDefNameId(hit.entity->defName)},
					 .outline = nav::placedObstacleNavOutline(hit.point, *hit.entity, collider)}
				);
			}
			std::ranges::sort(chunk.obstacles, {}, &nav::globe::Obstacle::key);
			const auto twice = std::ranges::unique(chunk.obstacles, {}, &nav::globe::Obstacle::key);
			chunk.obstacles.erase(twice.begin(), twice.end());
		}
		addBuildings(country, 12);
		return country;
	}

	void describe(const Country& country) {
		std::size_t borderPoints = 0;
		std::size_t keptPoints = 0;
		std::size_t waterCorners = 0;
		std::size_t watery = 0;
		std::size_t withObstacles = 0;
		std::size_t fewest = SIZE_MAX;
		std::size_t most = 0;
		for (const CountryChunk& chunk : country.chunks) {
			borderPoints += chunk.borderPoints;
			keptPoints += chunk.border.size();
			watery += chunk.water.empty() ? 0 : 1;
			for (const auto& water : chunk.water) {
				waterCorners += water.ring.size();
			}
			if (chunk.hasObstacles) {
				++withObstacles;
				fewest = std::min(fewest, chunk.obstacles.size());
				most = std::max(most, chunk.obstacles.size());
			}
		}
		std::printf(
			"%s: %zu chunks, %zu with water of %zu corners in all; border points %zu, %zu kept\n"
			"  %zu chunks with what stands on them: %zu solid things, %zu to %zu a chunk; %zu huts\n",
			country.name.c_str(), country.chunks.size(), watery, waterCorners, borderPoints, keptPoints, withObstacles,
			country.obstacleCount(), fewest, most, country.buildings.size()
		);
		for (const CountryChunk& chunk : country.chunks) {
			if (chunk.hasObstacles) {
				const glm::dvec2 at = Frame(country.planet, country.centre).toMeters(chunk.middle);
				std::size_t		 corners = 0;
				for (const auto& water : chunk.water) {
					corners += water.ring.size();
				}
				std::printf(
					"    %6.0f m east %6.0f m south: %6zu things, %5zu water corners, %4zu border\n", at.x, at.y, chunk.obstacles.size(),
					corners, chunk.border.size()
				);
			}
		}
		std::fflush(stdout);
	}

	Planet openPlanet(const std::filesystem::path& file) {
		const std::filesystem::path repo = test_support::repoRoot();
		assets::loadAssetSystem(
			{.definitions = (repo / "assets" / "world").string(),
			 .sharedScripts = (repo / "assets" / "shared" / "scripts").string(),
			 .recipes = "",
			 .config = (repo / "assets" / "config").string()},
			false,
			assets::AssetChecks::Game
		);
		assets::ConstructionRegistry::Get().load((repo / "assets" / "config" / "construction").string());
		Planet planet;
		planet.made = worldgen::loadPlanet(file);
		if (planet.made == nullptr) {
			throw std::runtime_error("the planet at " + file.string() + " did not load");
		}
		planet.seed = planet.made->params.seed;
		return planet;
	}

	int run(int argumentCount, char** arguments) {
		std::string			  only;
		glm::dvec2			  forestAt = kForestFromLanding;
		std::filesystem::path file = test_support::repoRoot() / "planets" / "quickstart.wsplanet";
		std::filesystem::path out = test_support::repoRoot() / "build" / "mesh-prototype";
		for (int at = 1; at < argumentCount; ++at) {
			const std::string name = arguments[at];
			if (at + 1 == argumentCount) {
				throw std::runtime_error(name + " needs a value, or isn't known");
			}
			const std::string value = arguments[++at];
			if (name == "--only") {
				only = value;
			} else if (name == "--forest-at") {
				if (std::sscanf(value.c_str(), "%lf,%lf", &forestAt.x, &forestAt.y) != 2) {
					throw std::runtime_error("--forest-at takes metres east,south of the landing");
				}
			} else if (name == "--planet") {
				file = value;
			} else if (name == "--out") {
				out = value;
			} else {
				throw std::runtime_error("not known: " + name);
			}
		}

		Planet					   planet = openPlanet(file);
		const world::WorldGrid::Scope grid(world::WorldGrid::planet(planet.made->derived.planetRadiusMeters).value());
		planet.ground = std::make_shared<const world::PlanetGround>(
			planet.made, std::make_shared<const GroundChunks>(world::WorldGrid::active().planet())
		);
		const auto landings = world::findSuggestedLandings(
			*planet.ground, assets::biomeProvisionsFromDefinitions(assets::AssetRegistry::Get()), worldgen::quickStartSiteQuery()
		);
		planet.landing = landings.at(0).drop.place;

		for (const Region& region : kRegions) {
			if (!only.empty() && only.find(region.name) == std::string::npos) {
				continue;
			}
			const auto	  begun = std::chrono::steady_clock::now();
			const Country country = record(planet, region, forestAt);
			const auto	  path = out / (country.name + ".country");
			saveCountry(country, path);
			describe(country);
			std::printf(
				"  %.1f km from the landing; %s, %.1f MB, %.0f s\n",
				groundDistanceMeters(country.planet, planet.landing, country.centre) / 1000.0, path.string().c_str(),
				static_cast<double>(std::filesystem::file_size(path)) / 1.0e6,
				std::chrono::duration<double>(std::chrono::steady_clock::now() - begun).count()
			);
		}
		return 0;
	}

} // namespace

int main(int argumentCount, char** arguments) {
	try {
		return run(argumentCount, arguments);
	} catch (const std::exception& error) {
		std::fprintf(stderr, "%s\n", error.what());
		return 1;
	}
}
