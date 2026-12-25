#include "BiomeContest.h"

#include "CoarseLattice.h"
#include "GroundNoise.h"
#include "MeshSlope.h"
#include "MeshStrips.h"
#include "WindowSpots.h"

#include "world/generation/BiomeEdges.h"

#include <glm/geometric.hpp>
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
#include <utility>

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
			{.wavelengthMeters = kShoreLowWavelengthM, .height = static_cast<float>(kShoreLowAmpMm) / 1000.0F},
			{.wavelengthMeters = kBankNoiseWavelengthM, .height = static_cast<float>(kBankNoiseAmpMm) / 1000.0F},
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
			}

			// Where only one side has a share the edge is as far as can be told, or how steeply that one's score rises would
			// say how near the other is, and only windows that have the other would hear of it.
			static std::vector<std::vector<float>>
			toMeters(const GroundMesh& mesh, const MeshWindow& window, const std::vector<const Contest*>& contests) {
				std::vector<std::vector<float>> out(contests.size(), std::vector<float>(window.size()));
				std::vector<double>				turns;
				for (std::int64_t row = window.firstRow(); row <= window.lastRow(); ++row) {
					const MeshWindow::Run& run = window.run(row);
					turns.clear();
					window.eachIn(row, [&](std::int64_t, double turn, std::size_t) { turns.push_back(turn); });
					for (std::int64_t first = 0; first < run.count; first += kBlockPoints) {
						const auto				  count = static_cast<std::size_t>(std::min(kBlockPoints, run.count - first));
						std::optional<SlopeBlock> slopes;
						for (std::size_t i = 0; i < contests.size(); ++i) {
							contests[i]->toMeters(
								{.mesh = mesh,
								 .window = window,
								 .row = row,
								 .first = first,
								 .turns = std::span(turns).subspan(static_cast<std::size_t>(first), count)},
								slopes,
								std::span(out[i]).subspan(run.offset + static_cast<std::size_t>(first), count)
							);
						}
					}
				}
				return out;
			}

		  private:
			void toMeters(const SlopeBlock::Args& args, std::optional<SlopeBlock>& slopes, std::span<float> out) const {
				const std::size_t				number = args.window.run(args.row).offset + static_cast<std::size_t>(args.first);
				std::array<float, kBlockPoints> steepness;
				const auto						met = std::span(isMet).subspan(number, out.size());
				if (std::ranges::find(met, std::uint8_t{1}) != met.end()) {
					if (!slopes) {
						slopes.emplace(args);
					}
					const auto leadsOf = [&](std::int64_t row, std::int64_t, std::int64_t) {
						return leads.data() + args.window.run(row).offset;
					};
					slopes->read(0, out.size(), leadsOf, steepness);
				}
				for (std::size_t i = 0; i < out.size(); ++i) {
					out[i] = met[i] != 0			   ? metersFromEdge(leads[number + i], steepness[i], kFlattestLead)
							 : isHere[number + i] != 0 ? kFarthestFromEdge
													   : -kFarthestFromEdge;
				}
			}

			std::vector<float>		  leads;
			std::vector<std::uint8_t> isMet;
			std::vector<std::uint8_t> isHere;
		};

		glm::dvec3 directionAt(double latitude, double turn) {
			namespace det_math = foundation::det_math;
			const double longitude = 2.0 * std::numbers::pi * turn;
			const double ring = det_math::cos(latitude);
			return {ring * det_math::cos(longitude), ring * det_math::sin(longitude), det_math::sin(latitude)};
		}

		// A lead over its slope tells how far the sea would be if the lead kept falling, so land where it only nearly reaches 0
		// would seem beside water. This puts the real distance to the shore there. Points with the sea next to them keep theirs,
		// and so the shore stays where it is.
		void measureLand(const GroundMesh& mesh, const MeshWindow& window, std::vector<float>& sea) {
			struct Point {
				std::size_t number = 0;
				glm::dvec3	spot{0.0};
			};
			std::vector<std::uint8_t> isBesideSea(sea.size(), 0);
			std::vector<glm::dvec3>	  shore;
			for (const GroundMesh::StripArgs& strip : stripsOf(window)) {
				const GroundMesh::Row south = mesh.row(strip.row);
				const GroundMesh::Row north = mesh.row(strip.row + 1);
				const auto			  numbersFrom = [](const MeshWindow::Run& run, std::int64_t from) {
					   return [&run, from, start = run.within(from)](std::int64_t index) {
						   const std::int64_t within = start + index - from;
						   return run.offset + static_cast<std::size_t>(within >= run.points ? within - run.points : within);
					   };
				};
				const auto southNumber = numbersFrom(window.run(strip.row), strip.southFrom);
				const auto northNumber = numbersFrom(window.run(strip.row + 1), strip.northFrom);
				GroundMesh::eachTriangle(strip, [&](const MeshPoint& a, const MeshPoint& b, const MeshPoint& c, bool southern) {
					const std::array<MeshPoint, 3>	 corners = {a, b, c};
					const std::array<std::size_t, 3> numbers = {
						southNumber(a.index), southern ? southNumber(b.index) : northNumber(b.index), northNumber(c.index)
					};
					const auto isSea = [&](std::size_t corner) {
						return sea[numbers[corner]] >= 0.0F;
					};
					if (isSea(0) == isSea(1) && isSea(0) == isSea(2)) {
						return;
					}
					const auto pointAt = [&](std::size_t corner) {
						const MeshPoint& point = corners[corner];
						return Point{.number = numbers[corner], .spot = (point.row == strip.row ? south : north).spot(point.index)};
					};
					for (std::size_t corner = 0; corner < 3; ++corner) {
						const std::size_t next = (corner + 1) % 3;
						if (isSea(corner) == isSea(next)) {
							continue;
						}
						const Point	 wet = pointAt(isSea(corner) ? corner : next);
						const Point	 dry = pointAt(isSea(corner) ? next : corner);
						const double into = sea[wet.number];
						shore.push_back(wet.spot + (dry.spot - wet.spot) * (into / (into - static_cast<double>(sea[dry.number]))));
						isBesideSea[dry.number] = 1;
					}
				});
			}

			std::vector<float> nearest(sea.size(), kFarthestFromEdge);
			const RowLattice&  rows = mesh.rows();
			WindowSpots		   spots(mesh, window);
			for (const glm::dvec3& spot : shore) {
				const RoughSpot rough = roughSpot(rows.radiusMeters(), spot);
				const double	reach = static_cast<double>(kFarthestFromEdge) + 1.0;
				const auto		first = std::max(static_cast<std::int64_t>(std::floor(rough.northMeters - reach)), window.firstRow());
				const auto		last = std::min(static_cast<std::int64_t>(std::ceil(rough.northMeters + reach)), window.lastRow());
				const auto		isAsked = [&](std::size_t point) {
					 return sea[point] < 0.0F && isBesideSea[point] == 0;
				};
				for (std::int64_t number = first; number <= last; ++number) {
					spots.eachNear(number, rough, reach, isAsked, [&](std::size_t point, const glm::dvec3& at) {
						const glm::dvec3 gap = at - spot;
						const double	 squared = glm::dot(gap, gap);
						const double	 best = nearest[point];
						if (squared < best * best) {
							nearest[point] = static_cast<float>(std::sqrt(squared));
						}
					});
				}
			}
			for (std::size_t point = 0; point < sea.size(); ++point) {
				if (sea[point] < 0.0F && isBesideSea[point] == 0) {
					sea[point] = -nearest[point];
				}
			}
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

		constexpr float		  kAbsent = std::numeric_limits<float>::lowest(); // the score of a biome with no share at a point
		constexpr std::size_t kNobody = std::numeric_limits<std::size_t>::max();

		// Windows have their candidates in different orders, so of two as high it is the one that Biome has first.
		template <typename Among>
		std::size_t highest(const std::vector<Candidate>& candidates, const std::vector<float>& scores, const Among& isAmong) {
			std::size_t best = kNobody;
			for (std::size_t i = 0; i < candidates.size(); ++i) {
				if (scores[i] != kAbsent && isAmong(candidates[i]) &&
					(best == kNobody || scores[i] > scores[best] ||
					 (scores[i] == scores[best] && candidates[i].biome < candidates[best].biome))) {
					best = i;
				}
			}
			return best;
		}

	} // namespace

	bool hasBiomeWater(const BiomeRegionsArgs& args) {
		bool isFound = false;
		CoarseLattice(args.mesh, args.window, kCoarseMeters).each([&](double north, double turn, std::size_t) {
			isFound = isFound || std::ranges::any_of(
									 args.planet.at(directionAt(north / args.mesh.rows().radiusMeters(), turn)).all(),
									 isBiomeWater,
									 &worldgen::globe::BiomeShare::biome
								 );
		});
		return isFound;
	}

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
			const worldgen::globe::BiomeShares shares = args.planet.at(directionAt(north / mesh.rows().radiusMeters(), turn));
			for (const worldgen::globe::BiomeShare& entry : shares.all()) {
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
		if (candidates.size() == 1 && out.land.size() + out.water.size() < 2) {
			out.biomes = {candidates.front().biome};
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
		std::vector<float> scores(candidates.size()); // atPoint with the waves between regions
		std::vector<float> biomeScores(candidates.size());
		std::vector<Biome> landBiomes(out.land.empty() ? 0 : window.size());
		std::vector<Biome> waterBiomes(out.water.empty() ? 0 : window.size());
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
		// The biome that has a point of the land, or of the water. Those of one region had the ground as one, so among them it
		// takes waves of their own.
		const auto biomeOf = [&](bool water, std::size_t count, const auto& waves) {
			const std::size_t ground = highest(candidates, scores, [&](const Candidate& candidate) { return candidate.water == water; });
			if (count < 2) {
				return ground;
			}
			const auto isSameGround = [&](const Candidate& candidate) {
				return regionOf(candidate) == regionOf(candidates[ground]);
			};
			float first = kAbsent;
			float second = kAbsent;
			for (std::size_t i = 0; i < candidates.size(); ++i) {
				biomeScores[i] = shares[i] > 0.0F && isSameGround(candidates[i]) ? atPoint[i] : kAbsent;
				second = std::max(second, std::min(first, biomeScores[i]));
				first = std::max(first, biomeScores[i]);
			}
			if (second == kAbsent) {
				return ground;
			}
			if (const float near = nearEdge(first - second); near > 0.0F) {
				for (std::size_t i = 0; i < candidates.size(); ++i) {
					biomeScores[i] += biomeScores[i] == kAbsent ? 0.0F : near * waves(i);
				}
			}
			return highest(candidates, biomeScores, isSameGround);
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
				std::array<std::size_t, 2> counts{}; // of land biomes and of water's
				for (std::size_t i = 0; i < candidates.size(); ++i) {
					shares[i] = at.of(candidates[i].shares);
					scores[i] = kAbsent;
					if (shares[i] > 0.0F) {
						atPoint[i] = at.of(candidates[i].score);
						scores[i] = atPoint[i];
						++counts[candidates[i].water ? 1 : 0];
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
						scores[i] = score;
						float& best = inRegion[regionOf(candidates[i])];
						best = std::max(best, score);
						float& atSea = isWater ? waterAtSea : landAtSea;
						atSea = std::max(atSea, scoreAtSea);
					}
				}
				const auto biomeWaves = [&](std::size_t i) {
					const bool isWater = candidates[i].water;
					out.noiseSamples += isWater ? 1 : 2;
					return std::min(1.0F, shares[i] / kFullWavesShare) *
						   (kFineWave.height * fine[i].at(turn) + (isWater ? 0.0F : kIslandWave.height * island[i].at(turn)));
				};
				if (counts[0] > 0) {
					landBiomes[number] = candidates[biomeOf(false, counts[0], biomeWaves)].biome;
				}
				if (counts[1] > 0) {
					waterBiomes[number] = candidates[biomeOf(true, counts[1], biomeWaves)].biome;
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
		if (contests.size() < 2) {
			out.biomes = std::move(out.allWater ? waterBiomes : landBiomes);
			return out;
		}
		std::vector<const Contest*> met;
		for (const Contest& contest : contests) {
			met.push_back(&contest);
		}
		if (sea) {
			met.push_back(&*sea);
		}
		std::vector<std::vector<float>> meters = Contest::toMeters(mesh, window, met);
		for (std::size_t region = 0; region < contests.size(); ++region) {
			(region < lands ? out.land[region] : out.water[region - lands]).meters = std::move(meters[region]);
		}

		if (sea) {
			out.sea = std::move(meters.back());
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
			measureLand(mesh, window, out.sea);
		}
		out.biomes = std::move(out.allWater ? waterBiomes : landBiomes);
		for (std::size_t point = 0; point < out.sea.size(); ++point) {
			out.biomes[point] = out.sea[point] >= 0.0F ? waterBiomes[point] : out.biomes[point];
		}
		return out;
	}

} // namespace world::globe
