#include "BiomeContest.h"

#include "CoarseLattice.h"
#include "GroundNoise.h"
#include "MeshSlope.h"

#include "world/chunk/TerrainPolygonBuilder.h"

#include <math/DeterministicMath.h>
#include <random/HashNoise.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <span>

namespace world::globe {

	namespace {

		// ChunkBiomes' waves (world/chunk/TileBiomes.cpp), which it keeps to itself.
		struct Wave {
			double wavelengthMeters = 0.0;
			float  height = 0.0F; // in shares of the planet
		};
		constexpr std::array<Wave, 2> kWideWaves = {{{200.0, 0.23F}, {50.0, 0.06F}}};
		constexpr Wave				  kFineWave = {12.0, 0.02F};
		// Islands and bays of 3 to 10 m along the edge between two lands. There it is one wave for each pair, 0.08 high.
		// Here each biome has its own, as high between two, or three biomes could each lose to the next and leave none.
		constexpr Wave kIslandWave = {8.0, 0.0566F};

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
		constexpr std::array<Wave, 2> kShoreWaves = {{{26.0, 1.2F}, {6.0, 0.25F}}};
		constexpr float				  kShoreFadeFrom = 4.0F;
		constexpr float				  kShoreFadeTo = 7.0F;

		constexpr std::uint32_t kSaltBiomeEdge = 0xB10E0001U;
		constexpr std::int32_t	kShoreField = 0x7FFE;

		std::uint32_t fieldSeed(std::uint64_t worldSeed, std::int32_t field) {
			return foundation::hash3(
				static_cast<std::int32_t>(kSaltBiomeEdge),
				static_cast<std::int32_t>(worldSeed >> 32U),
				field,
				static_cast<std::uint32_t>(worldSeed)
			);
		}

		// 1 up to `from`, 0 past `to`.
		float fade(float value, float from, float to) {
			const float along = std::clamp((to - value) / (to - from), 0.0F, 1.0F);
			return along * along * (3.0F - 2.0F * along);
		}

		struct Leads {
			float first = std::numeric_limits<float>::lowest() / 4.0F;
			float second = std::numeric_limits<float>::lowest() / 2.0F;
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
			 return GroundNoise({.planet = mesh.planet(), .wavelengthMeters = shape.wavelengthMeters, .seed = fieldSeed(seed, field)});
		};
		const auto fieldOf = [](Biome biome, std::int32_t octave) {
			return static_cast<std::int32_t>(biome) * 8 + octave;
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
						 .fine = waveOf(kFineWave, fieldOf(entry.biome, 2)),
						 .island = waveOf(kIslandWave, fieldOf(entry.biome, 3))}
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
				const GroundNoise	noise = waveOf(kWideWaves[octave], fieldOf(candidate.biome, static_cast<std::int32_t>(octave)));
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
		constexpr float					kNone = std::numeric_limits<float>::lowest() / 4.0F;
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
				std::ranges::fill(inRegion, kNone);
				const auto regionOf = [&](const Candidate& candidate) {
					return candidate.water ? lands + candidate.region : candidate.region;
				};
				for (std::size_t i = 0; i < candidates.size(); ++i) {
					atPoint[i] = at.of(candidates[i].score);
					float& best = inRegion[regionOf(candidates[i])];
					best = std::max(best, atPoint[i]);
				}
				const Leads land = leadsIn(std::span(inRegion).first(lands));
				const Leads water = leadsIn(std::span(inRegion).subspan(lands));
				const float landGap = land.first - land.second;
				const float gap = std::min({landGap, water.first - water.second, std::abs(water.first - land.first)});
				const float fineHeight = kFineWave.height * fade(gap, kLeadFadeFrom, kLeadFadeTo);
				const float islandHeight = kIslandWave.height * fade(landGap, kLeadFadeFrom, kLeadFadeTo);
				if (fineHeight > 0.0F) {
					std::ranges::fill(inRegion, kNone);
					for (std::size_t i = 0; i < candidates.size(); ++i) {
						atPoint[i] += fineHeight * fine[i].at(turn);
						++out.noiseSamples;
						float& best = inRegion[regionOf(candidates[i])];
						best = std::max(best, atPoint[i]);
					}
				}
				if (!seaLead.empty()) {
					seaLead[number] = leadsIn(std::span(inRegion).subspan(lands)).first - leadsIn(std::span(inRegion).first(lands)).first;
				}
				if (islandHeight > 0.0F) {
					std::fill_n(inRegion.begin(), lands, kNone);
					for (std::size_t i = 0; i < candidates.size(); ++i) {
						if (!candidates[i].water) {
							float& best = inRegion[candidates[i].region];
							best = std::max(best, atPoint[i] + islandHeight * island[i].at(turn));
							++out.noiseSamples;
						}
					}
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
					float others = kNone;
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
