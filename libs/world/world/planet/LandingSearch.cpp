#include "LandingSearch.h"

#include "world/Biome.h"
#include "world/globe/ChunksNear.h"
#include "world/globe/MeshTriangle.h"
#include "world/globe/WaterIndex.h"

#include <globe/Frame.h>
#include <math/DeterministicMath.h>
#include <worldgen/data/WorldData.h>
#include <worldgen/globe/GroundArea.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <numbers>
#include <queue>
#include <stop_token>
#include <tuple>
#include <utility>

namespace world {

	using namespace worldgen;
	using geometry::globe::Frame;
	using geometry::globe::Place;
	using geometry::globe::placeToward;
	using geometry::globe::ShoreLink;
	using worldgen::globe::Landing;
	using worldgen::globe::unitToward;
	using worldgen::globe::WatersideDrop;
	namespace det_math = foundation::det_math;

	namespace {

		bool isUnbuildable(const GeneratedWorld& world, const glm::dvec3& direction) {
			return std::acos(std::min(std::abs(direction.z), 1.0)) * world.derived.planetRadiusMeters < kUnbuildablePoleMeters;
		}

		// The water of the chunks one search has been through, which is what the ground there will have.
		class MadeGround {
		  public:
			MadeGround(const PlanetGround& planet, std::stop_token stopToken)
				: ground(planet),
				  borders(*planet.chunks()),
				  stop(std::move(stopToken)) {}

			// Making the ground is what takes the time, so each search asks before every chunk of it.
			bool isStopped() const { return stop.stop_requested(); }

			const PlanetGround&			   planet() const { return ground; }
			const geometry::globe::Planet& sphere() const { return ground.water().planet(); }
			const GeneratedWorld&		   world() const { return ground.water().world(); }

			std::span<const ShoreLink> shores(globe::ChunkName name) { return chunk(name).water.outline.shores; }

			bool isInsideWater(const Place& place) {
				const Chunk& at = chunk(ground.chunks()->chunkAt(place));
				return at.index.has(at.frame.toMeters(place));
			}

			// The sea's, a lake's, or a wetland's, and empty on land and in a river or a pond. Within half a metre of a shore it
			// may be the other side's.
			std::optional<Biome> biomeOfWater(const Place& place) {
				return biomeOfWater(
					ground.chunks()->chunkAt(place), globe::nearestMeshPoint(ground.chunks()->mesh(), glm::dvec3(directionOf(place)))
				);
			}

			// The same of a spot barely past a shore. Such water comes ashore between points of the ground that are its own and
			// others that aren't.
			std::optional<Biome> biomeOfShore(globe::ChunkName name, const Place& place) {
				for (const globe::MeshPoint& point :
					 globe::meshTriangleAt(ground.chunks()->mesh(), glm::dvec3(directionOf(place))).points) {
					if (const std::optional<Biome> biome = biomeOfWater(name, point)) {
						return biome;
					}
				}
				return std::nullopt;
			}

			std::vector<globe::ChunkNear> chunksNear(std::span<const Place> outline, double meters) {
				return globe::chunksNear(borders, outline, meters);
			}

			bool canStandAt(const Place& place) { return !isInsideWater(place) && !isUnbuildable(world(), unitToward(place)); }

		  private:
			std::optional<Biome> biomeOfWater(globe::ChunkName name, const globe::MeshPoint& point) {
				const std::optional<globe::PointBiomes>& biomes = chunk(name).water.biomes;
				if (!biomes || !biomes->has(point) || !isBiomeWater(biomes->at(point))) {
					return std::nullopt;
				}
				return biomes->at(point);
			}

			struct Chunk {
				Chunk(const Frame& at, globe::ChunkWater made)
					: frame(at),
					  water(std::move(made)),
					  index(frame, water.outline) {}

				Frame			  frame;
				globe::ChunkWater water;
				globe::WaterIndex index;
			};
			const Chunk& chunk(globe::ChunkName name) {
				const auto found = made.find(name);
				return found != made.end() ? found->second
										   : made.try_emplace(name, ground.chunks()->frame(name), ground.makeWater(name)).first->second;
			}

			const PlanetGround&				  ground;
			globe::ChunkBorders				  borders;
			std::stop_token					  stop;
			std::map<globe::ChunkName, Chunk> made;
		};

		// ---- The drop

		constexpr double kStepMeters = 3.0; // between the spots looked at
		constexpr double kReachMeters = kLandingWaterDistanceMeters + kLandingWaterDistanceToleranceMeters;
		constexpr double kClearMeters = kLandingWaterDistanceMeters - kLandingWaterDistanceToleranceMeters;
		constexpr float	 kFar = std::numeric_limits<float>::max();
		constexpr double kIntoWaterMeters = 0.1; // past a shore that runs along the ground's points, onto the water's side

		// Spots on flat ground round an origin, and how far each is from the shores of each kind of water.
		class DropSearch {
		  public:
			DropSearch(MadeGround& ground, const Place& origin, double searchRadiusMeters)
				: made(ground),
				  frame(ground.sphere(), origin),
				  radius(searchRadiusMeters),
				  side(static_cast<int>(std::floor(2.0 * searchRadiusMeters / kStepMeters)) + 1),
				  spots(static_cast<std::size_t>(side) * static_cast<std::size_t>(side)) {
				std::vector<Place> outline;
				for (const glm::dvec2& at :
					 {glm::dvec2(-radius, -radius), glm::dvec2(-radius, radius), glm::dvec2(radius, radius), glm::dvec2(radius, -radius)}) {
					outline.push_back(frame.toPlace(at));
				}
				ponds = made.planet()
							.water()
							.around({.middle = frame.up(), .reachMeters = (radius + kReachMeters) * std::numbers::sqrt2 + 1.0})
							.ponds;
				for (const globe::ChunkNear& near : made.chunksNear(outline, kReachMeters)) {
					if (made.isStopped()) {
						return;
					}
					for (const ShoreLink& shore : made.shores(near.name)) {
						addShore(near.name, shore);
					}
				}
			}

			// Empty too once stopped.
			std::optional<WatersideDrop> best() {
				if (made.isStopped()) {
					return std::nullopt;
				}
				std::array<std::vector<Choice>, kKinds> clear;
				std::array<std::vector<Choice>, kKinds> narrow;
				std::vector<Choice>						open;
				for (int row = 0; row < side; ++row) {
					for (int column = 0; column < side; ++column) {
						const Spot&		 spot = spots[numberOf(column, row)];
						const auto		 nearest = std::ranges::min_element(spot.meters); // the first of equals, a river before a lake
						const auto		 kind = static_cast<std::size_t>(nearest - spot.meters.begin());
						const glm::dvec2 at(metersOf(column), metersOf(row));
						const Choice	 choice{.at = at, .water = *nearest, .fromOrigin = glm::dot(at, at)};
						if (*nearest < static_cast<float>(kClearMeters)) {
							narrow[kind].push_back(choice);
							continue;
						}
						open.push_back(choice);
						if (*nearest <= static_cast<float>(kReachMeters)) {
							clear[kind].push_back(choice);
						}
					}
				}
				const auto isNearer = [](const Choice& one, const Choice& other) {
					return one.fromOrigin < other.fromOrigin;
				};
				for (std::size_t kind = 0; kind < kOther; ++kind) {
					if (const std::optional<Choice> choice = firstDry(clear[kind], isNearer)) {
						return dropAt(*choice, kind, true);
					}
				}
				if (std::ranges::min(atOrigin.meters) >= static_cast<float>(kClearMeters) && made.canStandAt(frame.origin())) {
					return WatersideDrop{.place = frame.origin()};
				}
				if (const std::optional<Choice> choice = firstDry(open, isNearer)) {
					return WatersideDrop{.place = frame.toPlace(choice->at)};
				}
				for (std::size_t kind = 0; kind < kKinds; ++kind) {
					const std::optional<Choice> choice = firstDry(narrow[kind], [](const Choice& one, const Choice& other) {
						return one.water != other.water ? one.water > other.water : one.fromOrigin < other.fromOrigin;
					});
					if (choice) {
						return dropAt(*choice, kind, false);
					}
				}
				return std::nullopt;
			}

		  private:
			static constexpr std::array<SpawnWater, 3> kWaters = {SpawnWater::River, SpawnWater::Lake, SpawnWater::Ocean};
			static constexpr std::size_t			   kOther = kWaters.size(); // a pond or a wetland
			static constexpr std::size_t			   kKinds = kOther + 1;

			struct Spot {
				std::array<float, kKinds> meters{kFar, kFar, kFar, kFar}; // to the nearest shore of each kind
			};

			struct Choice {
				glm::dvec2 at{0.0};
				float	   water = 0.0F;
				double	   fromOrigin = 0.0; // squared
			};

			template <typename Before>
			std::optional<Choice> firstDry(std::vector<Choice>& choices, const Before& isBefore) {
				std::ranges::stable_sort(choices, isBefore);
				const auto found =
					std::ranges::find_if(choices, [&](const Choice& choice) { return made.canStandAt(frame.toPlace(choice.at)); });
				return found == choices.end() ? std::nullopt : std::optional(*found);
			}

			WatersideDrop dropAt(const Choice& choice, std::size_t kind, bool isClear) const {
				if (kind == kOther) {
					return {.place = frame.toPlace(choice.at)};
				}
				return {.place = frame.toPlace(choice.at), .water = kWaters[kind], .waterDistanceMeters = choice.water, .clear = isClear};
			}

			double		metersOf(int index) const { return index * kStepMeters - radius; }
			std::size_t numberOf(int column, int row) const {
				return static_cast<std::size_t>(row) * static_cast<std::size_t>(side) + static_cast<std::size_t>(column);
			}

			// What water a shore has on its left.
			std::size_t kindOf(globe::ChunkName chunk, const glm::dvec2& from, const glm::dvec2& to) {
				const glm::dvec2 along = to - from;
				const glm::dvec2 left = glm::dvec2(along.y, -along.x) / std::max(glm::length(along), 1.0e-6);
				const glm::dvec2 middle = 0.5 * (from + to);
				if (const std::optional<Biome> biome = made.biomeOfShore(chunk, frame.toPlace(middle + left * kIntoWaterMeters))) {
					return *biome == Biome::Lake ? 1 : *biome == Biome::Ocean ? 2 : kOther;
				}
				const bool isPond = std::ranges::any_of(ponds, [&](const worldgen::globe::Pond& pond) {
					return glm::distance(frame.toMeters(pond.middle), middle) <= pond.farthestRimMeters();
				});
				return isPond ? kOther : 0;
			}

			void addShore(globe::ChunkName chunk, const ShoreLink& shore) {
				const glm::dvec2 from = frame.toMeters(shore.from);
				const glm::dvec2 to = frame.toMeters(shore.to);
				const glm::dvec2 low = glm::min(from, to) - kReachMeters;
				const glm::dvec2 high = glm::max(from, to) + kReachMeters;
				if (low.x > radius || low.y > radius || high.x < -radius || high.y < -radius) {
					return;
				}
				const std::size_t kind = kindOf(chunk, from, to);
				const glm::dvec2  along = to - from;
				const double	  size = std::max(glm::dot(along, along), 1.0e-12);
				const auto		  bringNearer = [&](Spot& spot, const glm::dvec2& at) {
					   const double share = std::clamp(glm::dot(at - from, along) / size, 0.0, 1.0);
					   spot.meters[kind] = std::min(spot.meters[kind], static_cast<float>(glm::distance(at, from + along * share)));
				};
				bringNearer(atOrigin, glm::dvec2(0.0));
				const auto first = [&](double meters) {
					return static_cast<int>(std::clamp(std::ceil((meters + radius) / kStepMeters), 0.0, static_cast<double>(side)));
				};
				const auto last = [&](double meters) {
					return static_cast<int>(std::clamp(std::floor((meters + radius) / kStepMeters), -1.0, side - 1.0));
				};
				for (int row = first(low.y); row <= last(high.y); ++row) {
					for (int column = first(low.x); column <= last(high.x); ++column) {
						bringNearer(spots[numberOf(column, row)], glm::dvec2(metersOf(column), metersOf(row)));
					}
				}
			}

			MadeGround&						   made;
			Frame							   frame;
			double							   radius;
			int								   side;
			std::vector<Spot>				   spots;
			Spot							   atOrigin;
			std::vector<worldgen::globe::Pond> ponds;
		};

		// ---- The landing

		bool isLakeTile(const GeneratedWorld& world, TileId tile) {
			return (world.data.flags[tile] & kFlagLake) != 0;
		}

		// All of a wetland's ground is under water too.
		bool isUnderWater(const PlanetGround& ground, TileId tile) {
			return isBiomeWater(ground.biomes().biomeOf(tile));
		}

		glm::dvec3 middleOf(const GeneratedWorld& world, TileId tile) {
			const Vec3d middle = world.grid->tileCenter(tile);
			return {middle.x, middle.y, middle.z};
		}

		TileId tileToward(const GeneratedWorld& world, const glm::dvec3& direction) {
			return world.grid->fromUnitVector({direction.x, direction.y, direction.z});
		}

		template <typename Test>
		bool anyNeighbour(const GeneratedWorld& world, TileId tile, const Test& test) {
			std::array<TileId, 6> around{};
			const std::uint32_t	  count = world.grid->neighbors(tile, around);
			return std::any_of(around.begin(), around.begin() + count, test);
		}

		// Those that pass, nearest the pick first, and by their numbers where two are as near.
		template <typename Keep>
		std::vector<TileId> neighboursNearestFirst(const GeneratedWorld& world, TileId tile, const glm::dvec3& pick, const Keep& keep) {
			std::array<TileId, 6>				   around{};
			const std::uint32_t					   count = world.grid->neighbors(tile, around);
			std::vector<std::pair<double, TileId>> ranked;
			for (std::uint32_t i = 0; i < count; ++i) {
				if (keep(around[i])) {
					ranked.emplace_back(-glm::dot(middleOf(world, around[i]), pick), around[i]);
				}
			}
			std::ranges::sort(ranked);
			std::vector<TileId> out;
			out.reserve(ranked.size());
			for (const auto& [distance, neighbour] : ranked) {
				out.push_back(neighbour);
			}
			return out;
		}

		Place middlePlaceOf(const MadeGround& made, TileId tile) {
			return placeToward(made.sphere(), middleOf(made.world(), tile));
		}

		// On the way from a land tile's middle to another spot, a little short of the first water of its kind. The ground's shore
		// winds to both sides of the line where the tile ends, no farther than the two tiles blend. Coming from the middle, what
		// is before it is the mainland, and not an island.
		template <typename IsWater>
		std::optional<Place> shoreAnchor(MadeGround& made, TileId land, const glm::dvec3& toward, const IsWater& isWater) {
			const GeneratedWorld& world = made.world();
			const double		  radius = world.derived.planetRadiusMeters;
			const glm::dvec3	  from = middleOf(world, land);
			const glm::dvec3	  aside = toward - from * glm::dot(from, toward);
			const double		  length = glm::length(aside);
			if (length * radius < 1.0) {
				return std::nullopt;
			}
			const double whole = det_math::atan2(length, glm::dot(from, toward)) * radius;
			const auto	 spotAt = [&](double meters) {
				  return from * det_math::cos(meters / radius) + aside * (det_math::sin(meters / radius) / length);
			};
			double inside = 0.0;
			double outside = whole;
			if (tileToward(world, toward) == land) {
				inside = whole;
			}
			while (outside - inside > kLakeEdgeToleranceMeters) {
				const double middle = 0.5 * (inside + outside);
				(tileToward(world, spotAt(middle)) == land ? inside : outside) = middle;
			}
			const double last = std::min(inside + static_cast<double>(kBiomeBlendMeters), whole);
			for (double meters = std::max(inside - static_cast<double>(kBiomeBlendMeters), 0.0); meters <= last && !made.isStopped();
				 meters += kStepMeters) {
				const Place				   place = placeToward(made.sphere(), spotAt(meters));
				const std::optional<Biome> biome = made.isInsideWater(place) ? made.biomeOfWater(place) : std::nullopt;
				if (biome && isWater(*biome)) {
					return placeToward(made.sphere(), spotAt(std::max(meters - kLakeShoreInsetMeters, 0.0)));
				}
			}
			return std::nullopt;
		}

		std::optional<Landing> landAt(MadeGround& made, const BiomeProvisionTable& provisions, TileId tile, const Place& anchor) {
			if (isUnbuildable(made.world(), unitToward(anchor))) {
				return std::nullopt;
			}
			const std::optional<WatersideDrop> drop = DropSearch(made, anchor, kSpawnSearchRadiusMeters).best();
			if (!drop || !drop->clear || (drop->water != SpawnWater::River && drop->water != SpawnWater::Lake)) {
				return std::nullopt;
			}
			const bool isRiver = drop->water == SpawnWater::River;
			return Landing{
				.origin = anchor,
				.tile = tile,
				.feature = isRiver ? FreshWaterFeature::River : FreshWaterFeature::Lake,
				.drop = *drop,
				.assessment = assessLandingTile(made.world(), provisions, tile, isRiver ? WaterClass::River : WaterClass::Lake)
			};
		}

		// By the tile's own river, or a lake beside it.
		std::optional<Landing> landOnTile(MadeGround& made, const BiomeProvisionTable& provisions, TileId tile, const glm::dvec3& pick) {
			const GeneratedWorld& world = made.world();
			if ((world.data.flags[tile] & kFlagRiver) != 0) {
				if (auto landing = landAt(made, provisions, tile, middlePlaceOf(made, tile))) {
					return landing;
				}
			}
			for (const TileId lake : neighboursNearestFirst(world, tile, pick, [&](TileId other) { return isLakeTile(world, other); })) {
				const std::optional<Place> anchor =
					shoreAnchor(made, tile, middleOf(world, lake), [](Biome biome) { return biome == Biome::Lake; });
				if (!anchor) {
					continue;
				}
				if (auto landing = landAt(made, provisions, tile, *anchor)) {
					return landing;
				}
			}
			return std::nullopt;
		}

		struct Ashore {
			Place		  origin;
			TileId		  tile = kInvalidTile;
			WatersideDrop drop;
		};

		// The tiles that aren't under water, nearest a spot first, and by their numbers where two are as near. The grid is taken a
		// square of tiles at a time, so none is looked at in a square farther off than the tile asked for.
		class DryTilesByDistance {
		  public:
			DryTilesByDistance(const MadeGround& ground, const glm::dvec3& spot)
				: made(ground),
				  grid(*ground.world().grid),
				  from(spot),
				  perSide(grid.subdivision()) {
				const double reach = kSquareTiles * kWidestTileStep / perSide;
				for (TileId rhombus = 0; rhombus < kRhombi; ++rhombus) {
					for (TileId row = 0; row < perSide; row += kSquareTiles) {
						for (TileId column = 0; column < perSide; column += kSquareTiles) {
							const TileId corner = (rhombus * perSide + row) * perSide + column;
							const TileId middle = (rhombus * perSide + std::min(row + kSquareTiles / 2, perSide - 1)) * perSide +
												  std::min(column + kSquareTiles / 2, perSide - 1);
							waiting.push({.distance = distanceTo(middle) - reach, .isTile = false, .tile = corner});
						}
					}
				}
				add(grid.northPole());
				add(grid.southPole());
			}

			// Empty too once stopped.
			std::optional<TileId> next() {
				while (!waiting.empty() && !made.isStopped()) {
					const Near nearest = waiting.top();
					waiting.pop();
					if (nearest.isTile) {
						return nearest.tile;
					}
					const TileId rows = std::min(kSquareTiles, perSide - nearest.tile / perSide % perSide);
					const TileId columns = std::min(kSquareTiles, perSide - nearest.tile % perSide);
					for (TileId row = 0; row < rows; ++row) {
						for (TileId column = 0; column < columns; ++column) {
							add(nearest.tile + row * perSide + column);
						}
					}
				}
				return std::nullopt;
			}

		  private:
			static constexpr TileId kRhombi = 10;
			static constexpr TileId kSquareTiles = 64;
			// Between two tiles side by side, times the grid's subdivision, on a planet of radius 1: an icosahedron's edge over the
			// distance of its faces from its middle.
			static constexpr double kWidestTileStep = 1.3232;

			struct Near {
				double distance = 0.0; // for a square, less than any of its tiles'
				bool   isTile = false;
				TileId tile = kInvalidTile; // a square's first

				bool operator>(const Near& other) const {
					return std::tie(distance, isTile, tile) > std::tie(other.distance, other.isTile, other.tile);
				}
			};

			double distanceTo(TileId tile) const { return glm::distance(middleOf(made.world(), tile), from); }
			void   add(TileId tile) {
				  if (!isUnderWater(made.planet(), tile)) {
					  waiting.push({.distance = distanceTo(tile), .isTile = true, .tile = tile});
				  }
			}

			const MadeGround&											 made;
			const SphereGrid&											 grid;
			glm::dvec3													 from;
			TileId														 perSide;
			std::priority_queue<Near, std::vector<Near>, std::greater<>> waiting;
		};

		// The nearest tile with dry ground, on the side the pick is.
		std::optional<Ashore> goAshore(MadeGround& made, const glm::dvec3& pick) {
			DryTilesByDistance tiles(made, pick);
			while (const std::optional<TileId> tile = tiles.next()) {
				const Place anchor = shoreAnchor(made, *tile, pick, isBiomeWater).value_or(middlePlaceOf(made, *tile));
				const auto	drop = isUnbuildable(made.world(), unitToward(anchor))
									   ? std::nullopt
									   : DropSearch(made, anchor, kSpawnSearchRadiusMeters).best();
				if (drop) {
					return Ashore{.origin = anchor, .tile = *tile, .drop = *drop};
				}
			}
			return std::nullopt;
		}

		// ---- The suggested ones

		constexpr TileId kTilesBetweenStopChecks = 65536;

		// A tile that would do by its own data.
		struct Candidate {
			TileId			  tile = kInvalidTile;
			FreshWaterFeature feature = FreshWaterFeature::River;
			std::uint8_t	  biome = 0;
			bool			  isPreferred = false;
			int				  score = 0;
		};

		// No two are equal, so which are kept doesn't depend on the order they come in.
		bool ranksBefore(const Candidate& first, const Candidate& second) {
			const auto rank = [](const Candidate& candidate) {
				return std::tuple(!candidate.isPreferred, candidate.feature, -candidate.score, candidate.tile);
			};
			return rank(first) < rank(second);
		}

		std::vector<Candidate> rankedCandidates(
			const PlanetGround&			 ground,
			const BiomeProvisionTable&	 provisions,
			const SuggestedSiteQuery&	 query,
			const std::function<bool()>& goOn
		) {
			constexpr std::size_t kFeatures = 2;
			constexpr auto		  kBiomes = static_cast<std::size_t>(Biome::Count);
			const GeneratedWorld& world = ground.water().world();
			const SphereGrid&	  grid = *world.grid;
			const SphereGrid	  bins(kSiteBinSubdivision);
			// The best few for each part of the globe, kind of water, and biome.
			std::vector<std::vector<Candidate>> slots(static_cast<std::size_t>(bins.tileCount()) * kFeatures * kBiomes);
			for (TileId tile = 0; tile < grid.tileCount(); ++tile) {
				if (tile % kTilesBetweenStopChecks == 0 && !goOn()) {
					return {};
				}
				const std::uint8_t biome = world.data.biome[tile];
				if (isUnderWater(ground, tile) || biome >= provisions.size() ||
					provisions[biome].foodSourcesPerSquareKilometer < kMinimumFoodSourcesPerSquareKilometer ||
					provisions[biome].woodSourcesPerSquareKilometer < kMinimumWoodSourcesPerSquareKilometer) {
					continue;
				}
				double latitude = 0.0;
				double longitude = 0.0;
				grid.latLonOf(tile, latitude, longitude);
				const TileAssessment assessment = assessLandingTile(world, provisions, tile, WaterClass::River);
				const bool			 isRiver = (world.data.flags[tile] & kFlagRiver) != 0;
				if (std::abs(latitude) > kMaximumSuggestedLatitudeDegrees || !assessment.livableTemperature ||
					(!isRiver && !anyNeighbour(world, tile, [&](TileId other) { return isLakeTile(world, other); }))) {
					continue;
				}
				const std::size_t bin = bins.fromUnitVector(grid.tileCenter(tile));
				auto&			  slot = slots[(bin * kFeatures + (isRiver ? 0 : 1)) * kBiomes + biome];
				slot.push_back(
					{.tile = tile,
					 .feature = isRiver ? FreshWaterFeature::River : FreshWaterFeature::Lake,
					 .biome = biome,
					 .isPreferred = query.preferredBiome && static_cast<std::uint8_t>(*query.preferredBiome) == biome,
					 .score = assessment.habitabilityScore}
				);
				std::ranges::sort(slot, ranksBefore);
				slot.resize(std::min(slot.size(), kCandidatesPerSlot));
			}
			std::vector<Candidate> out;
			for (const std::vector<Candidate>& slot : slots) {
				out.insert(out.end(), slot.begin(), slot.end());
			}
			std::ranges::sort(out, ranksBefore);
			return out;
		}

	} // namespace

	std::optional<WatersideDrop> findWatersideDrop(const PlanetGround& ground, const Place& origin, double searchRadiusMeters) {
		MadeGround made(ground, {});
		return DropSearch(made, origin, searchRadiusMeters).best();
	}

	Landing
	resolveLanding(const PlanetGround& ground, const BiomeProvisionTable& provisions, const Place& pick, const std::stop_token& stopToken) {
		MadeGround			  made(ground, stopToken);
		const GeneratedWorld& world = made.world();
		const glm::dvec3	  direction = unitToward(pick);
		const TileId		  picked = tileToward(world, direction);
		const Landing		  refused{.origin = pick, .tile = picked, .drop = {.place = pick}, .refused = true};
		if (isUnbuildable(world, direction)) {
			return refused;
		}
		if (isWaterTile(world, picked)) {
			return {
				.origin = pick,
				.tile = picked,
				.drop = {.place = pick},
				.assessment = assessLandingTile(world, provisions, picked, WaterClass::RainFed)
			};
		}
		if (!isUnderWater(ground, picked)) {
			if (auto landing = landOnTile(made, provisions, picked, direction)) {
				return *landing;
			}
		}
		const auto isLandRiver = [&](TileId tile) {
			return (world.data.flags[tile] & kFlagRiver) != 0 && !isUnderWater(ground, tile);
		};
		for (const TileId river : neighboursNearestFirst(world, picked, direction, isLandRiver)) {
			if (auto landing = landAt(made, provisions, river, middlePlaceOf(made, river))) {
				return *landing;
			}
		}

		Ashore at{.origin = pick, .tile = picked, .drop = {.place = pick}};
		if (const auto drop = DropSearch(made, pick, kSpawnSearchRadiusMeters).best()) {
			at.drop = *drop;
		} else if (const std::optional<Ashore> shore = goAshore(made, direction)) {
			at = *shore;
		} else {
			return refused;
		}
		const bool isCoast =
			anyNeighbour(world, at.tile, [&](TileId other) { return isWaterTile(world, other) && !isLakeTile(world, other); });
		return {
			.origin = at.origin,
			.tile = at.tile,
			.drop = at.drop,
			.assessment = assessLandingTile(world, provisions, at.tile, isCoast ? WaterClass::Coastal : WaterClass::RainFed)
		};
	}

	std::vector<Landing>
	findSuggestedLandings(const PlanetGround& ground, const BiomeProvisionTable& provisions, const SuggestedSiteQuery& query) {
		if (query.maximumSites == 0) {
			return {};
		}
		const GeneratedWorld& world = ground.water().world();
		const auto			  goOn = [&query] {
			   if (query.checkpoint) {
				   query.checkpoint();
			   }
			   return !query.stopToken.stop_requested();
		};

		struct Entry {
			Candidate			   candidate;
			std::optional<Landing> landing;
			bool				   isDone = false; // taken, or no good
		};
		std::vector<Entry> entries;
		for (const Candidate& candidate : rankedCandidates(ground, provisions, query, goOn)) {
			entries.push_back({.candidate = candidate});
		}

		const double			  closest = det_math::cos(kMinimumSiteSeparationDegrees * std::numbers::pi / 180.0);
		std::vector<Landing>	  out;
		std::vector<std::uint8_t> biomes; // of those in `out`
		const auto				  isFull = [&](FreshWaterFeature feature) {
			   return static_cast<std::size_t>(std::ranges::count(out, feature, &Landing::feature)) >= kMaximumSitesOfOneKind;
		};

		// Each round lets a biome have one more. The last takes whatever is left.
		for (std::size_t round = 1; round <= kSuggestedSiteCount + 1; ++round) {
			const bool isLast = round > kSuggestedSiteCount;
			for (Entry& entry : entries) {
				if (out.size() >= query.maximumSites) {
					return out;
				}
				const Candidate& candidate = entry.candidate;
				const glm::dvec3 middle = middleOf(world, candidate.tile);
				if (entry.isDone || std::ranges::any_of(out, [&](const Landing& landing) {
						return glm::dot(middle, middleOf(world, landing.tile)) > closest;
					})) {
					continue;
				}
				if (!isLast && (static_cast<std::size_t>(std::ranges::count(biomes, candidate.biome)) >= round ||
								isFull(entry.landing ? entry.landing->feature : candidate.feature))) {
					continue;
				}
				if (!entry.landing) {
					if (!goOn()) {
						return out;
					}
					MadeGround made(ground, query.stopToken);
					entry.landing = landOnTile(made, provisions, candidate.tile, middle);
					if (!entry.landing) {
						entry.isDone = true;
						continue;
					}
					if (!isLast && isFull(entry.landing->feature)) {
						continue;
					}
				}
				entry.isDone = true;
				out.push_back(*entry.landing);
				biomes.push_back(candidate.biome);
			}
		}
		return out;
	}

} // namespace world
