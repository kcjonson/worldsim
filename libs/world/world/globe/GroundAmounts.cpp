#include "GroundAmounts.h"

#include "CoarseLattice.h"
#include "GroundNoise.h"
#include "GroundRules.h"
#include "MeshSlope.h"

#include <random/HashNoise.h>

#include <algorithm>
#include <cmath>
#include <optional>

namespace world::globe {

	using generation::PatchField;

	namespace {

		constexpr std::size_t kMud = 0;
		constexpr std::size_t kGroundCount = kGroundSurfaces.size();
		using Meters = std::array<float, kGroundCount>;

		// PatchNoise's.
		constexpr std::uint32_t kSaltPatch = 0x9A7C0001U;
		constexpr float			kFineShare = 0.5F;
		constexpr float			kWavesTotal = 1.0F + kFineShare;

		constexpr double kCoarseMeters = 2.0;

		// The finer wave moves a field by a third at most, and hardly ever by 0.22. Further from every threshold than that it
		// fades, and past the second it is left out.
		constexpr float kFineFadeFrom = 0.22F;
		constexpr float kFineFadeTo = 0.30F;

		// A patch field usually changes by 0.05 to 0.1 a metre.
		constexpr float kFlattestPatch = 0.02F;

		// Mud goes 1.8 to 3 m up the bank, as wide on average as today's scattered tiles (TilePostProcessor::kMudBands), and
		// as far in under the water. Further in, the bed is the water's own.
		constexpr float		   kMudMeters = 2.4F;
		constexpr float		   kMudWander = 0.6F;
		constexpr double	   kMudWavelengthMeters = 6.0;
		constexpr float		   kBedMeters = 3.0F;
		constexpr std::int32_t kMudField = 0x40;

		std::size_t numberOf(Surface surface) {
			return static_cast<std::size_t>(std::ranges::find(kGroundSurfaces, surface) - kGroundSurfaces.begin());
		}

		bool takesMud(std::size_t ground) {
			return kGroundSurfaces[ground] != Surface::Rock && kGroundSurfaces[ground] != Surface::Snow && ground != kMud;
		}

		std::uint32_t patchSeed(std::uint64_t worldSeed, std::int32_t field) {
			return foundation::hash3(
				static_cast<std::int32_t>(kSaltPatch),
				static_cast<std::int32_t>(worldSeed >> 32U),
				field,
				static_cast<std::uint32_t>(worldSeed)
			);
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
				const auto wanted = [&](std::size_t number) {
					return isWanted(number) && (region.meters.empty() || region.meters[number] > -kFarthestFromEdge);
				};
				std::array<std::vector<float>, kPatchFields> values;
				std::array<std::vector<float>, kPatchFields> slopes;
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
			struct WideWave {
				std::vector<float> values;
			};

			template <typename Wanted>
			std::vector<float> readField(PatchField field, std::span<const GroundPatchRule> rules, const Wanted& wanted) {
				const auto				  number = static_cast<std::size_t>(field);
				const std::uint32_t		  seed = patchSeed(args.worldSeed, static_cast<std::int32_t>(field));
				const std::vector<float>& wide = wideWave(number, seed);
				const GroundNoise		  fine(
					{.planet = args.mesh.planet(), .wavelengthMeters = kPatchWavelengthsMeters[number] / 2.0, .seed = seed + 1U}
				);
				std::vector<float> out(args.window.size());
				for (std::int64_t row = args.window.firstRow(); row <= args.window.lastRow(); ++row) {
					const double		  north = args.mesh.rows().northMeters(row);
					CoarseLattice::Reader blend = lattice->reader(north);
					GroundNoise::Reader	  reader = fine.reader(north);
					args.window.eachIn(row, [&](std::int64_t, double turn, std::size_t point) {
						if (!wanted(point)) {
							return;
						}
						float value = blend.at(turn).of(wide) / kWavesTotal;
						float nearest = 1.0F;
						for (const GroundPatchRule& rule : rules) {
							nearest = rule.field == field ? std::min(nearest, std::abs(value - rule.threshold)) : nearest;
						}
						const float along = std::clamp((kFineFadeTo - nearest) / (kFineFadeTo - kFineFadeFrom), 0.0F, 1.0F);
						if (along > 0.0F) {
							value += along * along * (3.0F - 2.0F * along) * (kFineShare / kWavesTotal) * reader.at(turn);
							++samples;
						}
						out[point] = value;
					});
				}
				return out;
			}

			const std::vector<float>& wideWave(std::size_t field, std::uint32_t seed) {
				if (!lattice) {
					lattice.emplace(args.mesh, args.window, kCoarseMeters);
				}
				std::vector<float>& values = wide[field];
				if (values.empty()) {
					values.resize(lattice->size());
					const GroundNoise noise(
						{.planet = args.mesh.planet(), .wavelengthMeters = kPatchWavelengthsMeters[field], .seed = seed}
					);
					GroundNoise::Reader reader;
					double				readerNorth = 0.0;
					bool				started = false;
					lattice->each([&](double north, double turn, std::size_t number) {
						if (!started || north != readerNorth) {
							reader = noise.reader(north);
							readerNorth = north;
							started = true;
						}
						values[number] = reader.at(turn);
					});
					samples += static_cast<std::int64_t>(values.size());
				}
				return values;
			}

			const GroundCoverArgs&						 args;
			std::int64_t&								 samples;
			std::optional<CoarseLattice>				 lattice;
			std::array<std::vector<float>, kPatchFields> wide;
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
			{.planet = args.mesh.planet(), .wavelengthMeters = kMudWavelengthMeters, .seed = patchSeed(args.worldSeed, kMudField)}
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
