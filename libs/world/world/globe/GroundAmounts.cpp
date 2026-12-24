#include "GroundAmounts.h"

#include "CoarseLattice.h"
#include "GroundNoise.h"
#include "GroundRules.h"
#include "MeshSlope.h"

#include "world/chunk/TilePostProcessor.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace world::globe {

	using generation::kPatchFieldCount;
	using generation::PatchField;

	namespace {

		constexpr std::size_t kMud = 0;
		constexpr std::size_t kGroundCount = kGroundSurfaces.size();
		using Meters = std::array<float, kGroundCount>;

		// Between points 2 m apart a wave loses its peaks, and most between rows of them, so that patches would show the rows.
		// It takes a wave this long for that not to matter. Shorter ones are read at every point.
		constexpr double kCoarseMeters = 2.0;
		constexpr double kShortestBlendedMeters = 20.0;

		// The finer wave moves a field by a third at most, and hardly ever by 0.22. Further from every threshold than that it
		// fades, and past the second it is left out.
		constexpr float kFineFadeFrom = 0.22F;
		constexpr float kFineFadeTo = 0.30F;

		// A patch field usually changes by 0.05 to 0.1 a metre.
		constexpr float kFlattestPatch = 0.02F;

		// Mud goes 1.8 to 3 m up the bank: as wide on average as the sheet's scattered tiles, and never wider. It goes as far
		// in under the water. Further in, the bed is the water's own.
		constexpr float kMudMeters = [] {
			double meters = 0.0;
			double from = 0.0;
			for (const TilePostProcessor::MudBand& band : TilePostProcessor::kMudBands) {
				meters += (band.reachMm - from) * band.probability / 1000.0;
				from = band.reachMm;
			}
			return static_cast<float>(meters);
		}();
		constexpr float		   kMudWander = static_cast<float>(TilePostProcessor::kMudBands.back().reachMm / 1000.0) - kMudMeters;
		constexpr double	   kMudWavelengthMeters = 6.0;
		constexpr float		   kBedMeters = 3.0F;
		constexpr std::int32_t kMudField = 0x40;

		std::size_t numberOf(Surface surface) {
			return static_cast<std::size_t>(std::ranges::find(kGroundSurfaces, surface) - kGroundSurfaces.begin());
		}

		bool takesMud(std::size_t ground) {
			return kGroundSurfaces[ground] != Surface::Rock && kGroundSurfaces[ground] != Surface::Snow && ground != kMud;
		}

		// The rules of one region with their fields read, as metres past each threshold.
		struct ReadRules {
			struct Patch {
				std::size_t		   ground = 0;
				std::vector<float> meters;
			};
			std::vector<Patch>		  patches;
			std::size_t				  otherwise = 0;
			const std::vector<float>* region = nullptr;

			float regionMeters(std::size_t number) const { return region->empty() ? kFarthestFromEdge : (*region)[number]; }

			void addTo(Meters& meters, std::size_t number, float inside) const {
				float left = std::min(inside, regionMeters(number));
				for (const Patch& patch : patches) {
					const float past = patch.meters[number];
					meters[patch.ground] = std::max(meters[patch.ground], std::min(left, past));
					left = std::min(left, -past);
				}
				meters[otherwise] = std::max(meters[otherwise], left);
			}
		};

		class RuleReader {
		  public:
			RuleReader(const GroundCoverArgs& coverArgs, std::int64_t& noiseSamples)
				: args(coverArgs),
				  samples(noiseSamples) {}

			// `isWanted` says which points matter at all.
			template <typename Wanted>
			ReadRules read(const BiomeRegions::Region& region, const Wanted& isWanted) {
				ReadRules out;
				out.region = &region.meters;
				out.otherwise = numberOf(region.rules->otherwise);
				std::vector<std::uint8_t> wanted(args.window.size());
				for (std::size_t number = 0; number < wanted.size(); ++number) {
					wanted[number] = isWanted(number) && (region.meters.empty() || region.meters[number] > -kFarthestFromEdge) ? 1 : 0;
				}
				addSlopePoints(args.mesh, args.window, wanted);
				std::array<std::vector<float>, kPatchFieldCount> values;
				std::array<std::vector<float>, kPatchFieldCount> slopes;
				for (const GroundPatchRule& rule : region.rules->patches()) {
					const auto field = static_cast<std::size_t>(rule.field);
					if (values[field].empty()) {
						values[field] = readField(rule.field, region.rules->patches(), wanted);
						slopes[field] = slopesOf(args.mesh, args.window, values[field]);
					}
					ReadRules::Patch patch{.ground = numberOf(rule.surface), .meters = std::vector<float>(args.window.size())};
					for (std::size_t number = 0; number < patch.meters.size(); ++number) {
						const float past = rule.above ? values[field][number] - rule.threshold : rule.threshold - values[field][number];
						patch.meters[number] = metersFromEdge(past, slopes[field][number], kFlattestPatch);
					}
					out.patches.push_back(std::move(patch));
				}
				return out;
			}

		  private:
			std::vector<float>
			readField(PatchField field, std::span<const GroundPatchRule> rules, const std::vector<std::uint8_t>& wanted) {
				const auto			number = static_cast<std::size_t>(field);
				const std::uint32_t seed = generation::patchSeed(args.worldSeed, static_cast<std::int32_t>(field));
				const double		wavelength = generation::kPatchWavelengthsM[number];
				const GroundNoise	wide({.planet = args.mesh.planet(), .wavelengthMeters = wavelength, .seed = seed});
				const GroundNoise	fine({.planet = args.mesh.planet(), .wavelengthMeters = wavelength / 2.0, .seed = seed + 1U});
				const bool			isBlended = wavelength >= kShortestBlendedMeters;
				if (isBlended) {
					readCoarse(wide, coarse[number]);
				}
				std::vector<float> out(args.window.size());
				for (std::int64_t row = args.window.firstRow(); row <= args.window.lastRow(); ++row) {
					const double						 north = args.mesh.rows().northMeters(row);
					GroundNoise::Reader					 wideReader = wide.reader(north);
					GroundNoise::Reader					 fineReader = fine.reader(north);
					std::optional<CoarseLattice::Reader> blend;
					if (isBlended) {
						blend = lattice->reader(north);
					}
					args.window.eachIn(row, [&](std::int64_t, double turn, std::size_t point) {
						if (wanted[point] == 0) {
							return;
						}
						float value = blend ? blend->at(turn).of(coarse[number]) : wideReader.at(turn);
						samples += blend ? 0 : 1;
						value /= generation::kPatchOctavesTotal;
						float nearest = 1.0F;
						for (const GroundPatchRule& rule : rules) {
							nearest = rule.field == field ? std::min(nearest, std::abs(value - rule.threshold)) : nearest;
						}
						const float near = fade(nearest, kFineFadeFrom, kFineFadeTo);
						if (near > 0.0F) {
							value += near * (generation::kPatchSecondOctave / generation::kPatchOctavesTotal) * fineReader.at(turn);
							++samples;
						}
						out[point] = value;
					});
				}
				return out;
			}

			void readCoarse(const GroundNoise& noise, std::vector<float>& values) {
				if (!lattice) {
					lattice.emplace(args.mesh, args.window, kCoarseMeters);
				}
				if (!values.empty()) {
					return;
				}
				values.resize(lattice->size());
				GroundNoise::Reader reader;
				double				readerNorth = std::numeric_limits<double>::max();
				lattice->each([&](double north, double turn, std::size_t number) {
					if (north != readerNorth) {
						reader = noise.reader(north);
						readerNorth = north;
					}
					values[number] = reader.at(turn);
				});
				samples += static_cast<std::int64_t>(values.size());
			}

			const GroundCoverArgs&							 args;
			std::int64_t&									 samples;
			std::optional<CoarseLattice>					 lattice;
			std::array<std::vector<float>, kPatchFieldCount> coarse; // of fields that are blended
		};

	} // namespace

	std::uint8_t amountOf(float metersPastEdge, bool here) {
		const float steps = std::min(std::abs(metersPastEdge) * (127.5F / kAmountMeters), 127.0F);
		return static_cast<std::uint8_t>(here ? 128 + static_cast<int>(steps) : 127 - static_cast<int>(steps));
	}

	GroundCover groundCover(const GroundCoverArgs& args) {
		GroundCover		  out;
		const MeshWindow& window = args.window;
		out.amounts.resize(window.size() * kGroundCount);
		out.here.resize(window.size());
		out.toEdge.resize(window.size());

		const auto depthAt = [&](std::size_t number) {
			return args.depth.empty() ? -kFarthestFromEdge : args.depth[number];
		};
		RuleReader			   reader(args, out.noiseSamples);
		std::vector<ReadRules> land;
		for (const BiomeRegions::Region& region : args.biomes.land) {
			land.push_back(reader.read(region, [&](std::size_t number) { return depthAt(number) < kBedMeters + kAmountMeters; }));
		}
		std::vector<ReadRules> water;
		for (const BiomeRegions::Region& region : args.biomes.water) {
			water.push_back(reader.read(region, [&](std::size_t number) { return depthAt(number) > kBedMeters - kAmountMeters; }));
		}

		const std::size_t sand = numberOf(Surface::Sand);
		const GroundNoise mudNoise(
			{.planet = args.mesh.planet(),
			 .wavelengthMeters = kMudWavelengthMeters,
			 .seed = generation::patchSeed(args.worldSeed, kMudField)}
		);
		for (std::int64_t row = window.firstRow(); row <= window.lastRow(); ++row) {
			GroundNoise::Reader mudReader = mudNoise.reader(args.mesh.rows().northMeters(row));
			window.eachIn(row, [&](std::int64_t, double turn, std::size_t number) {
				const float depth = depthAt(number);
				Meters		meters;
				meters.fill(-kFarthestFromEdge);
				if (depth < kBedMeters + kAmountMeters) {
					for (const ReadRules& rules : land) {
						rules.addTo(meters, number, kBedMeters - depth);
					}
				}
				if (depth > kBedMeters - kAmountMeters) {
					if (water.empty()) {
						meters[sand] = std::max(meters[sand], depth - kBedMeters);
					}
					for (const ReadRules& rules : water) {
						rules.addTo(meters, number, depth - kBedMeters);
					}
				}
				if (depth > -(kMudMeters + kMudWander + kAmountMeters) && depth < kBedMeters + kAmountMeters) {
					const float width = kMudMeters + kMudWander * mudReader.at(turn);
					const float into = std::min(width + depth, kBedMeters - depth);
					++out.noiseSamples;
					for (std::size_t ground = 0; ground < kGroundCount; ++ground) {
						if (takesMud(ground)) {
							meters[kMud] = std::max(meters[kMud], std::min(meters[ground], into));
							meters[ground] = std::min(meters[ground], -into);
						}
					}
				}

				std::size_t here = 0;
				for (std::size_t ground = 1; ground < kGroundCount; ++ground) {
					here = meters[ground] >= meters[here] ? ground : here;
				}
				float next = -kAmountMeters;
				for (std::size_t ground = 0; ground < kGroundCount; ++ground) {
					next = ground == here ? next : std::max(next, meters[ground]);
				}
				for (std::size_t ground = 0; ground < kGroundCount; ++ground) {
					out.amounts[number * kGroundCount + ground] = amountOf(ground == here ? next : meters[ground], ground == here);
				}
				out.here[number] = static_cast<std::uint8_t>(here);
				out.toEdge[number] = std::min(std::abs(next), kAmountMeters);
			});
		}
		return out;
	}

} // namespace world::globe
