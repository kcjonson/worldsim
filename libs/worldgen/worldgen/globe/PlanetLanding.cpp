#include "PlanetLanding.h"

#include "worldgen/data/WorldData.h"

#include <globe/Frame.h>
#include <math/DeterministicMath.h>

#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <numbers>
#include <optional>
#include <tuple>
#include <utility>

namespace worldgen::globe {

	using geometry::globe::Frame;
	using geometry::globe::GroundPatch;
	using geometry::globe::Place;
	namespace det_math = foundation::det_math;

	namespace {

		// ---- The drop

		constexpr double kStepMeters = 3.0; // between the spots looked at
		constexpr double kReachMeters = kLandingWaterDistanceMeters + kLandingWaterDistanceToleranceMeters;
		constexpr float	 kFar = std::numeric_limits<float>::max();

		// Spots on flat ground round an origin, and how far each is from water of each kind.
		class DropSearch {
		  public:
			DropSearch(const PlanetWater& water, const Place& origin, double searchRadiusMeters)
				: planet(water),
				  frame(water.planet(), origin),
				  radius(searchRadiusMeters),
				  border(static_cast<int>(std::ceil(kReachMeters / kStepMeters)) + 1),
				  inner(static_cast<int>(std::floor(2.0 * searchRadiusMeters / kStepMeters)) + 1),
				  side(inner + 2 * border),
				  spots(static_cast<std::size_t>(side) * static_cast<std::size_t>(side)) {
				addShores();
				addRivers();
			}

			WatersideDrop best() const {
				std::array<std::optional<Choice>, 3> clear;
				std::array<std::optional<Choice>, 3> farthest;
				for (int row = border; row < border + inner; ++row) {
					for (int column = border; column < border + inner; ++column) {
						const Spot& spot = spots[numberOf(column, row)];
						if (!spot.isDry) {
							continue;
						}
						const auto nearest = std::ranges::min_element(spot.meters); // the first of equals, a river before a lake
						if (*nearest > static_cast<float>(kReachMeters)) {
							continue;
						}
						const glm::dvec2 at(metersOf(column), metersOf(row));
						const auto		 kind = static_cast<std::size_t>(nearest - spot.meters.begin());
						const Choice	 choice{.at = at, .water = *nearest, .fromOrigin = glm::dot(at, at)};
						if (*nearest >= static_cast<float>(kLandingWaterDistanceMeters - kLandingWaterDistanceToleranceMeters)) {
							if (!clear[kind] || choice.fromOrigin < clear[kind]->fromOrigin) {
								clear[kind] = choice;
							}
						} else if (!farthest[kind] || choice.water > farthest[kind]->water ||
								   (choice.water == farthest[kind]->water && choice.fromOrigin < farthest[kind]->fromOrigin)) {
							farthest[kind] = choice;
						}
					}
				}
				for (const auto* choices : {&clear, &farthest}) {
					for (std::size_t kind = 0; kind < choices->size(); ++kind) {
						if (const std::optional<Choice>& choice = (*choices)[kind]) {
							return {
								.place = frame.toPlace(choice->at),
								.water = kWaters[kind],
								.waterDistanceMeters = choice->water,
								.clear = choices == &clear
							};
						}
					}
				}
				return {.place = frame.origin()};
			}

		  private:
			static constexpr std::array<SpawnWater, 3> kWaters = {SpawnWater::River, SpawnWater::Lake, SpawnWater::Ocean};

			struct Spot {
				std::array<float, 3> meters{kFar, kFar, kFar}; // to the nearest of kWaters
				bool				 isDry = true;
			};

			struct Choice {
				glm::dvec2 at{0.0};
				float	   water = 0.0F;
				double	   fromOrigin = 0.0; // squared
			};

			double		metersOf(int index) const { return (index - border) * kStepMeters - radius; }
			std::size_t numberOf(int column, int row) const {
				return static_cast<std::size_t>(row) * static_cast<std::size_t>(side) + static_cast<std::size_t>(column);
			}

			// Every spot in a box, and no further than the edge.
			template <typename Visit>
			void eachIn(const glm::dvec2& low, const glm::dvec2& high, const Visit& visit) {
				const auto first = [&](double meters) {
					return static_cast<int>(
						std::clamp(std::ceil((meters + radius) / kStepMeters) + border, 0.0, static_cast<double>(side))
					);
				};
				const auto last = [&](double meters) {
					return static_cast<int>(std::clamp(std::floor((meters + radius) / kStepMeters) + border, -1.0, side - 1.0));
				};
				for (int row = first(low.y); row <= last(high.y); ++row) {
					for (int column = first(low.x); column <= last(high.x); ++column) {
						visit(spots[numberOf(column, row)], glm::dvec2(metersOf(column), metersOf(row)));
					}
				}
			}

			// Lakes and the sea, by the tile each spot is in. A shore is taken half way from a wet spot to a dry one.
			void addShores() {
				const GeneratedWorld&	  world = planet.world();
				const double			  planetRadius = world.derived.planetRadiusMeters;
				std::vector<std::uint8_t> kinds(spots.size(), 0);
				for (int row = 0; row < side; ++row) {
					for (int column = 0; column < side; ++column) {
						const glm::dvec3 out =
							frame.up() + (frame.east() * metersOf(column) + frame.south() * metersOf(row)) / planetRadius;
						const glm::dvec3 direction = glm::normalize(out);
						const TileId	 tile = world.grid->fromUnitVector({direction.x, direction.y, direction.z});
						if (isWaterTile(world, tile)) {
							const bool isLake = (world.data.flags[tile] & (kFlagLake | kFlagOcean)) == kFlagLake;
							kinds[numberOf(column, row)] = isLake ? 1 : 2;
							spots[numberOf(column, row)].isDry = false;
						}
					}
				}
				for (int row = 0; row < side; ++row) {
					for (int column = 0; column < side; ++column) {
						const std::uint8_t kind = kinds[numberOf(column, row)];
						const auto		   isOther = [&](int otherColumn, int otherRow) {
							return otherColumn >= 0 && otherRow >= 0 && otherColumn < side && otherRow < side &&
								   kinds[numberOf(otherColumn, otherRow)] != kind;
						};
						const bool isEdge =
							isOther(column - 1, row) || isOther(column + 1, row) || isOther(column, row - 1) || isOther(column, row + 1);
						if (kind == 0 || !isEdge) {
							continue;
						}
						const glm::dvec2 at(metersOf(column), metersOf(row));
						const glm::dvec2 around(kReachMeters + kStepMeters);
						eachIn(at - around, at + around, [&](Spot& spot, const glm::dvec2& there) {
							const auto meters = static_cast<float>(glm::distance(at, there) - 0.5 * kStepMeters);
							spot.meters[kind] = std::min(spot.meters[kind], meters);
						});
					}
				}
			}

			// To their banks, the cuts between stretches being no nearer.
			void addRivers() {
				const WaterNear rivers =
					planet.riversAround({.middle = frame.up(), .reachMeters = (radius + kReachMeters) * std::numbers::sqrt2 + 1.0});
				for (const std::vector<GroundPatch>* patches : {&rivers.deep, &rivers.waded}) {
					for (const GroundPatch& patch : *patches) {
						addRiver(patch);
					}
				}
			}

			void addRiver(const GroundPatch& patch) {
				std::vector<glm::dvec2> corners;
				glm::dvec2				low(std::numeric_limits<double>::max());
				glm::dvec2				high(std::numeric_limits<double>::lowest());
				for (const Place& place : patch.loops.front()) {
					corners.push_back(frame.toMeters(place));
					low = glm::min(low, corners.back());
					high = glm::max(high, corners.back());
				}
				eachIn(low, high, [&](Spot& spot, const glm::dvec2& at) {
					bool isInside = false;
					for (std::size_t i = 0; i < corners.size(); ++i) {
						const glm::dvec2& from = corners[i];
						const glm::dvec2& to = corners[(i + 1) % corners.size()];
						if ((from.x > at.x) != (to.x > at.x) && at.y < from.y + (to.y - from.y) * (at.x - from.x) / (to.x - from.x)) {
							isInside = !isInside;
						}
					}
					spot.isDry = spot.isDry && !isInside;
				});
				const glm::dvec2 around(kReachMeters);
				for (std::size_t i = 0; i < corners.size(); ++i) {
					const glm::dvec2& from = corners[i];
					const glm::dvec2& to = corners[(i + 1) % corners.size()];
					const glm::dvec2  along = to - from;
					const double	  size = std::max(glm::dot(along, along), 1.0e-12);
					eachIn(glm::min(from, to) - around, glm::max(from, to) + around, [&](Spot& spot, const glm::dvec2& at) {
						const double share = std::clamp(glm::dot(at - from, along) / size, 0.0, 1.0);
						spot.meters[0] = std::min(spot.meters[0], static_cast<float>(glm::distance(at, from + along * share)));
					});
				}
			}

			const PlanetWater& planet;
			Frame			   frame;
			double			   radius;
			int				   border; // of spots round those it chooses from, to see the water past them
			int				   inner;
			int				   side;
			std::vector<Spot>  spots;
		};

		// ---- The landing

		bool isLakeTile(const GeneratedWorld& world, TileId tile) {
			return (world.data.flags[tile] & kFlagLake) != 0;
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

		// On the way from the land tile's middle to the lake tile's, a little short of the lake. Where the grid's own lookup
		// leaves the land tile is not half way between the two.
		Place lakeAnchor(const PlanetWater& water, TileId land, TileId lake) {
			const GeneratedWorld& world = water.world();
			const double		  radius = world.derived.planetRadiusMeters;
			const glm::dvec3	  from = middleOf(world, land);
			const glm::dvec3	  to = middleOf(world, lake);
			const glm::dvec3	  ahead = glm::normalize(to - from * glm::dot(from, to));
			const auto			  spotAt = [&](double angle) {
				   return from * det_math::cos(angle) + ahead * det_math::sin(angle);
			};
			double inside = 0.0;
			double outside = det_math::atan2(glm::length(glm::cross(from, to)), glm::dot(from, to));
			while ((outside - inside) * radius > kLakeEdgeToleranceMeters) {
				const double middle = 0.5 * (inside + outside);
				(tileToward(world, spotAt(middle)) == land ? inside : outside) = middle;
			}
			return placeToward(water.planet(), spotAt(std::max(0.0, inside - kLakeShoreInsetMeters / radius)));
		}

		Place middlePlaceOf(const PlanetWater& water, TileId tile) {
			return placeToward(water.planet(), middleOf(water.world(), tile));
		}

		std::optional<Landing> landAt(const PlanetWater& water, const BiomeProvisionTable& provisions, const Place& anchor) {
			const WatersideDrop drop = findWatersideDrop(water, anchor);
			if (!drop.clear || (drop.water != SpawnWater::River && drop.water != SpawnWater::Lake)) {
				return std::nullopt;
			}
			const bool	 isRiver = drop.water == SpawnWater::River;
			const TileId tile = tileToward(water.world(), unitToward(anchor));
			return Landing{
				.origin = anchor,
				.tile = tile,
				.feature = isRiver ? FreshWaterFeature::River : FreshWaterFeature::Lake,
				.drop = drop,
				.assessment = assessLandingTile(water.world(), provisions, tile, isRiver ? WaterClass::River : WaterClass::Lake)
			};
		}

		// By the tile's own river, or a lake beside it.
		std::optional<Landing>
		landOnTile(const PlanetWater& water, const BiomeProvisionTable& provisions, TileId tile, const glm::dvec3& pick) {
			const GeneratedWorld& world = water.world();
			if ((world.data.flags[tile] & kFlagRiver) != 0) {
				if (auto landing = landAt(water, provisions, middlePlaceOf(water, tile))) {
					return landing;
				}
			}
			for (const TileId lake : neighboursNearestFirst(world, tile, pick, [&](TileId other) { return isLakeTile(world, other); })) {
				if (auto landing = landAt(water, provisions, lakeAnchor(water, tile, lake))) {
					return landing;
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
			const GeneratedWorld&		 world,
			const BiomeProvisionTable&	 provisions,
			const SuggestedSiteQuery&	 query,
			const std::function<bool()>& goOn
		) {
			constexpr std::size_t kFeatures = 2;
			constexpr auto		  kBiomes = static_cast<std::size_t>(Biome::Count);
			const SphereGrid&	  grid = *world.grid;
			const SphereGrid	  bins(kSiteBinSubdivision);
			// The best few for each part of the globe, kind of water, and biome.
			std::vector<std::vector<Candidate>> slots(static_cast<std::size_t>(bins.tileCount()) * kFeatures * kBiomes);
			for (TileId tile = 0; tile < grid.tileCount(); ++tile) {
				if (tile % kTilesBetweenStopChecks == 0 && !goOn()) {
					return {};
				}
				const std::uint8_t biome = world.data.biome[tile];
				if (isWaterTile(world, tile) || biome >= provisions.size() ||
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

	WatersideDrop findWatersideDrop(const PlanetWater& water, const Place& origin, double searchRadiusMeters) {
		return DropSearch(water, origin, searchRadiusMeters).best();
	}

	namespace {
		bool isUnbuildable(const GeneratedWorld& world, const glm::dvec3& direction) {
			return std::acos(std::min(std::abs(direction.z), 1.0)) * world.derived.planetRadiusMeters < kUnbuildablePoleMeters;
		}
	} // namespace

	Landing resolveLanding(const PlanetWater& water, const BiomeProvisionTable& provisions, const Place& pick) {
		const GeneratedWorld& world = water.world();
		const glm::dvec3	  direction = unitToward(pick);
		const TileId		  picked = tileToward(world, direction);
		if (isUnbuildable(world, direction)) {
			return {.origin = pick, .tile = picked, .drop = {.place = pick}, .refused = true};
		}
		if (!isWaterTile(world, picked)) {
			if (auto landing = landOnTile(water, provisions, picked, direction)) {
				return *landing;
			}
			const auto isLandRiver = [&](TileId tile) {
				return (world.data.flags[tile] & kFlagRiver) != 0 && !isWaterTile(world, tile);
			};
			for (const TileId river : neighboursNearestFirst(world, picked, direction, isLandRiver)) {
				if (isUnbuildable(world, unitToward(middlePlaceOf(water, river)))) {
					continue;
				}
				if (auto landing = landAt(water, provisions, middlePlaceOf(water, river))) {
					return *landing;
				}
			}
		}
		const bool isCoast =
			anyNeighbour(world, picked, [&](TileId other) { return isWaterTile(world, other) && !isLakeTile(world, other); });
		return {
			.origin = pick,
			.tile = picked,
			.drop = findWatersideDrop(water, pick),
			.assessment = assessLandingTile(world, provisions, picked, isCoast ? WaterClass::Coastal : WaterClass::RainFed)
		};
	}

	std::vector<Landing>
	findSuggestedLandings(const PlanetWater& water, const BiomeProvisionTable& provisions, const SuggestedSiteQuery& query) {
		if (query.maximumSites == 0) {
			return {};
		}
		const GeneratedWorld& world = water.world();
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
		for (const Candidate& candidate : rankedCandidates(world, provisions, query, goOn)) {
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
					entry.landing = landOnTile(water, provisions, candidate.tile, middle);
					if (!entry.landing || !entry.landing->recommended() || entry.landing->tile != candidate.tile) {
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

} // namespace worldgen::globe
