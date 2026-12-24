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
#include <limits>
#include <numbers>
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

		// What open water has where none is near. Enough to lie past kAmountMeters from any other.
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

		// The two highest scores. None is below 0, what a biome with no share has.
		struct Leads {
			float first = 0.0F;
			float second = 0.0F;
		};
		Leads leadsIn(std::span<const float> scores) {
			Leads out;
			for (const float score : scores) {
				out.second = std::max(out.second, std::min(out.first, score));
				out.first = std::max(out.first, score);
			}
			return out;
		}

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
		// With no other in the window its edges are far, as they are for a window that has others elsewhere. Where no other has a
		// share, the highest biome has a third at least, and an edge could only seem near with the waves of two or three
		// biomes all at their lowest there.
		if (out.land.size() + out.water.size() < 2) {
			return out;
		}
		// Open water is the bed of whatever other water there is, so that a river far from a wetland has the same bed
		// whether or not the window reaches the wetland.
		const GroundRules* openWater = &groundRulesOf(Biome::Ocean);
		if (!out.water.empty() && std::ranges::find(out.water, openWater, &BiomeRegions::Region::rules) == out.water.end()) {
			out.water.push_back({.rules = openWater, .meters = {}});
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

		// Scores of the regions, land first, then the water's.
		const std::size_t				lands = out.land.size();
		std::vector<std::vector<float>> scores(lands + out.water.size(), std::vector<float>(window.size()));
		std::vector<float>				seaLead(out.land.empty() || out.water.empty() ? 0 : window.size());
		std::vector<float>				atPoint(candidates.size());
		std::vector<float>				inRegion(scores.size());
		std::vector<float>				beforeWaves(scores.size());
		const auto						regionOf = [&](const Candidate& candidate) {
			 return candidate.water ? lands + candidate.region : candidate.region;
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
				const CoarseLattice::Blend at = blend.at(turn);
				// A biome with no share here has to do as if the window had none of it at all: a neighbour's may not.
				std::ranges::fill(inRegion, 0.0F);
				for (std::size_t i = 0; i < candidates.size(); ++i) {
					atPoint[i] = at.of(candidates[i].score);
					float& best = inRegion[regionOf(candidates[i])];
					best = std::max(best, atPoint[i]);
				}
				const Leads land = leadsIn(std::span(inRegion).first(lands));
				const Leads water = leadsIn(std::span(inRegion).subspan(lands));
				float		landAtSea = land.first;
				float		waterAtSea = water.first;
				// Each edge has its own fine waves' height, so that how far the sea is changes nothing between two lands.
				const float seaHeight = seaLead.empty() ? 0.0F : kFineWave.height * nearEdge(waterAtSea - landAtSea);
				const float landHeight = lands < 2 ? 0.0F : kFineWave.height * nearEdge(land.first - land.second);
				const float islandHeight = lands < 2 ? 0.0F : kIslandWave.height * nearEdge(land.first - land.second);
				const float waterHeight = scores.size() - lands < 2 ? 0.0F : kFineWave.height * nearEdge(water.first - water.second);
				if (seaHeight > 0.0F || landHeight > 0.0F || waterHeight > 0.0F) {
					beforeWaves = inRegion;
					std::ranges::fill(inRegion, 0.0F);
					landAtSea = 0.0F;
					waterAtSea = 0.0F;
					for (std::size_t i = 0; i < candidates.size(); ++i) {
						const bool		  isWater = candidates[i].water;
						const std::size_t region = regionOf(candidates[i]);
						const float		  highest = isWater ? water.first : land.first;
						const float		  fineHeight = isWater ? waterHeight : landHeight;
						const float		  ownIslands = isWater ? 0.0F : islandHeight;
						// One that no waves can make the highest of its region, or of all land or water, goes without.
						// Waves change a score by their heights at most.
						const bool	turnsSea = seaHeight > 0.0F && highest - atPoint[i] <= 2.0F * seaHeight;
						const bool	turnsRegion = fineHeight > 0.0F && beforeWaves[region] - atPoint[i] <= 2.0F * (fineHeight + ownIslands);
						const float waves = turnsSea || turnsRegion ? std::min(1.0F, at.of(candidates[i].shares) / kFullWavesShare) : 0.0F;
						float		score = atPoint[i];
						float		scoreAtSea = atPoint[i];
						if (waves > 0.0F) {
							const float wave = waves * fine[i].at(turn);
							++out.noiseSamples;
							scoreAtSea += turnsSea ? seaHeight * wave : 0.0F;
							if (turnsRegion) {
								score += fineHeight * wave;
								if (ownIslands > 0.0F) {
									score += ownIslands * waves * island[i].at(turn);
									++out.noiseSamples;
								}
							}
						}
						inRegion[region] = std::max(inRegion[region], score);
						float& atSea = isWater ? waterAtSea : landAtSea;
						atSea = std::max(atSea, scoreAtSea);
					}
				}
				if (!seaLead.empty()) {
					seaLead[number] = waterAtSea - landAtSea;
				}
				for (std::size_t region = 0; region < scores.size(); ++region) {
					const bool isOpen = region >= lands && out.water[region - lands].rules == openWater;
					scores[region][number] = isOpen ? std::max(inRegion[region], kOpenWaterScore) : inRegion[region];
				}
			});
		}

		const auto toMeters = [&](const std::vector<float>& leads) {
			std::vector<float> meters = slopesOf(mesh, window, leads);
			for (std::size_t number = 0; number < meters.size(); ++number) {
				meters[number] = metersFromEdge(leads[number], meters[number], kFlattestLead);
			}
			return meters;
		};
		const auto fillRegions = [&](std::vector<BiomeRegions::Region>& regions, std::size_t first) {
			if (regions.size() < 2) {
				return;
			}
			std::vector<float> lead(window.size());
			for (std::size_t region = 0; region < regions.size(); ++region) {
				for (std::size_t number = 0; number < window.size(); ++number) {
					float others = 0.0F;
					for (std::size_t other = 0; other < regions.size(); ++other) {
						others = other == region ? others : std::max(others, scores[first + other][number]);
					}
					lead[number] = scores[first + region][number] - others;
				}
				regions[region].meters = toMeters(lead);
			}
		};
		fillRegions(out.land, 0);
		fillRegions(out.water, lands);

		if (!seaLead.empty()) {
			out.sea = toMeters(seaLead);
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
