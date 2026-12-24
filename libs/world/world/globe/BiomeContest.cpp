#include "BiomeContest.h"

#include "CoarseLattice.h"
#include "GroundNoise.h"
#include "MeshSlope.h"

#include "world/chunk/TerrainPolygonBuilder.h"
#include "world/chunk/TileBiomes.h"

#include <math/DeterministicMath.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <span>

namespace world::globe {

	namespace {

		struct Wave {
			double wavelengthMeters = 0.0;
			float  height = 0.0F; // in shares of the planet
		};
		constexpr Wave waveLike(const BiomeEdgeOctave& octave) {
			return {.wavelengthMeters = static_cast<double>(octave.wavelengthM), .height = octave.amplitude};
		}
		constexpr std::array<Wave, 2> kWideWaves = {waveLike(kBiomeEdgeCoarseOctaves[0]), waveLike(kBiomeEdgeCoarseOctaves[1])};
		constexpr Wave				  kFineWave = waveLike(kBiomeEdgeFineOctave);
		// Islands and bays of 3 to 10 m along the edge between two lands. On the sheet it is one wave for each pair. Here
		// each biome has its own, as high between two, or three biomes could each lose to the next and leave none.
		constexpr Wave kIslandWave = {
			.wavelengthMeters = static_cast<double>(kEcotoneOctave.wavelengthM),
			.height = kEcotoneOctave.amplitude / std::numbers::sqrt2_v<float>,
		};

		constexpr double kCoarseMeters = 8.0;

		// Below this share a biome's waves flatten, so that it is gone where its share is.
		constexpr float kFullWavesShare = 0.1F;

		// The fine waves can't turn a lead of more than 2 * (0.02 + 0.0566). They fade past that, and are left out where
		// they are gone.
		constexpr float kLeadFadeFrom = 0.16F;
		constexpr float kLeadFadeTo = 0.24F;

		// A share changes by 0.002 a metre between two biomes, less than the waves do nearly everywhere.
		constexpr float kFlattestLead = 0.0015F;

		// What open water has at least, wherever it is: it is the bed of a river far from any sea or wetland too.
		constexpr float kOpenWaterScore = 0.01F;

		// The seaside's own wander (TerrainPolygonBuilder's bank and shore), in metres, near the shore only.
		constexpr std::array<Wave, 2> kShoreWaves = {{
			{.wavelengthMeters = TerrainPolygonBuilder::kShoreLowWavelengthM,
			 .height = static_cast<float>(TerrainPolygonBuilder::kShoreLowAmpMm) / 1000.0F},
			{.wavelengthMeters = TerrainPolygonBuilder::kBankNoiseWavelengthM,
			 .height = static_cast<float>(TerrainPolygonBuilder::kBankNoiseAmpMm) / 1000.0F},
		}};
		constexpr float				  kShoreFadeFrom = 4.0F;
		constexpr float				  kShoreFadeTo = 7.0F;

		constexpr std::int32_t kShoreField = 0x7FFE; // past every biome's

		// How much of the fine waves there are where one leads another by this much.
		float nearEdge(float lead) {
			return fade(std::abs(lead), kLeadFadeFrom, kLeadFadeTo);
		}

		// A region with no share at a point has no score there, whether or not the window has some of it elsewhere. A
		// neighbour's window may not.
		constexpr float kNoShare = -1.0F;

		// The two highest scores, and how many have any.
		struct Leads {
			float first = 0.0F;
			float second = 0.0F;
			int	  count = 0;
		};
		Leads leadsIn(std::span<const float> scores) {
			Leads out;
			for (const float score : scores) {
				out.second = std::max(out.second, std::min(out.first, score));
				out.first = std::max(out.first, score);
				out.count += score == kNoShare ? 0 : 1;
			}
			return out;
		}

		// An edge between something and all it is up against, at each point of a window.
		class Contest {
		  public:
			explicit Contest(std::size_t points)
				: leads(points),
				  isMet(points),
				  isHere(points) {}

			void set(std::size_t number, float own, float others) {
				leads[number] = std::max(own, 0.0F) - std::max(others, 0.0F);
				isMet[number] = own != kNoShare && others != kNoShare;
				isHere[number] = own != kNoShare;
				isAnyMet = isAnyMet || isMet[number];
			}

			// Where only one side has a share the edge is as far as can be told, or how steeply that one's score rises would
			// say how near the other is, and only windows that have the other would hear of it.
			std::vector<float> toMeters(const GroundMesh& mesh, const MeshWindow& window) const {
				std::vector<float> out = isAnyMet ? slopesOf(mesh, window, leads) : std::vector<float>(leads.size());
				for (std::size_t number = 0; number < out.size(); ++number) {
					out[number] = isMet[number]	   ? metersFromEdge(leads[number], out[number], kFlattestLead)
								  : isHere[number] ? kFarthestFromEdge
												   : -kFarthestFromEdge;
				}
				return out;
			}

		  private:
			std::vector<float>		  leads;
			std::vector<std::uint8_t> isMet;
			std::vector<std::uint8_t> isHere;
			bool					  isAnyMet = false;
		};

		glm::dvec3 directionAt(double latitude, double turn) {
			namespace det_math = foundation::det_math;
			const double longitude = 2.0 * std::numbers::pi * turn;
			const double ring = det_math::cos(latitude);
			return {ring * det_math::cos(longitude), ring * det_math::sin(longitude), det_math::sin(latitude)};
		}

		// A biome of the window, its shares and its score with wide waves at the coarse points, and its fine waves.
		struct Candidate {
			Biome			   biome = Biome::Ocean;
			bool			   water = false;
			std::size_t		   region = 0; // in the land's or the water's
			std::vector<float> shares;
			std::vector<float> score;
			GroundNoise		   fine;
			GroundNoise		   island;
		};

	} // namespace

	BiomeRegions biomeRegions(const BiomeRegionsArgs& args) {
		const GroundMesh&	mesh = args.mesh;
		const MeshWindow&	window = args.window;
		const std::uint64_t seed = args.planet.world().params.seed;
		const auto			waveOf = [&](const Wave& shape, std::int32_t field) {
			 return GroundNoise({.planet = mesh.planet(), .wavelengthMeters = shape.wavelengthMeters, .seed = biomeEdgeSeed(seed, field)});
		};

		const CoarseLattice	   coarse(mesh, window, kCoarseMeters);
		std::vector<Candidate> candidates;
		coarse.each([&](double north, double turn, std::size_t number) {
			for (const worldgen::globe::BiomeShare& entry : args.planet.at(directionAt(north / mesh.rows().radiusMeters(), turn)).all()) {
				auto found = std::ranges::find(candidates, entry.biome, &Candidate::biome);
				if (found == candidates.end()) {
					candidates.push_back(
						{.biome = entry.biome,
						 .water = isBiomeWater(entry.biome),
						 .shares = std::vector<float>(coarse.size(), 0.0F),
						 .score = {},
						 .fine = waveOf(kFineWave, biomeEdgeField(entry.biome, 2)),
						 .island = waveOf(kIslandWave, biomeEdgeField(entry.biome, 3))}
					);
					found = candidates.end() - 1;
				}
				found->shares[number] = entry.share;
			}
		});

		BiomeRegions out;
		for (Candidate& candidate : candidates) {
			std::vector<BiomeRegions::Region>& regions = candidate.water ? out.water : out.land;
			const GroundRules*				   rules = &groundRulesOf(candidate.biome);
			const auto						   found = std::ranges::find(regions, rules, &BiomeRegions::Region::rules);
			candidate.region = static_cast<std::size_t>(found - regions.begin());
			if (found == regions.end()) {
				regions.push_back({.rules = rules, .meters = {}});
			}
		}
		out.allWater = out.land.empty();
		const GroundRules* openWater = &groundRulesOf(Biome::Ocean);
		if (!out.water.empty() && std::ranges::find(out.water, openWater, &BiomeRegions::Region::rules) == out.water.end()) {
			out.water.push_back({.rules = openWater, .meters = {}});
		}
		// All of the window is the one's, as it would be point by point below.
		if (out.land.size() + out.water.size() < 2) {
			return out;
		}

		for (Candidate& candidate : candidates) {
			candidate.score = candidate.shares;
			for (std::size_t octave = 0; octave < kWideWaves.size(); ++octave) {
				const GroundNoise	noise = waveOf(kWideWaves[octave], biomeEdgeField(candidate.biome, static_cast<std::int32_t>(octave)));
				double				readerNorth = std::numeric_limits<double>::max();
				GroundNoise::Reader reader;
				coarse.each([&](double north, double turn, std::size_t number) {
					const float share = candidate.shares[number];
					if (share == 0.0F) {
						return;
					}
					if (north != readerNorth) {
						reader = noise.reader(north);
						readerNorth = north;
					}
					candidate.score[number] += kWideWaves[octave].height * std::min(1.0F, share / kFullWavesShare) * reader.at(turn);
					++out.noiseSamples;
				});
			}
		}

		// The regions, land first, then the water's.
		const std::size_t lands = out.land.size();
		const std::size_t open =
			lands + static_cast<std::size_t>(std::ranges::find(out.water, openWater, &BiomeRegions::Region::rules) - out.water.begin());
		std::vector<Contest>   contests(lands + out.water.size(), Contest(window.size()));
		std::optional<Contest> sea;
		if (!out.land.empty() && !out.water.empty()) {
			sea.emplace(window.size());
		}
		std::vector<float> shares(candidates.size());
		std::vector<float> atPoint(candidates.size());
		std::vector<float> inRegion(contests.size());
		const auto		   regionOf = [&](const Candidate& candidate) {
			return candidate.water ? lands + candidate.region : candidate.region;
		};
		// Of the regions from one to another, each against the highest of the rest.
		const auto setContests = [&](std::size_t number, std::size_t from, std::size_t to) {
			for (std::size_t region = from; region < to; ++region) {
				float others = kNoShare;
				for (std::size_t other = from; other < to; ++other) {
					others = other == region ? others : std::max(others, inRegion[other]);
				}
				contests[region].set(number, inRegion[region], others);
			}
		};
		for (std::int64_t row = window.firstRow(); row <= window.lastRow(); ++row) {
			const double					 north = mesh.rows().northMeters(row);
			CoarseLattice::Reader			 blend = coarse.reader(north);
			std::vector<GroundNoise::Reader> fine;
			std::vector<GroundNoise::Reader> island;
			for (const Candidate& candidate : candidates) {
				fine.push_back(candidate.fine.reader(north));
				island.push_back(candidate.island.reader(north));
			}
			window.eachIn(row, [&](std::int64_t, double turn, std::size_t number) {
				// Everything here comes from the biomes with a share at this point.
				const CoarseLattice::Blend at = blend.at(turn);
				std::ranges::fill(inRegion, kNoShare);
				for (std::size_t i = 0; i < candidates.size(); ++i) {
					shares[i] = at.of(candidates[i].shares);
					if (shares[i] > 0.0F) {
						atPoint[i] = at.of(candidates[i].score);
						float& best = inRegion[regionOf(candidates[i])];
						best = std::max({best, atPoint[i], 0.0F});
					}
				}
				const Leads land = leadsIn(std::span(inRegion).first(lands));
				const Leads water = leadsIn(std::span(inRegion).subspan(lands));
				float		landAtSea = land.count > 0 ? land.first : kNoShare;
				float		waterAtSea = water.count > 0 ? water.first : kNoShare;
				// Each edge has its own fine waves' height, so that how far the sea is changes nothing between two lands.
				const float seaHeight = land.count > 0 && water.count > 0 ? kFineWave.height * nearEdge(water.first - land.first) : 0.0F;
				const float landNear = land.count > 1 ? nearEdge(land.first - land.second) : 0.0F;
				const float landHeight = kFineWave.height * landNear;
				const float islandHeight = kIslandWave.height * landNear;
				// Open water is there for a wetland to meet even without a share.
				const bool	hasWetland = water.count > (open < inRegion.size() && inRegion[open] != kNoShare ? 1 : 0);
				const float waterHeight = hasWetland ? kFineWave.height * nearEdge(water.first - water.second) : 0.0F;
				if (seaHeight > 0.0F || landHeight > 0.0F || waterHeight > 0.0F) {
					for (float& score : inRegion) {
						score = std::min(score, 0.0F);
					}
					landAtSea = std::min(landAtSea, 0.0F);
					waterAtSea = std::min(waterAtSea, 0.0F);
					for (std::size_t i = 0; i < candidates.size(); ++i) {
						if (shares[i] <= 0.0F) {
							continue;
						}
						const bool	isWater = candidates[i].water;
						const float ownHeight = isWater ? waterHeight : landHeight;
						const float ownIslands = isWater ? 0.0F : islandHeight;
						const float waves = std::min(1.0F, shares[i] / kFullWavesShare);
						float		score = atPoint[i];
						float		scoreAtSea = atPoint[i];
						if (seaHeight > 0.0F || ownHeight > 0.0F) {
							const float wave = waves * fine[i].at(turn);
							++out.noiseSamples;
							scoreAtSea += seaHeight * wave;
							score += ownHeight * wave;
						}
						if (ownIslands > 0.0F) {
							score += ownIslands * waves * island[i].at(turn);
							++out.noiseSamples;
						}
						float& best = inRegion[regionOf(candidates[i])];
						best = std::max(best, score);
						float& atSea = isWater ? waterAtSea : landAtSea;
						atSea = std::max(atSea, scoreAtSea);
					}
				}
				if (sea) {
					sea->set(number, waterAtSea, landAtSea);
				}
				if (open < inRegion.size()) {
					inRegion[open] = std::max(inRegion[open], kOpenWaterScore);
				}
				setContests(number, 0, lands);
				setContests(number, lands, inRegion.size());
			});
		}
		for (std::size_t region = 0; region < contests.size(); ++region) {
			(region < lands ? out.land[region] : out.water[region - lands]).meters = contests[region].toMeters(mesh, window);
		}

		if (sea) {
			out.sea = sea->toMeters(mesh, window);
			std::array<GroundNoise, 2> noises = {waveOf(kShoreWaves[0], kShoreField), waveOf(kShoreWaves[1], kShoreField + 8)};
			for (std::int64_t row = window.firstRow(); row <= window.lastRow(); ++row) {
				const double		north = mesh.rows().northMeters(row);
				GroundNoise::Reader wide = noises[0].reader(north);
				GroundNoise::Reader narrow = noises[1].reader(north);
				window.eachIn(row, [&](std::int64_t, double turn, std::size_t number) {
					float&		meters = out.sea[number];
					const float near = fade(std::abs(meters), kShoreFadeFrom, kShoreFadeTo);
					if (near > 0.0F) {
						meters += near * (kShoreWaves[0].height * wide.at(turn) + kShoreWaves[1].height * narrow.at(turn));
						out.noiseSamples += 2;
					}
				});
			}
		}
		return out;
	}

} // namespace world::globe
