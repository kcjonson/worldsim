#include "GroundAmounts.h"

#include "CoarseLattice.h"
#include "GroundNoise.h"
#include "GroundRules.h"
#include "MeshSlope.h"
#include "WaterDepth.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace world::globe {

	using generation::PatchField;

	namespace {

		constexpr std::size_t kMud = 0;
		constexpr std::size_t kGroundCount = kGroundSurfaces.size();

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

		// How far mud goes up the bank swells and shrinks along the water, and where it is below 0 grass comes down to it. It
		// goes 3 m in under the water. Further in, the bed is the water's own.
		constexpr float					kMudMiddleMeters = 1.65F;
		constexpr float					kMudSwellMeters = 2.35F;
		constexpr float					kWidestMudMeters = kMudMiddleMeters + kMudSwellMeters;
		constexpr float					kBedMeters = 3.0F;
		// Where the water is this deep or deeper, the bed decides alone, however wide the mud is.
		constexpr float					kBedOnlyMeters = 0.5F * (kBedMeters - (kMudMiddleMeters - kMudSwellMeters));
		constexpr std::int32_t			kMudField = 0x40;
		constexpr std::array<double, 2> kMudWaves = {30.0, 11.0}; // metres
		static_assert(kWidestMudMeters + kAmountMeters <= std::min(kWaterDepthReach, kFarthestFromEdge));

		class MudWidth {
		  public:
			explicit MudWidth(const GroundCoverArgs& args)
				: broad(waveOf(args, 0)),
				  narrow(waveOf(args, 1)) {}

			void goTo(double north) {
				broadReader = broad.reader(north);
				narrowReader = narrow.reader(north);
			}

			// In metres, always less than kWidestMudMeters.
			float at(double turn) {
				const float swell = 0.4F + 4.5F * broadReader.at(turn) + 2.0F * narrowReader.at(turn);
				return kMudMiddleMeters + kMudSwellMeters * swell / std::sqrt(1.0F + swell * swell);
			}

			static constexpr std::int64_t kSamples = static_cast<std::int64_t>(kMudWaves.size());

		  private:
			static GroundNoise waveOf(const GroundCoverArgs& args, std::size_t number) {
				return GroundNoise(
					{.planet = args.mesh.planet(),
					 .wavelengthMeters = kMudWaves[number],
					 .seed = generation::patchSeed(args.worldSeed, kMudField) + static_cast<std::uint32_t>(number)}
				);
			}

			GroundNoise			broad;
			GroundNoise			narrow;
			GroundNoise::Reader broadReader;
			GroundNoise::Reader narrowReader;
		};

		std::size_t numberOf(Surface surface) {
			return static_cast<std::size_t>(std::ranges::find(kGroundSurfaces, surface) - kGroundSurfaces.begin());
		}

		bool takesMud(std::size_t ground) {
			return kGroundSurfaces[ground] != Surface::Rock && kGroundSurfaces[ground] != Surface::Snow && ground != kMud;
		}

		using Block = std::array<float, kBlockPoints>;
		using BlockMeters = std::array<Block, kGroundCount>;

		// Some neighbouring points of a row.
		struct RowBlock {
			std::int64_t			row = 0;
			std::int64_t			first = 0; // counted from the west end of the row's run
			std::size_t				number = 0;
			std::span<const double> turns;

			std::size_t size() const { return turns.size(); }
		};

		// Where in a lap the points of a row are, for the last few rows asked for.
		class RowTurns {
		  public:
			explicit RowTurns(const MeshWindow& ofWindow)
				: window(ofWindow) {}

			std::span<const double> of(std::int64_t row) {
				Kept& kept = rows[static_cast<std::size_t>(row - window.firstRow()) % rows.size()];
				if (kept.row != row || kept.turns.empty()) {
					kept.row = row;
					kept.turns.clear();
					window.eachIn(row, [&](std::int64_t, double turn, std::size_t) { kept.turns.push_back(turn); });
				}
				return kept.turns;
			}

		  private:
			struct Kept {
				std::int64_t		row = 0;
				std::vector<double> turns;
			};
			const MeshWindow&	window;
			std::array<Kept, 3> rows;
		};

		// The first waves of the fields that are blended, which every region reads alike.
		class CoarseFields {
		  public:
			explicit CoarseFields(const GroundCoverArgs& coverArgs)
				: args(coverArgs) {}

			const CoarseLattice& points() {
				if (!lattice) {
					lattice.emplace(args.mesh, args.window, kCoarseMeters);
				}
				return *lattice;
			}

			const std::vector<float>& of(PatchField field, const GroundNoise& noise) {
				std::vector<float>& values = fields[static_cast<std::size_t>(field)];
				if (values.empty()) {
					values.resize(points().size());
					GroundNoise::Reader reader;
					double				readerNorth = std::numeric_limits<double>::max();
					points().each([&](double north, double turn, std::size_t number) {
						if (north != readerNorth) {
							reader = noise.reader(north);
							readerNorth = north;
						}
						values[number] = reader.at(turn);
					});
					samples += static_cast<std::int64_t>(values.size());
				}
				return values;
			}

			std::int64_t samplesRead() const { return samples; }

		  private:
			const GroundCoverArgs&										 args;
			std::optional<CoarseLattice>								 lattice;
			std::array<std::vector<float>, generation::kPatchFieldCount> fields;
			std::int64_t												 samples = 0;
		};

		// One patch field as the rules of one region read it. Going north through the window only three rows of it are kept, and
		// of those only the blocks that something is read from are worked out.
		class FieldRows {
		  public:
			FieldRows(
				const GroundCoverArgs&			 args,
				CoarseFields&					 coarseFields,
				PatchField						 patchField,
				std::span<const GroundPatchRule> regionRules
			)
				: field(patchField),
				  mesh(args.mesh),
				  window(args.window),
				  wavelength(generation::kPatchWavelengthsM[static_cast<std::size_t>(field)]),
				  wide({.planet = mesh.planet(), .wavelengthMeters = wavelength, .seed = seedOf(args)}),
				  fine({.planet = mesh.planet(), .wavelengthMeters = wavelength / 2.0, .seed = seedOf(args) + 1U}) {
				for (const GroundPatchRule& rule : regionRules) {
					if (rule.field == field) {
						thresholds.push_back(rule.threshold);
					}
				}
				if (wavelength >= kShortestBlendedMeters) {
					lattice = &coarseFields.points();
					coarse = &coarseFields.of(field, wide);
				}
			}

			PatchField	 of() const { return field; }
			std::int64_t samplesRead() const { return samples; }

			// For the block's points from `begin` to before `end`.
			void read(
				const SlopeBlock& slopes,
				const RowBlock&	  block,
				std::size_t		  begin,
				std::size_t		  end,
				RowTurns&		  turns,
				Block&			  values,
				Block&			  steepness
			) {
				const auto valuesOf = [&](std::int64_t row, std::int64_t from, std::int64_t to) {
					return need(row, from, to, turns);
				};
				const auto		   first = block.first + static_cast<std::int64_t>(begin);
				const auto		   last = block.first + static_cast<std::int64_t>(end);
				const float* const own = valuesOf(block.row, first, last);
				std::copy(own + first, own + last, values.begin() + static_cast<std::ptrdiff_t>(begin));
				slopes.read(begin, end, valuesOf, steepness);
			}

		  private:
			struct Row {
				std::int64_t						 row = std::numeric_limits<std::int64_t>::min();
				std::vector<float>					 values;
				std::vector<std::uint8_t>			 isRead; // for each block
				GroundNoise::Reader					 wide;
				GroundNoise::Reader					 fine;
				std::optional<CoarseLattice::Reader> blend;
			};

			std::uint32_t seedOf(const GroundCoverArgs& args) const {
				return generation::patchSeed(args.worldSeed, static_cast<std::int32_t>(field));
			}

			// The only way to a row's values, of which those from `from` to before `to` are worked out by then.
			const float* need(std::int64_t number, std::int64_t from, std::int64_t to, RowTurns& turns) {
				Row& row = rows[static_cast<std::size_t>(number - window.firstRow()) % rows.size()];
				if (row.row != number) {
					const double north = mesh.rows().northMeters(number);
					const auto	 count = static_cast<std::size_t>(window.run(number).count);
					row.row = number;
					row.values.resize(count);
					row.isRead.assign(count / kBlock + 1, 0);
					row.wide = wide.reader(north);
					row.fine = fine.reader(north);
					if (lattice) {
						row.blend = lattice->reader(north);
					}
				}
				for (auto block = static_cast<std::size_t>(from) / kBlock; block * kBlock < static_cast<std::size_t>(to); ++block) {
					if (row.isRead[block] == 0) {
						row.isRead[block] = 1;
						const std::span<const double> inRow = turns.of(number);
						const std::size_t			  first = block * kBlock;
						const std::size_t			  count = std::min(kBlock, inRow.size() - first);
						work(row, inRow.subspan(first, count), std::span(row.values).subspan(first, count));
					}
				}
				return row.values.data();
			}

			void work(Row& row, std::span<const double> turns, std::span<float> out) {
				if (row.blend) {
					for (std::size_t i = 0; i < out.size(); ++i) {
						out[i] = row.blend->at(turns[i]).of(*coarse);
					}
				} else {
					row.wide.read(turns, out);
					samples += static_cast<std::int64_t>(out.size());
				}
				Block nearest;
				nearest.fill(1.0F);
				for (std::size_t i = 0; i < out.size(); ++i) {
					out[i] /= generation::kPatchOctavesTotal;
				}
				for (const float threshold : thresholds) {
					for (std::size_t i = 0; i < out.size(); ++i) {
						nearest[i] = std::min(nearest[i], std::abs(out[i] - threshold));
					}
				}
				// Only the points that have any of the finer wave.
				Block finer;
				for (std::size_t from = 0; from < out.size();) {
					if (nearest[from] >= kFineFadeTo) {
						++from;
						continue;
					}
					std::size_t to = from + 1;
					while (to < out.size() && nearest[to] < kFineFadeTo) {
						++to;
					}
					row.fine.read(turns.subspan(from, to - from), std::span(finer).subspan(from, to - from));
					samples += static_cast<std::int64_t>(to - from);
					for (std::size_t i = from; i < to; ++i) {
						const float near = fade(nearest[i], kFineFadeFrom, kFineFadeTo);
						out[i] += near * (generation::kPatchSecondOctave / generation::kPatchOctavesTotal) * finer[i];
					}
					from = to;
				}
			}

			static constexpr std::size_t kBlock = 16; // points read at once

			PatchField				  field;
			const GroundMesh&		  mesh;
			const MeshWindow&		  window;
			double					  wavelength;
			GroundNoise				  wide;
			GroundNoise				  fine;
			std::vector<float>		  thresholds;
			const CoarseLattice*	  lattice = nullptr; // where the field is blended
			const std::vector<float>* coarse = nullptr;
			std::array<Row, 3>		  rows;
			std::int64_t			  samples = 0;
		};

		// One region's rules.
		class RuleRows {
		  public:
			RuleRows(const GroundCoverArgs& args, CoarseFields& coarseFields, const BiomeRegions::Region& ofRegion)
				: region(ofRegion),
				  otherwise(numberOf(region.rules->otherwise)) {
				for (const GroundPatchRule& rule : region.rules->patches()) {
					const auto found = std::ranges::find(fields, rule.field, &FieldRows::of);
					patches.push_back(
						{.rule = rule, .ground = numberOf(rule.surface), .field = static_cast<std::size_t>(found - fields.begin())}
					);
					if (found == fields.end()) {
						fields.emplace_back(args, coarseFields, rule.field, region.rules->patches());
					}
				}
			}

			template <typename Visit>
			void eachGround(const Visit& visit) const {
				visit(otherwise);
				for (const Patch& patch : patches) {
					visit(patch.ground);
				}
			}

			std::int64_t samplesRead() const {
				std::int64_t out = 0;
				for (const FieldRows& field : fields) {
					out += field.samplesRead();
				}
				return out;
			}

			// `inside` is how far each point is in what the region is a part of.
			void addTo(
				BlockMeters&			   meters,
				const RowBlock&			   block,
				const Block&			   inside,
				std::optional<SlopeBlock>& slopes,
				const SlopeBlock::Args&	   slopeArgs,
				RowTurns&				   turns
			) {
				const std::size_t count = block.size();
				Block			  left;
				if (region.meters.empty()) {
					for (std::size_t i = 0; i < count; ++i) {
						left[i] = std::min(inside[i], kFarthestFromEdge);
					}
				} else {
					const float* const own = region.meters.data() + block.number;
					for (std::size_t i = 0; i < count; ++i) {
						left[i] = std::min(inside[i], own[i]);
					}
				}
				std::size_t read = fields.size();
				std::size_t begin = 0;
				std::size_t end = count;
				Block		values;
				Block		steepness;
				for (const Patch& patch : patches) {
					if (patch.field != read) {
						// Past the reach of the amounts it makes no difference what the field is.
						while (begin < end && left[begin] <= -kAmountMeters) {
							++begin;
						}
						while (end > begin && left[end - 1] <= -kAmountMeters) {
							--end;
						}
						if (begin == end) {
							return;
						}
						if (!slopes) {
							slopes.emplace(slopeArgs);
						}
						read = patch.field;
						fields[read].read(*slopes, block, begin, end, turns, values, steepness);
					}
					Block&		ground = meters[patch.ground];
					const float sign = patch.rule.above ? 1.0F : -1.0F;
					const float threshold = patch.rule.threshold;
					for (std::size_t i = begin; i < end; ++i) {
						const float past = metersFromEdge(sign * (values[i] - threshold), steepness[i], kFlattestPatch);
						ground[i] = std::max(ground[i], std::min(left[i], past));
						left[i] = std::min(left[i], -past);
					}
				}
				Block& ground = meters[otherwise];
				for (std::size_t i = 0; i < count; ++i) {
					ground[i] = std::max(ground[i], left[i]);
				}
			}

		  private:
			struct Patch {
				GroundPatchRule rule;
				std::size_t		ground = 0;
				std::size_t		field = 0;
			};
			const BiomeRegions::Region& region;
			std::size_t					otherwise;
			std::vector<Patch>			patches;
			std::vector<FieldRows>		fields;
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

		CoarseFields		  coarseFields(args);
		std::vector<RuleRows> land;
		std::vector<RuleRows> water;
		std::vector<bool>	  isUsed(kGroundCount, false);
		const auto			  use = [&](std::size_t ground) {
			   isUsed[ground] = true;
		};
		for (const BiomeRegions::Region& region : args.biomes.land) {
			land.emplace_back(args, coarseFields, region).eachGround(use);
		}
		const std::size_t sand = numberOf(Surface::Sand);
		if (!args.depth.empty()) {
			for (const BiomeRegions::Region& region : args.biomes.water) {
				water.emplace_back(args, coarseFields, region).eachGround(use);
			}
			use(sand);
			use(kMud);
		}
		std::vector<std::size_t> grounds; // that any point of the window may have, from the lowest
		for (std::size_t ground = 0; ground < kGroundCount; ++ground) {
			if (isUsed[ground]) {
				grounds.push_back(ground);
			}
		}

		MudWidth	mudWidth(args);
		RowTurns	turns(window);
		BlockMeters meters;
		Block		inside;
		for (std::int64_t row = window.firstRow(); row <= window.lastRow(); ++row) {
			const MeshWindow::Run& run = window.run(row);
			mudWidth.goTo(args.mesh.rows().northMeters(row));
			for (std::int64_t first = 0; first < run.count; first += kBlockPoints) {
				const auto	   count = static_cast<std::size_t>(std::min(kBlockPoints, run.count - first));
				const RowBlock block{
					.row = row,
					.first = first,
					.number = run.offset + static_cast<std::size_t>(first),
					.turns = turns.of(row).subspan(static_cast<std::size_t>(first), count)
				};
				const SlopeBlock::Args	  slopeArgs{.mesh = args.mesh, .window = window, .row = row, .first = first, .turns = block.turns};
				std::optional<SlopeBlock> slopes;
				for (const std::size_t ground : grounds) {
					meters[ground].fill(-kFarthestFromEdge);
				}

				const float* const depth = args.depth.empty() ? nullptr : args.depth.data() + block.number;
				const auto		   depths = depth == nullptr ? std::pair(-kFarthestFromEdge, -kFarthestFromEdge) : [&] {
					const auto [least, most] = std::minmax_element(depth, depth + count);
					return std::pair(*least, *most);
				}();
				if (depths.first < kBedMeters + kAmountMeters) {
					for (std::size_t i = 0; i < count; ++i) {
						inside[i] = kBedMeters - (depth == nullptr ? -kFarthestFromEdge : depth[i]);
					}
					for (RuleRows& rules : land) {
						rules.addTo(meters, block, inside, slopes, slopeArgs, turns);
					}
				}
				if (depths.second > kBedMeters - kAmountMeters) {
					for (std::size_t i = 0; i < count; ++i) {
						inside[i] = depth[i] - kBedMeters;
					}
					if (water.empty()) {
						for (std::size_t i = 0; i < count; ++i) {
							meters[sand][i] = std::max(meters[sand][i], inside[i]);
						}
					}
					for (RuleRows& rules : water) {
						rules.addTo(meters, block, inside, slopes, slopeArgs, turns);
					}
				}
				if (depths.second > -(kWidestMudMeters + kAmountMeters) && depths.first < kBedMeters + kAmountMeters) {
					for (std::size_t i = 0; i < count; ++i) {
						if (depth[i] > -(kWidestMudMeters + kAmountMeters) && depth[i] < kBedMeters + kAmountMeters) {
							float into = kBedMeters - depth[i];
							if (depth[i] < kBedOnlyMeters) {
								into = std::min(into, mudWidth.at(block.turns[i]) + depth[i]);
								out.noiseSamples += MudWidth::kSamples;
							}
							for (const std::size_t ground : grounds) {
								if (takesMud(ground)) {
									meters[kMud][i] = std::max(meters[kMud][i], std::min(meters[ground][i], into));
									meters[ground][i] = std::min(meters[ground][i], -into);
								}
							}
						}
					}
				}

				for (std::size_t i = 0; i < count; ++i) {
					const std::size_t number = block.number + i;
					std::size_t		  here = 0;
					float			  most = std::numeric_limits<float>::lowest();
					float			  next = -kAmountMeters;
					for (const std::size_t ground : grounds) {
						const float own = meters[ground][i];
						if (own >= most) {
							next = std::max(next, most);
							most = own;
							here = ground;
						} else {
							next = std::max(next, own);
						}
					}
					std::uint8_t* const amounts = &out.amounts[number * kGroundCount];
					if (next > -kAmountMeters) {
						for (const std::size_t ground : grounds) {
							amounts[ground] = amountOf(meters[ground][i], false);
						}
					}
					amounts[here] = amountOf(next, true);
					out.here[number] = static_cast<std::uint8_t>(here);
					out.toEdge[number] = std::min(std::abs(next), kAmountMeters);
				}
			}
		}
		for (const std::vector<RuleRows>* regions : {&land, &water}) {
			for (const RuleRows& rules : *regions) {
				out.noiseSamples += rules.samplesRead();
			}
		}
		out.noiseSamples += coarseFields.samplesRead();
		return out;
	}

} // namespace world::globe
