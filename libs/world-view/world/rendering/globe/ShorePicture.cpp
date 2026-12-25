#include "ShorePicture.h"

#include "GlobeLattice.h"

#include <world/globe/GroundAmounts.h>
#include <world/globe/GroundMesh.h>
#include <world/globe/GroundNoise.h>
#include <world/globe/MeshTriangle.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>
#include <numbers>
#include <optional>

namespace worldview::globe {

	using geometry::globe::Place;
	using world::Surface;

	namespace {

		constexpr double kTile = ShorePicture::kTileMeters;
		// Anything nearer to a tile's middle than this may matter to a corner of it.
		constexpr double kTileReach = 0.5 * (kTile + 2.0) * std::numbers::sqrt2 + ShorePicture::kWaterMeters + 0.5;

		constexpr std::size_t numberOf(Surface surface) {
			return static_cast<std::size_t>(
				std::ranges::find(world::globe::kGroundSurfaces, surface) - world::globe::kGroundSurfaces.begin()
			);
		}
		constexpr std::size_t kSand = numberOf(Surface::Sand);
		constexpr std::size_t kMud = numberOf(Surface::Mud);

		struct Look {
			float slope = 0.5F;
			float open = 0.0F;
			float sand = 0.0F;
			float mud = 0.0F;
		};

		struct Shore {
			glm::dvec2 from{0.0};
			glm::dvec2 along{0.0};
			double	   squaredLength = 0.0;
			glm::dvec2 middle{0.0};
			double	   length = 0.0;
			Look	   look;
		};

		struct Reach {
			glm::dvec2 from{0.0};
			glm::dvec2 to{0.0};
			glm::dvec2 arc{0.0};
			glm::dvec2 halfWidth{0.0};
			double	   widestHalf = 0.0;
			glm::dvec2 bend{0.0};
			double	   meanHalfWidth = 1.0;
			std::size_t river = 0;
		};

		// From the nearest spot of a line that begins `aside` before.
		inline glm::dvec2 gapTo(const glm::dvec2& aside, const glm::dvec2& along, double squaredLength) {
			const double past = aside.x * along.x + aside.y * along.y;
			if (past <= 0.0) {
				return aside;
			}
			const double share = past < squaredLength ? past / squaredLength : 1.0;
			return {aside.x - along.x * share, aside.y - along.y * share};
		}

		// The nearest spot of a line, as the share of the way along it.
		inline double nearestShare(const glm::dvec2& at, const glm::dvec2& from, const glm::dvec2& to) {
			const glm::dvec2 along = to - from;
			const double	 length = glm::dot(along, along);
			return length > 0.0 ? std::clamp(glm::dot(at - from, along) / length, 0.0, 1.0) : 0.0;
		}

		inline double cross(const glm::dvec2& a, const glm::dvec2& b) {
			return a.x * b.y - a.y * b.x;
		}

		// Lists of numbers, one for each tile that something is near.
		class Nearby {
		  public:
			explicit Nearby(const FlatSquares& tiles)
				: tiles(tiles),
				  lists(tiles.size()) {}

			void add(std::uint32_t number, const glm::dvec2& from, const glm::dvec2& to, double reach) {
				const glm::dvec2 low = (glm::min(from, to) - reach - tiles.origin) / kTile;
				const glm::dvec2 high = (glm::max(from, to) + reach - tiles.origin) / kTile;
				const int		 lastColumn = std::min(tiles.count.x - 1, static_cast<int>(std::floor(high.x)));
				const int		 lastRow = std::min(tiles.count.y - 1, static_cast<int>(std::floor(high.y)));
				for (int row = std::max(0, static_cast<int>(std::floor(low.y))); row <= lastRow; ++row) {
					for (int column = std::max(0, static_cast<int>(std::floor(low.x))); column <= lastColumn; ++column) {
						lists[tiles.at(column, row)].push_back(number);
					}
				}
			}
			const std::vector<std::uint32_t>& of(std::size_t tile) const { return lists[tile]; }

		  private:
			const FlatSquares&						tiles;
			std::vector<std::vector<std::uint32_t>> lists;
		};

		// Distances to the shore over a square of spots, below 0 in the water.
		class DistanceSquare {
		  public:
			static constexpr int kSide = ShorePicture::kDistanceSide;
			using Meters = std::array<double, static_cast<std::size_t>(kSide* kSide)>;

			DistanceSquare(const std::vector<Shore>& allShores, const glm::dvec2& firstSpot, double stepMeters)
				: shores(allShores),
				  first(firstSpot),
				  step(stepMeters) {}

			// How far the middle of the square is, and the furthest any spot is from there.
			double fromMiddle(std::span<const std::uint32_t> near) const { return metersAt(near, middleOf({0, 0, kSide, kSide})); }
			double reach() const { return reachOf({0, 0, kSide, kSide}); }

			void measure(std::span<const std::uint32_t> near, Meters& meters) {
				kept.assign(near.begin(), near.end());
				measure({0, 0, kSide, kSide}, 0, meters);
			}

		  private:
			struct Part {
				int column = 0;
				int row = 0;
				int wide = 0;
				int high = 0;
			};
			glm::dvec2 middleOf(const Part& part) const {
				return first + glm::dvec2{part.column + 0.5 * (part.wide - 1), part.row + 0.5 * (part.high - 1)} * step;
			}
			double reachOf(const Part& part) const {
				const glm::dvec2 half = glm::dvec2{part.wide - 1, part.high - 1} * (0.5 * step);
				return std::sqrt(glm::dot(half, half));
			}

			// Halved until few spots or lines are left, each part with only the lines that can be nearest to one of its spots:
			// those no further from its middle than the nearest is, and twice the way from there to a corner. `kept` from `begin`
			// on has the lines, and what is after them is free.
			void measure(const Part& part, std::size_t begin, Meters& meters) {
				constexpr int		  kFewSpots = 4;
				constexpr std::size_t kFewLines = 2;
				constexpr double	  kSpare = 1.0e-6;
				const std::size_t	  end = kept.size();
				if ((part.wide <= kFewSpots && part.high <= kFewSpots) || end - begin <= kFewLines) {
					const std::span<const std::uint32_t> near = std::span(kept).subspan(begin);
					for (int row = part.row; row < part.row + part.high; ++row) {
						for (int column = part.column; column < part.column + part.wide; ++column) {
							meters[static_cast<std::size_t>(row * kSide + column)] = metersAt(near, first + glm::dvec2{column, row} * step);
						}
					}
					return;
				}
				const int wide = (part.wide + 1) / 2;
				const int high = (part.high + 1) / 2;
				for (const Part& quarter :
					 {Part{part.column, part.row, wide, high},
					  Part{part.column + wide, part.row, part.wide - wide, high},
					  Part{part.column, part.row + high, wide, part.high - high},
					  Part{part.column + wide, part.row + high, part.wide - wide, part.high - high}}) {
					const glm::dvec2 middle = middleOf(quarter);
					double			 nearest = std::numeric_limits<double>::max();
					squared.resize(end - begin);
					for (std::size_t i = begin; i < end; ++i) {
						const Shore&	 shore = shores[kept[i]];
						const glm::dvec2 gap = gapTo(middle - shore.from, shore.along, shore.squaredLength);
						squared[i - begin] = gap.x * gap.x + gap.y * gap.y;
						nearest = std::min(nearest, squared[i - begin]);
					}
					const double limit = std::sqrt(nearest) + 2.0 * reachOf(quarter) + kSpare;
					for (std::size_t i = begin; i < end; ++i) {
						if (squared[i - begin] <= limit * limit) {
							kept.push_back(kept[i]);
						}
					}
					measure(quarter, end, meters);
					kept.resize(end);
				}
			}

			// Where the nearest spot is a corner, the line that is more nearly square to the way there tells the side.
			double metersAt(std::span<const std::uint32_t> near, const glm::dvec2& at) const {
				constexpr double kSame = 1e-9;
				double			 best = std::numeric_limits<double>::max();
				double			 bestSquareness = -1.0;
				double			 side = 1.0;
				for (const std::uint32_t number : near) {
					const Shore&	 shore = shores[number];
					const glm::dvec2 gap = gapTo(at - shore.from, shore.along, shore.squaredLength);
					const double	 squaredGap = gap.x * gap.x + gap.y * gap.y;
					if (squaredGap > best + kSame) {
						continue;
					}
					const double turn = cross(shore.along, gap);
					const double squareness = std::abs(turn) / std::sqrt(std::max(shore.squaredLength, 1e-18));
					if (squaredGap < best - kSame || squareness > bestSquareness) {
						best = std::min(best, squaredGap);
						bestSquareness = squareness;
						// The water is on the left seen from above, and y runs south.
						side = turn < 0.0 ? -1.0 : 1.0;
					}
				}
				return side * std::sqrt(best);
			}

			const std::vector<Shore>&  shores;
			glm::dvec2				   first;
			double					   step;
			std::vector<std::uint32_t> kept;
			std::vector<double>		   squared;
		};

		inline double sideOf(const Reach& reach, const glm::dvec2& at) {
			return cross(reach.to - reach.from, at - reach.from) < 0.0 ? 1.0 : -1.0;
		}

		struct InChannel {
			double		 fromMiddle = std::numeric_limits<double>::infinity(); // below 0 on the right bank's side
			double		 arc = 0.0;
			double		 width = 1.0;
			double		 bend = 0.0;
			const Reach* of = nullptr;
		};

		inline bool isNarrower(const Reach& one, const Reach& other) {
			return std::pair(one.meanHalfWidth, one.river) < std::pair(other.meanHalfWidth, other.river);
		}

		// The channel a spot is in, by half widths from the middle; in a wide river's water that river's, whatever runs into it.
		inline InChannel channelAt(const std::vector<Reach>& reaches, const std::vector<std::uint32_t>& near, const glm::dvec2& at) {
			InChannel out;
			double	  best = std::numeric_limits<double>::infinity();
			for (const std::uint32_t number : near) {
				const Reach& reach = reaches[number];
				// Most are further than the best so far even where they are widest.
				constexpr double kSpare = 1.0 + 1.0e-9;
				const glm::dvec2 along = reach.to - reach.from;
				const glm::dvec2 off = gapTo(at - reach.from, along, glm::dot(along, along));
				const double	 most = std::max(best, 1.0) * reach.widestHalf * kSpare;
				if (glm::dot(off, off) > most * most) {
					continue;
				}
				const double	 share = nearestShare(at, reach.from, reach.to);
				const glm::dvec2 gap = at - glm::mix(reach.from, reach.to, share);
				const double	 halfWidth = std::lerp(reach.halfWidth.x, reach.halfWidth.y, share);
				const double	 fromMiddle = std::sqrt(glm::dot(gap, gap)) / halfWidth;
				const bool	 isOther = out.of != nullptr && out.of->river != reach.river;
				const bool	 isInWider = isOther && fromMiddle < 1.0 && isNarrower(*out.of, reach);
				const bool	 isInNarrower = isOther && best < 1.0 && isNarrower(reach, *out.of);
				if (isInWider || (fromMiddle < best && !isInNarrower)) {
					best = fromMiddle;
					out = {
						.fromMiddle = sideOf(reach, at) * fromMiddle,
						.arc = std::lerp(reach.arc.x, reach.arc.y, share),
						.width = halfWidth / reach.meanHalfWidth,
						.bend = std::lerp(reach.bend.x, reach.bend.y, share),
						.of = &reach
					};
				}
			}
			return out;
		}

		// The spots of a tile's channel, by which side of the middle each is on, so that between two of them the filter finds the
		// middle however narrow the river. Where two rivers meet, spots side by side of either could have the filter find a middle
		// between them that is not there: at the mouth, where the narrower's middle spreads out into the wider, all take the wider's side,
		// and on the land beyond the wider's take the narrower's.
		class ChannelSquare {
		  public:
			ChannelSquare(const std::vector<Reach>& reaches, const std::vector<std::uint32_t>& near, const glm::dvec2& squareCorner)
				: corner(squareCorner),
				  allReaches(reaches),
				  numbers(near),
				  isMouth(std::ranges::any_of(near, [&](std::uint32_t number) { return reaches[number].river != reaches[near.front()].river; })) {
				for (int row = 0; row < kSide; ++row) {
					for (int column = 0; column < kSide; ++column) {
						spots[index(column, row)] = channelAt(reaches, near, corner + glm::dvec2{column - 1.5, row - 1.5});
					}
				}
			}

			InChannel at(int column, int row) const {
				InChannel out = spots[index(column + 1, row + 1)];
				if (out.of == nullptr || !isMouth) {
					return out;
				}
				if (std::abs(out.fromMiddle) < 1.0 && hasNarrower(*out.of)) {
					return spread(out, out.fromMiddle, *out.of, column, row);
				}
				double			 side = 0.0;
				bool			 isByItsWater = false;
				const glm::dvec2 spot = corner + glm::dvec2{column - 0.5, row - 0.5};
				for (int y = row; y <= row + 2; ++y) {
					for (int x = column; x <= column + 2; ++x) {
						const InChannel& beside = spots[index(x, y)];
						if (beside.of == nullptr) {
							continue;
						}
						const bool isInWater = std::abs(beside.fromMiddle) < 1.0;
						if (beside.of->river == out.of->river) {
							if (isInWater) {
								isByItsWater = true;
							}
						} else if (isNarrower(*out.of, *beside.of)) {
							if (isInWater) {
								return spread(out, std::copysign(2.0, beside.fromMiddle), *beside.of, column, row);
							}
						} else if (side == 0.0) {
							side = sideOf(*beside.of, spot);
						}
					}
				}
				if (!isByItsWater && side != 0.0) {
					out.fromMiddle = std::copysign(out.fromMiddle, side);
				}
				return out;
			}

		  private:
			static constexpr int kSide = ShorePicture::kChannelSide + 2;

			static std::size_t index(int column, int row) { return static_cast<std::size_t>(row * kSide + column); }

			// Whether any river here is narrower than this one.
			bool hasNarrower(const Reach& wide) const {
				return std::ranges::any_of(numbers, [&](std::uint32_t number) {
					return allReaches[number].river != wide.river && isNarrower(allReaches[number], wide);
				});
			}

			// The middle of what runs into `wide`, the broader the further in, so that it needs no sides to be found by.
			InChannel spread(InChannel out, double fromWide, const Reach& wide, int column, int row) const {
				constexpr double kBeginsAt = 0.7;
				const glm::dvec2 at = corner + glm::dvec2{column - 0.5, row - 0.5};
				const double	 inside = std::max(0.0, 1.0 - std::abs(fromWide)) * wide.widestHalf;
				double			 nearest = std::abs(fromWide);
				for (const std::uint32_t number : numbers) {
					const Reach& reach = allReaches[number];
					if (reach.river == wide.river || !isNarrower(reach, wide)) {
						continue;
					}
					const double	 share = nearestShare(at, reach.from, reach.to);
					const glm::dvec2 gap = at - glm::mix(reach.from, reach.to, share);
					const double	 halfWidth = std::lerp(reach.halfWidth.x, reach.halfWidth.y, share) + kBeginsAt + inside;
					nearest = std::min(nearest, std::sqrt(glm::dot(gap, gap)) / halfWidth);
				}
				out.fromMiddle = std::copysign(nearest, fromWide);
				return out;
			}

			glm::dvec2						  corner;
			const std::vector<Reach>&		  allReaches;
			const std::vector<std::uint32_t>& numbers;
			bool							  isMouth;
			std::array<InChannel, static_cast<std::size_t>(kSide * kSide)> spots;
		};

		inline std::uint8_t unitByte(float share) {
			return static_cast<std::uint8_t>(std::lround(std::clamp(share, 0.0F, 1.0F) * 255.0F));
		}

		inline std::int16_t signedShare(double share) {
			return static_cast<std::int16_t>(std::lround(std::clamp(share, -1.0, 1.0) * 32767.0));
		}

		// How far from a shore of this slope its water still changes, by the water's tunables as they start (GroundLook.cpp) and
		// the shader's waves in them.
		double waterMetersBy(float slope) {
			constexpr double kShallows = 0.9;
			constexpr double kLeastSlope = 0.15;
			constexpr double kLongest = 1.35;
			constexpr double kMore = 0.5;
			return std::min(kShallows / std::max<double>(slope, kLeastSlope) * kLongest + kMore, ShorePicture::kWaterMeters);
		}

		// How a shore looks, from the ground beside it and noises of the place.
		class Looks {
		  public:
			explicit Looks(const ShorePictureArgs& args)
				: args(args),
				  slopes(noise(20.0, 0x5107E001U)),
				  openings(noise(48.0, 0x5107E002U)) {}

			Look at(const world::globe::ChunkGround& ground, const glm::dvec2& from, const glm::dvec2& to) {
				const glm::dvec2 middle = 0.5 * (from + to);
				const glm::dvec2 along = to - from;
				const double	 length = std::max(std::sqrt(glm::dot(along, along)), 1e-9);
				// Away from the water.
				const glm::dvec2 inland = glm::dvec2{-along.y, along.x} / length;
				const glm::dvec3 direction = towards(middle);
				const auto		 biomes = args.planet.at(direction);
				const bool		 sea = biomes.of(worldgen::Biome::Ocean) > 0.25F;
				const float		 open = openings.firstAt(middle);
				Look			 look;
				look.slope = std::clamp((sea ? 0.40F : 0.45F) + 0.35F * (slopes.firstAt(middle) - 0.5F) * 2.0F, 0.06F, 0.94F);
				look.open = sea ? open : 0.0F;
				// Only sand shows any of its own at the water's edge, and none where mud begins, as a strip laid over a bank of
				// mud would be a line along it.
				const float sandy = sandiness(ground, middle + inland * 0.8);
				const float sand = std::clamp(0.8F + 0.3F * (2.0F * open - 1.0F), 0.0F, 1.0F);
				look.sand = sandy * sand;
				look.mud = sandy * (1.0F - sand);
				return look;
			}

		  private:
			LatticeNoise noise(double waveMeters, std::uint32_t seed) const {
				return LatticeNoise({
					.radiusMeters = args.chunks.mesh().rows().radiusMeters(),
					.waveMeters = waveMeters,
					.seed = seed,
					.frame = args.frame,
					.reachMeters = 0.75 * args.mask.metersPerSquare * std::max(args.mask.count.x, args.mask.count.y) + 32.0,
				});
			}

			glm::dvec3 towards(const glm::dvec2& flat) const {
				const double radius = args.chunks.mesh().rows().radiusMeters();
				return glm::normalize(args.frame.up() * radius + args.frame.east() * flat.x + args.frame.south() * flat.y);
			}

			// 1 on sand with no mud near, 0 off it or beside mud, and smooth between.
			float sandiness(const world::globe::ChunkGround& ground, const glm::dvec2& flat) const {
				constexpr float					 kMudNear = 1.0F;
				constexpr float					 kMudFar = 1.4F;
				const world::globe::MeshTriangle triangle = world::globe::meshTriangleAt(args.chunks.mesh(), towards(flat));
				float							 sandMeters = 0.0F;
				float							 mudMeters = 0.0F;
				float							 total = 0.0F;
				for (std::size_t i = 0; i < triangle.points.size(); ++i) {
					if (ground.points.has(triangle.points[i])) {
						const std::uint8_t* amounts =
							&ground.amounts[ground.points.number(triangle.points[i]) * world::globe::kGroundSurfaces.size()];
						const auto weight = static_cast<float>(triangle.weights[i]);
						sandMeters += weight * world::globe::metersOf(amounts[kSand]);
						mudMeters += weight * world::globe::metersOf(amounts[kMud]);
						total += weight;
					}
				}
				return sandMeters > 0.0F ? 1.0F - world::globe::fade(-mudMeters / total, kMudNear, kMudFar) : 0.0F;
			}

			const ShorePictureArgs& args;
			LatticeNoise			slopes;
			LatticeNoise			openings;
		};

		std::vector<Shore> gatherShores(const ShorePictureArgs& args) {
			Looks			   looks(args);
			std::vector<Shore> out;
			const glm::dvec2   low = args.mask.origin - kTileReach;
			const glm::dvec2   high = args.mask.origin + glm::dvec2(args.mask.count) * args.mask.metersPerSquare + kTileReach;
			const auto		   add = [&](const world::globe::ChunkGround& ground) {
				for (const geometry::globe::ShoreLink& link : ground.water.shores) {
					const glm::dvec2 from = args.frame.toMeters(link.from);
					const glm::dvec2 to = args.frame.toMeters(link.to);
					if (glm::all(glm::greaterThan(from, low)) && glm::all(glm::lessThan(from, high))) {
						const glm::dvec2 along = to - from;
						const double	 squared = glm::dot(along, along);
						out.push_back(
							{.from = from,
							 .along = along,
							 .squaredLength = squared,
							 .middle = 0.5 * (from + to),
							 .length = std::sqrt(squared),
							 .look = looks.at(ground, from, to)}
						);
					}
				}
			};
			add(args.ground);
			for (const world::globe::ChunkGround* neighbour : args.neighbours) {
				add(*neighbour);
			}
			return out;
		}

		std::vector<Reach> gatherReaches(const ShorePictureArgs& args) {
			std::vector<Reach> out;
			const glm::dvec2   low = args.mask.origin - 60.0;
			const glm::dvec2   high = args.mask.origin + glm::dvec2(args.mask.count) * args.mask.metersPerSquare + 60.0;
			for (std::size_t number = 0; number < args.rivers.size(); ++number) {
				const RiverCourse& river = args.rivers[number];
				if (river.points.size() < 3) {
					continue;
				}
				double meanHalfWidth = 0.0;
				for (const RiverCourse::Point& point : river.points) {
					meanHalfWidth += point.halfWidthMeters / static_cast<double>(river.points.size());
				}
				const auto bendAt = [&](std::size_t i) {
					const std::size_t			 middle = std::clamp<std::size_t>(i, 1, river.points.size() - 2);
					const geometry::globe::Frame flat(args.chunks.mesh().planet(), river.points[middle].place);
					const glm::dvec2			 before = -flat.toMeters(river.points[middle - 1].place);
					const glm::dvec2			 after = flat.toMeters(river.points[middle + 1].place);
					const double				 turn = std::atan2(cross(before, after), glm::dot(before, after));
					return turn / (0.5 * (glm::length(before) + glm::length(after))) * river.points[middle].halfWidthMeters;
				};
				const auto isNear = [&](const glm::dvec2& at) {
					return glm::all(glm::greaterThan(at, low)) && glm::all(glm::lessThan(at, high));
				};
				double	   arc = 0.0;
				glm::dvec2 from = args.frame.toMeters(river.points.front().place);
				for (std::size_t i = 0; i + 1 < river.points.size(); ++i) {
					const glm::dvec2 to = args.frame.toMeters(river.points[i + 1].place);
					const double	 length = geometry::globe::groundDistanceMeters(
						args.chunks.mesh().planet(), river.points[i].place, river.points[i + 1].place
					);
					// By its ends, as its points are a few metres apart. Over the horizon they are infinitely far.
					if (isNear(from) || isNear(to)) {
						out.push_back(
							{.from = from,
							 .to = to,
							 .arc = {arc, arc + length},
							 .halfWidth = {river.points[i].halfWidthMeters, river.points[i + 1].halfWidthMeters},
							 .widestHalf = std::max(river.points[i].halfWidthMeters, river.points[i + 1].halfWidthMeters),
							 .bend = {bendAt(i), bendAt(i + 1)},
							 .meanHalfWidth = meanHalfWidth,
							 .river = number}
						);
					}
					arc += length;
					from = to;
				}
			}
			return out;
		}

		// Whether each square's middle is in the chunk's water, by the outline that closes round it. A square that only
		// reaches into the chunk goes by one beside it.
		std::vector<bool> insideOutline(const ShorePictureArgs& args) {
			const FlatSquares&				 mask = args.mask;
			std::vector<std::vector<double>> crossings(static_cast<std::size_t>(mask.count.y));
			const auto						 add = [&](const geometry::globe::ShoreLink& link) {
				  glm::dvec2 from = (args.frame.toMeters(link.from) - mask.origin) / mask.metersPerSquare - 0.5;
				  glm::dvec2 to = (args.frame.toMeters(link.to) - mask.origin) / mask.metersPerSquare - 0.5;
				  if (from.y > to.y) {
					  std::swap(from, to);
				  }
				  for (int row = std::max(0, static_cast<int>(std::ceil(from.y))); row < std::min<double>(mask.count.y, to.y); ++row) {
					  crossings[static_cast<std::size_t>(row)].push_back(std::lerp(from.x, to.x, (row - from.y) / (to.y - from.y)));
				  }
			};
			std::ranges::for_each(args.ground.water.shores, add);
			std::ranges::for_each(args.ground.water.coveredBorder, add);

			std::vector<bool> inside(mask.size(), false);
			for (int row = 0; row < mask.count.y; ++row) {
				std::vector<double>& along = crossings[static_cast<std::size_t>(row)];
				std::ranges::sort(along);
				for (std::size_t i = 0; i + 1 < along.size(); i += 2) {
					const int last = std::min(mask.count.x - 1, static_cast<int>(std::floor(along[i + 1])));
					for (int column = std::max(0, static_cast<int>(std::ceil(along[i]))); column <= last; ++column) {
						inside[mask.at(column, row)] = true;
					}
				}
			}
			for (int row = 0; row < mask.count.y; ++row) {
				for (int column = 0; column < mask.count.x; ++column) {
					if (!args.covered[mask.at(column, row)]) {
						if (const std::optional<std::size_t> beside = coveredBeside(mask, args.covered, column, row)) {
							inside[mask.at(column, row)] = inside[*beside];
						}
					}
				}
			}
			return inside;
		}

		FlatSquares tilesOver(const FlatSquares& mask) {
			const glm::dvec2 size = glm::dvec2(mask.count) * mask.metersPerSquare / kTile;
			return {.origin = mask.origin, .metersPerSquare = kTile, .count = glm::i32vec2(glm::ceil(size))};
		}

	} // namespace

	std::optional<std::size_t> coveredBeside(const FlatSquares& squares, const std::vector<bool>& covered, int column, int row) {
		constexpr std::array<glm::i32vec2, 8> kBeside = {{{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {-1, 1}, {1, -1}, {-1, -1}}};
		for (const glm::i32vec2& step : kBeside) {
			const glm::i32vec2 at{column + step.x, row + step.y};
			if (at.x >= 0 && at.y >= 0 && at.x < squares.count.x && at.y < squares.count.y && covered[squares.at(at.x, at.y)]) {
				return squares.at(at.x, at.y);
			}
		}
		return std::nullopt;
	}

	std::size_t ShorePicture::bytes() const {
		return tileAt.size() * sizeof(std::uint16_t) + distances.bytes() + looks.bytes() + channels.bytes();
	}

	ShorePicture makeShorePicture(const ShorePictureArgs& args) {
		ShorePicture out;
		out.water.assign(args.mask.size(), ShorePicture::Water::None);

		const std::vector<Shore> shores = gatherShores(args);
		if (shores.empty() && args.ground.water.coveredBorder.empty()) {
			return out;
		}
		const std::vector<Reach> reaches = gatherReaches(args);
		const std::vector<bool>	 inside = insideOutline(args);

		out.tiles = tilesOver(args.mask);
		out.tileAt.assign(out.tiles.size(), ShorePicture::kNoTile);
		Nearby nearShores(out.tiles);
		for (std::size_t i = 0; i < shores.size(); ++i) {
			nearShores.add(static_cast<std::uint32_t>(i), shores[i].from, shores[i].from + shores[i].along, ShorePicture::kWaterMeters + 1.0);
		}
		Nearby nearReaches(out.tiles);
		for (std::size_t i = 0; i < reaches.size(); ++i) {
			const double reach = std::max(reaches[i].halfWidth.x, reaches[i].halfWidth.y) * ShorePicture::kFarFromChannel + 1.0;
			nearReaches.add(static_cast<std::uint32_t>(i), reaches[i].from, reaches[i].to, reach);
		}

		// In the order they are come upon, until all are known.
		constexpr std::size_t kDistances = ShorePicture::kDistanceSide * ShorePicture::kDistanceSide;
		constexpr std::size_t kLooks = ShorePicture::kLookSide * ShorePicture::kLookSide;
		constexpr std::size_t kChannels = ShorePicture::kChannelSide * ShorePicture::kChannelSide;
		struct Tile {
			std::size_t square = 0;
			std::size_t shore = 0;	 // its place among those with a shore
			std::size_t channel = 0; // and among those with a river
			bool		hasShore = false;
			bool		hasChannel = false;
		};
		std::vector<Tile>		  made;
		std::vector<std::int16_t> distances;
		std::vector<glm::u8vec4>  looks;
		std::vector<glm::i16vec4> channels;

		const int						  squaresPerTile = static_cast<int>(std::lround(kTile / args.mask.metersPerSquare));
		constexpr int					  kSide = ShorePicture::kDistanceSide;
		DistanceSquare::Meters			  meters{};
		for (int tileRow = 0; tileRow < out.tiles.count.y; ++tileRow) {
			for (int tileColumn = 0; tileColumn < out.tiles.count.x; ++tileColumn) {
				const std::size_t tile = out.tiles.at(tileColumn, tileRow);
				const auto&		  near = nearShores.of(tile);
				const auto&		  river = nearReaches.of(tile);
				const glm::dvec2  corner = out.tiles.origin + glm::dvec2{tileColumn, tileRow} * kTile;

				// The squares of the mask in this tile, dry or open until something near says otherwise.
				const auto eachSquare = [&](const auto& visit) {
					for (int row = 0; row < squaresPerTile; ++row) {
						for (int column = 0; column < squaresPerTile; ++column) {
							const int maskColumn = tileColumn * squaresPerTile + column;
							const int maskRow = tileRow * squaresPerTile + row;
							if (maskColumn < args.mask.count.x && maskRow < args.mask.count.y) {
								visit(args.mask.at(maskColumn, maskRow), column, row);
							}
						}
					}
				};
				eachSquare([&](std::size_t square, int, int) {
					out.water[square] = inside[square] ? ShorePicture::Water::Open : ShorePicture::Water::None;
				});
				if (near.empty() && river.empty()) {
					continue;
				}

				const auto at = [&](int column, int row, double step) {
					return corner + glm::dvec2{column - 0.5, row - 0.5} * step;
				};
				constexpr double kStep = 1.0 / ShorePicture::kDistancesPerMeter;
				DistanceSquare square(shores, at(0, 0, kStep), kStep);
				if (near.empty()) {
					// In a wide river's middle no shore is near.
					for (int row = 0; row < kSide; ++row) {
						for (int column = 0; column < kSide; ++column) {
							const int maskColumn =
								tileColumn * squaresPerTile +
								std::clamp(static_cast<int>((column - 1) * kStep / args.mask.metersPerSquare), 0, squaresPerTile - 1);
							const int maskRow =
								tileRow * squaresPerTile +
								std::clamp(static_cast<int>((row - 1) * kStep / args.mask.metersPerSquare), 0, squaresPerTile - 1);
							const bool isWater = maskColumn < args.mask.count.x && maskRow < args.mask.count.y &&
												 inside[args.mask.at(maskColumn, maskRow)];
							meters[static_cast<std::size_t>(row * kSide + column)] =
								isWater ? -ShorePicture::kDistanceRange : ShorePicture::kDistanceRange;
						}
					}
				} else if (const double fromMiddle = square.fromMiddle(near); fromMiddle - square.reach() > ShorePicture::kLandMeters) {
					eachSquare([&](std::size_t number, int, int) { out.water[number] = ShorePicture::Water::None; });
					continue;
				} else if (fromMiddle + square.reach() < -ShorePicture::kWaterMeters) {
					meters.fill(-ShorePicture::kDistanceRange); // of which only the side is asked
				} else {
					square.measure(near, meters);
				}

				Tile		 here{.square = tile, .shore = distances.size() / kDistances, .channel = channels.size() / kChannels};
				const double lowestOfAll = *std::ranges::min_element(meters);
				// Where the land is it shows nothing.
				constexpr double kWobbleMeters = 0.5;
				if (!river.empty() && lowestOfAll < kWobbleMeters) {
					// Whole laps come off alike over a tile, so the filter never crosses one.
					const double laps =
						std::round(channelAt(reaches, river, corner + 0.5 * kTile).arc / ShorePicture::kArcLap) * ShorePicture::kArcLap;
					const ChannelSquare inChannel(reaches, river, corner);
					for (int row = 0; row < ShorePicture::kChannelSide; ++row) {
						for (int column = 0; column < ShorePicture::kChannelSide; ++column) {
							const InChannel channel = inChannel.at(column, row);
							here.hasChannel = here.hasChannel || std::abs(channel.fromMiddle) < ShorePicture::kFarFromChannel;
							channels.emplace_back(
								signedShare((channel.arc - laps) / ShorePicture::kArcRange),
								signedShare(channel.fromMiddle / ShorePicture::kFarFromChannel),
								signedShare(channel.width / 2.0),
								signedShare(channel.bend)
							);
						}
					}
				}

				double waterMeters = 0.0;
				for (const std::uint32_t number : near) {
					waterMeters = std::max(waterMeters, waterMetersBy(shores[number].look.slope));
				}
				const int stepsPerSquare = (kSide - 2) / squaresPerTile;
				eachSquare([&](std::size_t square, int column, int row) {
					double lowest = std::numeric_limits<double>::max();
					double highest = std::numeric_limits<double>::lowest();
					for (int j = 0; j <= stepsPerSquare + 1; ++j) {
						for (int i = 0; i <= stepsPerSquare + 1; ++i) {
							const double spot =
								meters[static_cast<std::size_t>((row * stepsPerSquare + j) * kSide + column * stepsPerSquare + i)];
							lowest = std::min(lowest, spot);
							highest = std::max(highest, spot);
						}
					}
					const bool shore = lowest < ShorePicture::kLandMeters && highest > -waterMeters;
					here.hasShore = here.hasShore || shore;
					if (shore || (lowest < 0.0 && here.hasChannel)) {
						out.water[square] = ShorePicture::Water::Near;
					} else {
						out.water[square] = lowest < 0.0 ? ShorePicture::Water::Open : ShorePicture::Water::None;
					}
				});
				channels.resize((here.channel + (here.hasChannel ? 1 : 0)) * kChannels);
				if (here.hasShore || here.hasChannel) {
					made.push_back(here);
				}
				if (!here.hasShore) {
					continue;
				}
				for (const double spot : meters) {
					distances.push_back(signedShare(spot / ShorePicture::kDistanceRange));
				}
				for (int row = 0; row < ShorePicture::kLookSide; ++row) {
					for (int column = 0; column < ShorePicture::kLookSide; ++column) {
						// Smooth between lines, so a look doesn't jump where the nearest one changes.
						const glm::dvec2 spot = at(column, row, ShorePicture::kLookMeters);
						glm::vec4		 sum(0.0F);
						float			 total = 0.0F;
						for (const std::uint32_t number : near) {
							const Shore&	 shore = shores[number];
							const glm::dvec2 gap = spot - shore.middle;
							const double	 away = glm::dot(gap, gap) + 1.0;
							const auto		 weight = static_cast<float>(shore.length / (away * away));
							sum += weight * glm::vec4{shore.look.slope, shore.look.open, shore.look.sand, shore.look.mud};
							total += weight;
						}
						sum = total > 0.0F ? sum / total : glm::vec4{0.5F, 0.0F, 0.0F, 0.0F};
						looks.emplace_back(unitByte(sum.x), unitByte(sum.y), unitByte(sum.z), unitByte(sum.w));
					}
				}
			}
		}

		std::ranges::stable_sort(made, {}, [](const Tile& tile) { return tile.hasChannel ? (tile.hasShore ? 1 : 0) : 2; });
		out.tileCount = static_cast<int>(made.size());
		out.channelCount = static_cast<int>(std::ranges::count_if(made, &Tile::hasChannel));
		out.firstShore = out.tileCount - static_cast<int>(std::ranges::count_if(made, &Tile::hasShore));
		if (made.empty()) {
			out.tileAt = {};
			return out;
		}
		out.distances = {ShorePicture::kDistanceSide, out.tileCount - out.firstShore};
		out.looks = {ShorePicture::kLookSide, out.tileCount - out.firstShore};
		out.channels = {ShorePicture::kChannelSide, out.channelCount};
		for (int number = 0; number < out.tileCount; ++number) {
			const Tile& tile = made[static_cast<std::size_t>(number)];
			out.tileAt[tile.square] = static_cast<std::uint16_t>(number);
			if (tile.hasShore) {
				out.distances.put(number - out.firstShore, std::span(distances).subspan(tile.shore * kDistances, kDistances));
				out.looks.put(number - out.firstShore, std::span(looks).subspan(tile.shore * kLooks, kLooks));
			}
			if (tile.hasChannel) {
				out.channels.put(number, std::span(channels).subspan(tile.channel * kChannels, kChannels));
			}
		}
		return out;
	}

} // namespace worldview::globe
