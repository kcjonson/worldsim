#include "PlanetWater.h"
#include "WaterNoise.h"

#include "worldgen/data/WorldData.h"

#include <math/DeterministicMath.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>
#include <span>
#include <unordered_set>
#include <utility>

// A river runs from the middle of each river tile to the middle of the one its water goes to, along the shortest line on
// the ground, and winds to either side of it. Where one runs on through a tile its two courses share the cut there, and
// bend toward each other so that it has no corner. Others end on its middle line. At a pole they meet to one side of the
// middle instead.
//
// No patch folds: each is a row of four-cornered pieces between cuts across the channel, and a bank on the inside of a bend
// stays short of where the cuts would meet.

namespace worldgen::globe {

	using geometry::globe::GroundPatch;
	using geometry::globe::Place;
	namespace det_math = foundation::det_math;

	namespace {

		// ---- How wide a river is

		constexpr float	 kWidthForFlow = 1.1F;
		constexpr float	 kNarrowest = 0.6F;
		constexpr float	 kWidest = 110.0F;
		constexpr double kTrickle = static_cast<double>(kNarrowest) / 2.0;

		// Riffles, and now and then a pool.
		constexpr double kRiffle = 0.28;
		constexpr double kRiffleWavelength = 220.0;
		constexpr double kPool = 0.60;
		constexpr double kPoolWavelength = 560.0;

		// A river widens as it nears the sea or a lake, by how much of the ground there is water's.
		constexpr double kMouth = 1.6;
		constexpr double kMouthFrom = 0.15;
		constexpr double kMouthTo = 0.45;

		// ---- How it winds

		constexpr double kWindForWidth = 9.0;
		constexpr double kShortestWind = 380.0;
		constexpr double kLongestWind = 2600.0;
		constexpr double kWindReach = 0.30;	  // to one side, of the wavelength
		constexpr double kCourseReach = 0.22; // and of the course
		constexpr double kFarthestReach = 1000.0;
		constexpr double kSharpestTurn = 2.0;	// where a course bends toward the next, metres aside for each along
		constexpr double kShortestTaper = 80.0; // from a joint, before a course winds as it likes
		constexpr double kLongestTaper = 250.0;
		constexpr double kFarthestBend = kSharpestTurn * kLongestTaper * 4.0 / 27.0; // bendAside's most

		// ---- Its banks, as shares of the half width

		constexpr double kOuterBank = 0.25;
		constexpr double kOuterForBend = 2.0;
		constexpr double kInnerForOuter = 0.4;
		constexpr double kFineWander = 0.15;
		constexpr double kFineWavelength = 4.0;
		constexpr double kWideWander = 0.35;
		constexpr double kWideWavelength = 14.0;
		constexpr double kCalmTurn = 1.2; // radians in a fine wave at which the wander is least
		constexpr double kCalmest = 0.25;
		constexpr double kInsideBend = 0.9; // of the way to where the cuts meet
		constexpr double kFarthestBank = kMouth * (1.0 + kRiffle + kPool) * (1.0 + kOuterBank + kFineWander + kWideWander);

		// ---- Streams off its banks

		constexpr double kFedWidth = 3.0; // rivers narrower than this have none but at their source
		constexpr double kStreamSpacing = 440.0;
		constexpr double kStreamChance = 0.55;
		constexpr double kShortestStream = 30.0;
		constexpr double kLongestStream = 1300.0;
		constexpr double kLeastTilt = 18.0; // degrees downstream from square to the river
		constexpr double kMostTilt = 42.0;
		constexpr double kWidestStream = 3.0; // half its width at the mouth
		constexpr double kStreamWind = 60.0;
		constexpr double kStreamReach = 14.0;
		constexpr double kSourceFan = 55.0; // degrees either side of upstream
		constexpr double kSourceHalf = 1.2;
		constexpr double kStreamStretch = kLongestStream + kStreamReach + kWidestStream * kFarthestBank;

		// ---- Past a pole

		constexpr double kPoleSpare = 5.0;		  // for how a course bends toward the next
		constexpr double kPoleAside = 2.0;		  // where rivers meet, for each metre they have to stay away
		constexpr double kStraightForAside = 1.5; // by when a river is far enough from the pole to wind

		constexpr double kStepMeters = 1.0;
		constexpr int	 kPatchSteps = 16;
		constexpr double kCourseForTile = 1.5; // the longest way to the next tile, over the square root of a tile's ground

		constexpr double radians(double degrees) {
			return degrees * std::numbers::pi / 180.0;
		}

		double smooth(double share) {
			const double held = std::clamp(share, 0.0, 1.0);
			return held * held * (3.0 - 2.0 * held);
		}

		double widthSwell(double along, double rifflePhase, double poolPhase) {
			constexpr double kTurn = 2.0 * std::numbers::pi;
			const double	 crest = std::max(0.0, det_math::sin(kTurn * along / kPoolWavelength + poolPhase));
			return 1.0 + kRiffle * det_math::sin(kTurn * along / kRiffleWavelength + rifflePhase) + kPool * crest * crest * crest;
		}

		double windAlong(double at, std::uint64_t key) {
			return (waveAlong(at, key) + 0.4 * waveAlong(at * 2.6 + 17.0, foundation::hashCombine(key, 0xA1U))) / 1.4;
		}

		// ---- The planet's own rivers

		class Drainage {
		  public:
			explicit Drainage(const PlanetBiomes& biomes)
				: biomes(biomes),
				  world(biomes.world()) {}

			bool isSea(TileId tile) const {
				return (world.data.flags[tile] & kFlagOcean) != 0 || world.data.elevation[tile] < world.seaLevelMeters;
			}
			bool isRiver(TileId tile) const { return (world.data.flags[tile] & kFlagRiver) != 0 && !isSea(tile); }

			// Sea, lakes, and the wetlands, which the ground draws as water too.
			static bool isWater(Biome biome) { return worldgen::isWater(biome) || isWetland(biome); }
			bool		isWater(TileId tile) const { return isWater(biomes.biomeOf(tile)); }
			static bool isWetland(Biome biome) { return biome == Biome::TemperateWetland || biome == Biome::TropicalWetland; }
			bool		hasWetland(const glm::dvec3& direction) const {
				   return std::ranges::any_of(biomes.at(direction).all(), [](const BiomeShare& entry) { return isWetland(entry.biome); });
			}

			// How much of the ground at a spot is water's.
			double waterShareAt(const glm::dvec3& direction) const {
				double			  land = 0.0;
				const BiomeShares shares = biomes.at(direction);
				for (const BiomeShare& entry : shares.all()) {
					land += isWater(entry.biome) ? 0.0 : static_cast<double>(entry.share);
				}
				return 1.0 - land;
			}

			TileId downstreamOf(TileId tile) const {
				std::array<TileId, 6> around{};
				const std::uint32_t	  count = world.grid->neighbors(tile, around);
				const std::uint8_t	  way = world.data.downhill[tile];
				return way < count ? around[way] : kInvalidTile;
			}

			// The river that runs on through a tile, of those that come to it: the largest.
			TileId upstreamOf(TileId tile) const {
				std::array<TileId, 6> around{};
				const std::uint32_t	  count = world.grid->neighbors(tile, around);
				TileId				  best = kInvalidTile;
				for (std::uint32_t i = 0; i < count; ++i) {
					const TileId other = around[i];
					if (!isRiver(other) || downstreamOf(other) != tile) {
						continue;
					}
					const float flow = world.data.flowAccum[other];
					const bool	isFirst = best == kInvalidTile;
					if (isFirst || flow > world.data.flowAccum[best] || (flow == world.data.flowAccum[best] && other < best)) {
						best = other;
					}
				}
				return best;
			}

			glm::dvec3 middleOf(TileId tile) const {
				const Vec3d middle = world.grid->tileCenter(tile);
				return {middle.x, middle.y, middle.z};
			}

			// Where the rivers of a tile meet: its middle, but for a pole, which they go past.
			glm::dvec3 meetingOf(TileId tile) const {
				const glm::dvec3  middle = middleOf(tile);
				const SphereGrid& grid = *world.grid;
				if (tile != grid.northPole() && tile != grid.southPole()) {
					return middle;
				}
				// Away from a neighbour that shares no river with it. The ways to all the others then go well past the pole.
				// Where every one has a river, toward the one it goes to: they still do, by less.
				std::array<TileId, 6> around{};
				const std::uint32_t	  count = grid.neighbors(tile, around);
				const TileId		  next = downstreamOf(tile);
				glm::dvec3			  aside = middleOf(next == kInvalidTile ? around[0] : next) - middle;
				for (std::uint32_t i = 0; i < count; ++i) {
					if (around[i] != next && !(isRiver(around[i]) && downstreamOf(around[i]) == tile)) {
						aside = middle - middleOf(around[i]);
						break;
					}
				}
				aside = glm::normalize(aside - middle * glm::dot(aside, middle));
				return glm::normalize(middle + aside * (poleAsideMeters(tile) / world.derived.planetRadiusMeters));
			}

			// How far from the pole the rivers of its tile meet. None for other tiles.
			double poleAsideMeters(TileId tile) const {
				if (tile != world.grid->northPole() && tile != world.grid->southPole()) {
					return 0.0;
				}
				const double half = 0.5 * PlanetWater::widthMeters(world.data.flowAccum[tile]);
				return kPoleAside * (half * (1.0 + kFineWander + kWideWander) + kDryRoundPoleMeters + kPoleSpare);
			}

			double heightOf(TileId tile) const {
				return std::max(
					static_cast<double>(world.data.elevation[tile]) + static_cast<double>(world.data.waterDepth[tile]),
					static_cast<double>(world.seaLevelMeters)
				);
			}

		  private:
			const PlanetBiomes&	  biomes;
			const GeneratedWorld& world;
		};

		// ---- Courses

		// A cut across a channel, by the corners on its banks.
		struct Cut {
			Place left;
			Place right;
		};

		Cut cutAt(const geometry::globe::Planet& planet, const glm::dvec3& middle, const glm::dvec3& leftward, double left, double right) {
			const double radius = static_cast<double>(planet.radiusMillimeters()) / 1000.0;
			return {
				.left = placeToward(planet, middle + leftward * (left / radius)),
				.right = placeToward(planet, middle - leftward * (right / radius)),
			};
		}

		// Where a river runs on from one course to the next, at a tile's middle.
		struct Joint {
			glm::dvec3 through{0.0}; // unit, along the ground
			double	   bendMeters = 0.0;
			double	   leftMeters = 0.0;
			double	   rightMeters = 0.0;
		};

		struct Course {
			RiverKind	  kind = RiverKind::River;
			glm::dvec3	  from{0.0};
			glm::dvec3	  to{0.0};
			glm::dvec3	  ahead{0.0};	 // unit, along the ground at `from`
			glm::dvec3	  leftward{0.0}; // unit, and the same all along
			double		  length = 0.0;
			int			  steps = 1;
			double		  widest = 0.0; // half its width, before the banks
			double		  aside = 0.0;	// how far from the straight line it goes at most
			std::uint64_t key = 0;
			std::uint64_t startKey = 0; // for the banks' waves at the ends, which the next course goes on from
			std::uint64_t endKey = 0;
			double		  rifflePhase = 0.0;
			double		  poolPhase = 0.0;
			float		  startSlope = 0.0F; // of its water
			float		  endSlope = 0.0F;

			// A river's.
			float				 startFlow = 0.0F;
			float				 endFlow = 0.0F;
			double				 wind = 1.0;
			double				 windReach = 0.0;
			double				 taper = 1.0;		  // it neither winds nor swells at its ends
			double				 startStraight = 0.0; // nor for this far before that, beside a pole
			double				 endStraight = 0.0;
			std::optional<Joint> start;
			std::optional<Joint> end;
			double				 startTurn = 0.0; // metres to the left for each along
			double				 endTurn = 0.0;
			bool				 isRoundAtStart = false;
			bool				 isRoundAtEnd = false;
			bool				 meetsWater = false;
			bool				 endsInWater = false;

			// A stream's.
			double mouthHalf = 0.0;
		};

		struct Spot {
			glm::dvec3 middle{0.0};
			double	   half = 0.0;	// of the width
			double	   whole = 1.0; // how far it is from a joint, from 0 to 1
		};

		double alongOf(const Course& course, int step) {
			// Rounded, the last could be past the end.
			return std::min(course.length, course.length * static_cast<double>(step) / static_cast<double>(course.steps));
		}

		double wander(double along, const Course& course, std::uint64_t salt, double wavelength) {
			double sum = 0.0;
			for (int octave = 0; octave < 2; ++octave) {
				const std::uint64_t name = salt + static_cast<std::uint64_t>(octave);
				const auto			waves = std::max<std::int64_t>(1, std::llround(course.length * (1 << octave) / wavelength));
				sum += waveAlong(
						   along / course.length * static_cast<double>(waves),
						   [&](std::int64_t corner) {
							   const std::uint64_t key = corner == 0 ? course.startKey : (corner == waves ? course.endKey : course.key);
							   const std::uint64_t number = corner == 0 || corner == waves ? 0 : static_cast<std::uint64_t>(corner);
							   return 2.0 * rollOf(foundation::hashCombine(key, name), number) - 1.0;
						   }
					   ) /
					   (1 << octave);
			}
			return sum / 1.5;
		}

		constexpr std::uint64_t kLeftSalt = 0x200;
		constexpr std::uint64_t kRightSalt = 0x300;
		constexpr std::uint64_t kWideSalt = 0x10;

		// Of the half width.
		double bankWander(double along, const Course& course, std::uint64_t side) {
			return kFineWander * wander(along, course, side, kFineWavelength) +
				   kWideWander * wander(along, course, side + kWideSalt, kWideWavelength);
		}

		double jointWander(std::uint64_t tileKey, std::uint64_t side) {
			const auto one = [&](std::uint64_t name) {
				const auto roll = [&](std::uint64_t octave) {
					return 2.0 * rollOf(foundation::hashCombine(tileKey, name + octave), 0) - 1.0;
				};
				return (roll(0) + roll(1) / 2.0) / 1.5;
			};
			return kFineWander * one(side) + kWideWander * one(side + kWideSalt);
		}

		class Rivers {
		  public:
			Rivers(
				const PlanetBiomes&			   biomes,
				const geometry::globe::Planet& planet,
				const GroundArea&			   area,
				bool						   underWetlands,
				WaterNear&					   out
			)
				: drainage(biomes),
				  world(biomes.world()),
				  planet(planet),
				  radius(biomes.world().derived.planetRadiusMeters),
				  area(area),
				  underWetlands(underWetlands),
				  out(out) {}

			void add() {
				for (const TileId tile : riverTiles()) {
					addFrom(tile);
				}
			}

		  private:
			// The river tiles whose courses, or the streams off them, may come to the area. In the order of their numbers.
			std::vector<TileId> riverTiles() const {
				const SphereGrid& grid = *world.grid;
				const TileId	  first = grid.fromUnitVector({area.middle.x, area.middle.y, area.middle.z});
				const double	  course = kCourseForTile * static_cast<double>(grid.tileWidthMeters(first, radius));
				const double	  reach =
					area.reachMeters + course * (1.0 + kCourseReach) + kStreamStretch + 0.5 * static_cast<double>(kWidest) * kFarthestBank;

				std::vector<TileId>		   found;
				std::unordered_set<TileId> seen{first};
				std::vector<TileId>		   waiting{first};
				while (!waiting.empty()) {
					const TileId tile = waiting.back();
					waiting.pop_back();
					if (glm::length(drainage.middleOf(tile) - area.middle) * radius > reach && tile != first) {
						continue;
					}
					if (drainage.isRiver(tile)) {
						found.push_back(tile);
					}
					std::array<TileId, 6> around{};
					const std::uint32_t	  count = grid.neighbors(tile, around);
					for (std::uint32_t i = 0; i < count; ++i) {
						if (seen.insert(around[i]).second) {
							waiting.push_back(around[i]);
						}
					}
				}
				std::ranges::sort(found);
				return found;
			}

			std::uint64_t keyOf(TileId tile) const { return foundation::hashCombine(world.params.seed, tile); }

			// The straight line from one spot to another.
			void layBetween(Course& course, const glm::dvec3& from, const glm::dvec3& to) const {
				const glm::dvec3 normal = glm::cross(from, to);
				const double	 sine = glm::length(normal);
				course.from = from;
				course.to = to;
				course.leftward = normal / sine;
				course.ahead = glm::cross(course.leftward, from);
				course.length = radius * det_math::atan2(sine, glm::dot(from, to));
				course.steps = std::max(1, static_cast<int>(std::llround(course.length / kStepMeters)));
			}

			// How far a course's ends are kept straight.
			static double taperFor(double width) {
				return std::clamp(0.15 * std::clamp(kWindForWidth * width, kShortestWind, kLongestWind), kShortestTaper, kLongestTaper);
			}

			Joint jointAt(TileId upstream, TileId tile, TileId downstream) const {
				const glm::dvec3 middle = drainage.meetingOf(tile);
				Course			 in;
				Course			 onward;
				layBetween(in, drainage.meetingOf(upstream), middle);
				layBetween(onward, middle, drainage.meetingOf(downstream));
				const glm::dvec3 arriving = glm::cross(in.leftward, middle);

				Joint		 joint{.through = glm::normalize(arriving + onward.ahead)};
				const double width = PlanetWater::widthMeters(world.data.flowAccum[tile]);
				joint.bendMeters = std::min(taperFor(width), 0.5 * std::min(in.length, onward.length));
				const std::uint64_t key = keyOf(tile);
				joint.leftMeters = 0.5 * width * (1.0 + jointWander(key, kLeftSalt));
				joint.rightMeters = 0.5 * width * (1.0 + jointWander(key, kRightSalt));
				return joint;
			}

			// Metres to the left for each along, where a course has the direction of a joint.
			static double turnToward(const Course& course, const Joint& joint, const glm::dvec3& middle) {
				const double ahead = glm::dot(joint.through, glm::cross(course.leftward, middle));
				const double left = glm::dot(joint.through, course.leftward);
				return std::clamp(left / std::max(ahead, 0.1), -kSharpestTurn, kSharpestTurn);
			}

			// How far aside a course is while it still has some of the joint's direction.
			static double bendAside(double turn, double fromJoint, double bendMeters) {
				const double left = 1.0 - fromJoint / bendMeters;
				return left <= 0.0 ? 0.0 : turn * fromJoint * left * left;
			}

			void addFrom(TileId tile) {
				const TileId next = drainage.downstreamOf(tile);
				if (next == kInvalidTile) {
					return;
				}
				Course course;
				layBetween(course, drainage.meetingOf(tile), drainage.meetingOf(next));
				if (course.length < 2.0 * kStepMeters) {
					return;
				}
				course.startFlow = world.data.flowAccum[tile];
				course.endFlow = drainage.isSea(next) ? course.startFlow : world.data.flowAccum[next];
				const double width = PlanetWater::widthMeters(0.5F * (course.startFlow + course.endFlow));
				course.widest = 0.5 * std::max(PlanetWater::widthMeters(course.startFlow), PlanetWater::widthMeters(course.endFlow));
				course.wind = std::clamp(kWindForWidth * width, kShortestWind, kLongestWind);
				course.windReach = std::min({kWindReach * course.wind, kCourseReach * course.length, kFarthestReach});
				course.taper = taperFor(width);
				course.startStraight = kStraightForAside * drainage.poleAsideMeters(tile);
				course.endStraight = kStraightForAside * drainage.poleAsideMeters(next);
				course.aside = course.windReach + kFarthestBend;

				const bool hasStreams = width >= kFedWidth;
				const bool isNear = mayReach(course, 0.0);
				if (!isNear && !mayReach(course, kStreamStretch)) {
					return;
				}

				const TileId upstream = drainage.upstreamOf(tile);
				if (!isNear && !hasStreams && upstream != kInvalidTile) {
					return;
				}
				course.key = foundation::hashCombine(keyOf(tile), next);
				course.startKey = keyOf(tile);
				course.endKey = keyOf(next);
				course.rifflePhase = 2.0 * std::numbers::pi * rollOf(course.key, 0x43);
				course.poolPhase = 2.0 * std::numbers::pi * rollOf(course.key, 0x44);
				course.meetsWater = drainage.isWater(tile) || drainage.isWater(next);
				course.endsInWater = drainage.isWater(next);

				const TileId onward = drainage.isRiver(next) ? drainage.downstreamOf(next) : kInvalidTile;
				if (upstream != kInvalidTile) {
					course.start = jointAt(upstream, tile, next);
					course.startTurn = turnToward(course, *course.start, course.from);
				}
				if (onward != kInvalidTile && drainage.upstreamOf(next) == tile) {
					course.end = jointAt(tile, next, onward);
					course.endTurn = turnToward(course, *course.end, course.to);
				}
				course.isRoundAtStart = upstream == kInvalidTile;
				course.isRoundAtEnd = onward == kInvalidTile && !course.endsInWater;
				course.startSlope = slopeAt(upstream, tile, next);
				course.endSlope =
					onward == kInvalidTile ? slopeAt(tile, next, kInvalidTile) : slopeAt(drainage.upstreamOf(next), next, onward);

				if (isNear) {
					addCourse(course);
				}
				if (course.isRoundAtStart) {
					addSource(course);
				}
				if (hasStreams) {
					addStreams(course);
				}
			}

			float slopeAt(TileId upstream, TileId tile, TileId downstream) const {
				const TileId high = upstream == kInvalidTile ? tile : upstream;
				const TileId low = downstream == kInvalidTile ? tile : downstream;
				double		 length = 0.0;
				for (const auto& [from, to] : {std::pair(high, tile), std::pair(tile, low)}) {
					length += radius * glm::length(drainage.middleOf(from) - drainage.middleOf(to));
				}
				return static_cast<float>(std::max(0.0, (drainage.heightOf(high) - drainage.heightOf(low)) / length));
			}

			// Whether ground within `extra` of a course's water may be in the area.
			bool mayReach(const Course& course, double extra) const {
				const double reach = area.reachMeters + course.aside + course.widest * kFarthestBank + extra + kPatchSteps * kStepMeters;
				const double off = glm::dot(area.middle, course.leftward);
				if (std::abs(off) * radius > reach) {
					return false;
				}
				const double along = alongFromArea(course);
				return along >= -reach && along <= course.length + reach;
			}

			// How far along a course's straight line the area's middle is.
			double alongFromArea(const Course& course) const {
				return radius * det_math::atan2(glm::dot(area.middle, course.ahead), glm::dot(area.middle, course.from));
			}

			// ---- Along one course

			glm::dvec3 lineAt(const Course& course, double along, double left) const {
				const double angle = along / radius;
				return course.from * det_math::cos(angle) + course.ahead * det_math::sin(angle) + course.leftward * (left / radius);
			}

			Spot riverSpot(const Course& course, double along) const {
				const double toEnd = course.length - along;
				Spot		 spot;
				spot.whole = smooth((along - course.startStraight) / course.taper) * smooth((toEnd - course.endStraight) / course.taper);
				double left = spot.whole * course.windReach * windAlong(along / course.wind, course.key);
				if (course.start) {
					left += bendAside(course.startTurn, along, course.start->bendMeters);
				}
				if (course.end) {
					left -= bendAside(course.endTurn, toEnd, course.end->bendMeters);
				}
				spot.middle = lineAt(course, along, left);

				const auto	 share = static_cast<float>(along / course.length);
				const double half = 0.5 * PlanetWater::widthMeters(course.startFlow + (course.endFlow - course.startFlow) * share);
				spot.half = half * (1.0 + spot.whole * (widthSwell(along, course.rifflePhase, course.poolPhase) - 1.0));
				const auto round = [&](double fromEnd) {
					const double in = 1.0 - std::min(1.0, fromEnd / half);
					spot.half *= det_math::sqrt(1.0 - in * in);
				};
				if (course.isRoundAtStart) {
					round(along);
				}
				if (course.isRoundAtEnd) {
					round(toEnd);
				}
				return spot;
			}

			Spot streamSpot(const Course& course, double along) const {
				const double up = course.length - along;
				const double share = up / course.length;
				const double left = kStreamReach * det_math::sin(std::numbers::pi * share) * windAlong(up / kStreamWind, course.key);
				Spot		 spot;
				spot.middle = lineAt(course, along, left);
				spot.half =
					(course.mouthHalf + (kTrickle - course.mouthHalf) * share) * widthSwell(up, course.rifflePhase, course.poolPhase);
				spot.half *= std::min(1.0, along / kTrickle); // it begins at a point
				return spot;
			}

			Spot spotAt(const Course& course, int step) {
				++out.samples;
				const double along = alongOf(course, step);
				return course.kind == RiverKind::River ? riverSpot(course, along) : streamSpot(course, along);
			}

			struct Bank {
				Cut	   cut;
				double half = 0.0;
			};

			// Spots one after another, and at each the way across to the left bank.
			struct Stretch {
				int						first = 0;
				std::vector<Spot>		spots;
				std::vector<glm::dvec3> leftward;

				std::size_t numberOf(int step) const { return static_cast<std::size_t>(step - first); }
				const Spot& at(int step) const { return spots[numberOf(step)]; }
			};

			// How far along one cut the other's line is, to the left. Nothing where they hardly meet.
			std::optional<double> metersToCut(const Stretch& stretch, int step, int other) const {
				const glm::dvec3& up = stretch.at(step).middle;
				const glm::dvec3& here = stretch.leftward[stretch.numberOf(step)];
				const glm::dvec3& there = stretch.leftward[stretch.numberOf(other)];
				const double	  turn = glm::dot(glm::cross(here, there), up);
				if (std::abs(turn) < 1.0e-9) {
					return std::nullopt;
				}
				return glm::dot(glm::cross(stretch.at(other).middle - up, there), up) / turn * radius;
			}

			// `flare` is what a mouth does to the width.
			Bank bankAt(const Course& course, const Stretch& stretch, int step, double flare) const {
				const Spot& at = stretch.at(step);
				if (step == 0 && course.start) {
					return {.cut = jointCut(at.middle, *course.start), .half = at.half};
				}
				if (step == course.steps && course.end) {
					return {.cut = jointCut(at.middle, *course.end), .half = at.half};
				}
				const glm::dvec3& leftward = stretch.leftward[stretch.numberOf(step)];
				const double	  half = at.half * flare;
				double			  bend = 0.0; // of a radian for each metre, to the left
				if (step > 0 && step < course.steps) {
					const glm::dvec3& before = stretch.at(step - 1).middle;
					const glm::dvec3& after = stretch.at(step + 1).middle;
					const double	  apart = 0.5 * glm::length(after - before);
					bend = glm::dot(after - 2.0 * at.middle + before, leftward) / (apart * apart * radius);
				}
				const double along = alongOf(course, step);
				const double steady = 1.0 - smooth((flare - 1.0) / (kMouth - 1.0));
				const double turn = std::abs(bend);
				const double outer = std::min(kOuterBank, kOuterForBend * turn * half) * half * steady * at.whole;
				const double calm = std::max(kCalmest, 1.0 - turn * kFineWavelength / kCalmTurn);
				const double wild = half * (1.0 + at.whole * (calm - 1.0));
				const bool	 toLeft = bend > 0.0;
				double		 left = half + (toLeft ? kInnerForOuter : 1.0) * outer + wild * bankWander(along, course, kLeftSalt);
				double		 right = half + (toLeft ? 1.0 : kInnerForOuter) * outer + wild * bankWander(along, course, kRightSalt);
				// Clear of every cut that either of its patches may have.
				for (int other = std::max(0, step - kPatchSteps); other <= std::min(course.steps, step + kPatchSteps); ++other) {
					if (other == step) {
						continue;
					}
					if (const std::optional<double> meters = metersToCut(stretch, step, other)) {
						double& bank = *meters > 0.0 ? left : right;
						bank = std::min(bank, kInsideBend * std::abs(*meters));
					}
				}
				return {.cut = cutAt(planet, at.middle, leftward, left, right), .half = half};
			}

			// The first and last way across are right only at the course's own ends.
			Stretch stretchOf(const Course& course, int firstStep, int lastStep) {
				Stretch out{.first = firstStep};
				for (int step = firstStep; step <= lastStep; ++step) {
					out.spots.push_back(spotAt(course, step));
				}
				// The course before or after has just these numbers.
				if (firstStep == 0 && course.start) {
					out.spots.front().middle = course.from;
				}
				if (lastStep == course.steps && course.end) {
					out.spots.back().middle = course.to;
				}
				for (int step = firstStep; step <= lastStep; ++step) {
					const glm::dvec3& middle = out.at(step).middle;
					if (step == 0 && course.start) {
						out.leftward.push_back(glm::cross(middle, course.start->through));
					} else if (step == course.steps && course.end) {
						out.leftward.push_back(glm::cross(middle, course.end->through));
					} else {
						const glm::dvec3 across =
							out.at(std::min(lastStep, step + 1)).middle - out.at(std::max(firstStep, step - 1)).middle;
						out.leftward.push_back(glm::normalize(glm::cross(middle, across)));
					}
				}
				return out;
			}

			Cut jointCut(const glm::dvec3& middle, const Joint& joint) const {
				return cutAt(planet, middle, glm::cross(middle, joint.through), joint.leftMeters, joint.rightMeters);
			}

			void addCourse(const Course& course) {
				const int	 patches = (course.steps + kPatchSteps - 1) / kPatchSteps;
				const double patchMeters = course.length * kPatchSteps / course.steps;
				const double middle = alongFromArea(course);
				const double reach = area.reachMeters * 1.001 + course.aside * 0.01 + course.widest * kFarthestBank + patchMeters;
				const int	 first = std::max(0, static_cast<int>(std::floor((middle - reach) / patchMeters)));
				const int	 last = std::min(patches - 1, static_cast<int>(std::floor((middle + reach) / patchMeters)));
				if (first > last) {
					return;
				}

				const Stretch stretch =
					stretchOf(course, std::max(0, (first - 1) * kPatchSteps - 1), std::min(course.steps, (last + 2) * kPatchSteps + 1));
				const auto spot = [&](int step) -> const Spot& {
					return stretch.at(step);
				};

				RiverLine  line{.kind = course.kind};
				const auto endLine = [&] {
					if (!line.points.empty()) {
						line.points.shrink_to_fit();
						out.rivers.push_back(std::move(line));
						line = RiverLine{.kind = course.kind};
					}
				};
				std::vector<Bank> banks;
				for (int patch = first; patch <= last; ++patch) {
					const int	 from = patch * kPatchSteps;
					const int	 to = std::min(course.steps, from + kPatchSteps);
					const Spot&	 center = spot((from + to) / 2);
					const double around = 0.5 * patchMeters + course.widest * kFarthestBank + kStepMeters;
					if (glm::length(center.middle - area.middle) * radius > area.reachMeters + 2.0 * around) {
						endLine();
						continue;
					}
					double startShare = 0.0;
					double endShare = 0.0;
					if (course.meetsWater) {
						startShare = drainage.waterShareAt(glm::normalize(spot(from).middle));
						endShare = drainage.waterShareAt(glm::normalize(spot(to).middle));
						const auto isLeftOut = [&](int step) {
							return !underWetlands || !drainage.hasWetland(glm::normalize(spot(step).middle));
						};
						if (startShare >= 1.0 && endShare >= 1.0 && isLeftOut(from) && isLeftOut(to)) { // under other water
							endLine();
							continue;
						}
					}
					const auto flareAt = [&](double share) {
						return course.endsInWater ? 1.0 + (kMouth - 1.0) * smooth((share - kMouthFrom) / (kMouthTo - kMouthFrom)) : 1.0;
					};
					banks.clear();
					for (int step = from; step <= to; ++step) {
						const double share = static_cast<double>(step - from) / (to - from);
						const double flare = flareAt(startShare) * (1.0 - share) + flareAt(endShare) * share; // exact at both ends
						banks.push_back(bankAt(course, stretch, step, flare));
					}
					if (!isInArea(center.middle, banks)) {
						endLine();
						continue;
					}
					addPatches(banks, [&](std::size_t step) { return spot(from + static_cast<int>(step)).half; });
					for (std::size_t step = line.points.empty() ? 0 : 1; step < banks.size(); ++step) {
						const int	 number = from + static_cast<int>(step);
						const double along = alongOf(course, number);
						line.points.push_back(
							{.place = placeToward(planet, spot(number).middle),
							 .halfWidthMeters = static_cast<float>(banks[step].half),
							 .slope = course.startSlope + (course.endSlope - course.startSlope) * static_cast<float>(along / course.length),
							 .alongMeters = along}
						);
					}
				}
				endLine();
			}

			bool isInArea(const glm::dvec3& middle, std::span<const Bank> banks) const {
				double around = 0.0;
				for (const Bank& bank : banks) {
					for (const Place& place : {bank.cut.left, bank.cut.right}) {
						around = std::max(around, glm::length(unitToward(place) - middle));
					}
				}
				return (glm::length(middle - area.middle) - around) * radius <= area.reachMeters;
			}

			// One stretch, cut again where it goes from deep to waded.
			template <typename HalfAt>
			void addPatches(std::span<const Bank> banks, const HalfAt& halfAt) {
				const auto isWaded = [&](std::size_t step) {
					return halfAt(step) + halfAt(step + 1) < kWadedWidthMeters;
				};
				for (std::size_t from = 0; from + 1 < banks.size();) {
					std::size_t to = from + 1;
					while (to + 1 < banks.size() && isWaded(to) == isWaded(from)) {
						++to;
					}
					GroundPatch patch{.loops = {{}}};
					auto&		loop = patch.loops.front();
					loop.reserve(2 * (to - from + 1));
					const auto add = [&](const Place& place) {
						if (loop.empty() || loop.back() != place) {
							loop.push_back(place);
						}
					};
					for (std::size_t step = from; step <= to; ++step) {
						add(banks[step].cut.right);
					}
					for (std::size_t step = to + 1; step-- > from;) {
						add(banks[step].cut.left);
					}
					if (loop.back() == loop.front()) {
						loop.pop_back();
					}
					(isWaded(from) ? out.waded : out.deep).push_back(std::move(patch));
					from = to;
				}
			}

			// ---- Streams

			struct Mouth {
				glm::dvec3	  at{0.0};
				glm::dvec3	  upward{0.0}; // the way to its spring, along the ground
				double		  parentHalf = 0.0;
				float		  slope = 0.0F;
				std::uint64_t key = 0;
			};

			void addStream(const Mouth& mouth) {
				const double roll = rollOf(mouth.key, 0x4);
				const double length = kShortestStream + (kLongestStream - kShortestStream) * roll * roll;
				if (glm::length(mouth.at - area.middle) * radius >
					area.reachMeters + length + kStreamReach + kWidestStream * kFarthestBank) {
					return;
				}
				const glm::dvec3 at = glm::normalize(mouth.at);
				const glm::dvec3 way = glm::normalize(mouth.upward - at * glm::dot(mouth.upward, at));
				const double	 angle = length / radius;
				const glm::dvec3 spring = at * det_math::cos(angle) + way * det_math::sin(angle);

				Course course{.kind = RiverKind::Stream};
				layBetween(course, spring, at);
				const double longest = (length - kShortestStream) / (kLongestStream - kShortestStream);
				const double wanted = kTrickle + det_math::sqrt(longest) * (kWidestStream - kTrickle);
				course.mouthHalf = std::clamp(std::min(wanted, 0.8 * mouth.parentHalf), kTrickle, kWidestStream);
				course.widest = course.mouthHalf;
				course.aside = kStreamReach;
				course.key = mouth.key;
				course.startKey = mouth.key;
				course.endKey = foundation::hashCombine(mouth.key, 0xE);
				course.rifflePhase = 2.0 * std::numbers::pi * rollOf(mouth.key, 0x9);
				course.poolPhase = 1.7 * course.rifflePhase;
				course.startSlope = mouth.slope;
				course.endSlope = mouth.slope;
				if (mayReach(course, 0.0) && !isByAPole(course)) {
					addCourse(course);
				}
			}

			// Whether a stream might come too near one.
			bool isByAPole(const Course& stream) const {
				const double least = stream.aside + stream.widest * kFarthestBank + kDryRoundPoleMeters;
				for (const TileId tile : {world.grid->northPole(), world.grid->southPole()}) {
					const glm::dvec3 pole = drainage.middleOf(tile);
					const double	 along = std::clamp(glm::dot(pole, stream.ahead) * radius, 0.0, stream.length);
					if (glm::length(lineAt(stream, along, 0.0) - pole) * radius < least) {
						return true;
					}
				}
				return false;
			}

			// Springs that a river gathers from where no other runs into it.
			void addSource(const Course& river) {
				if (glm::length(river.from - area.middle) * radius > area.reachMeters + kStreamStretch + river.widest) {
					return;
				}
				const double full = 0.5 * PlanetWater::widthMeters(river.startFlow); // from its tip to where it is as wide as it gets
				const Spot	 spot = riverSpot(river, std::min(full, 0.5 * river.length));
				const std::uint64_t key = foundation::hashCombine(river.key, 0x6000U);
				for (int side = -1; side <= 1; side += 2) {
					Mouth mouth{.at = spot.middle, .parentHalf = std::max(spot.half, kSourceHalf), .slope = river.startSlope};
					mouth.key = foundation::hashCombine(key, side < 0 ? 1U : 2U);
					const double jitter = 0.2 * (2.0 * rollOf(mouth.key, 0x6) - 1.0);
					const double turn = (side + jitter) * radians(kSourceFan);
					mouth.upward = -river.ahead * det_math::cos(turn) - river.leftward * det_math::sin(turn);
					addStream(mouth);
				}
			}

			void addStreams(const Course& river) {
				const double middle = alongFromArea(river);
				const double reach = area.reachMeters + kStreamStretch + river.widest + kStreamSpacing;
				const auto	 first = std::max<std::int64_t>(1, std::llround(std::floor((middle - reach) / kStreamSpacing)));
				const auto	 last = std::llround(std::ceil(std::min(middle + reach, river.length) / kStreamSpacing));
				for (std::int64_t number = first; number <= last; ++number) {
					Mouth mouth{.key = foundation::hashCombine(river.key, 0x5000U + static_cast<std::uint64_t>(number))};
					if (hashUnit(mouth.key) > kStreamChance) {
						continue;
					}
					const double jitter = 0.4 * (2.0 * rollOf(mouth.key, 0x1) - 1.0);
					const double along = std::clamp((static_cast<double>(number) + jitter) * kStreamSpacing, 0.0, river.length);
					const Spot	 spot = riverSpot(river, along);
					++out.samples;
					if (river.meetsWater && drainage.waterShareAt(glm::normalize(spot.middle)) >= 0.5) {
						continue;
					}
					const double	 tilt = radians(kLeastTilt + (kMostTilt - kLeastTilt) * rollOf(mouth.key, 0x3));
					const double	 angle = along / radius;
					const glm::dvec3 ahead = river.ahead * det_math::cos(angle) - river.from * det_math::sin(angle);
					const double	 side = number % 2 == 0 ? -1.0 : 1.0;
					mouth.at = spot.middle;
					mouth.upward = river.leftward * (side * det_math::cos(tilt)) - ahead * det_math::sin(tilt);
					mouth.parentHalf = spot.half;
					mouth.slope = river.startSlope + (river.endSlope - river.startSlope) * static_cast<float>(along / river.length);
					addStream(mouth);
				}
			}

			Drainage					   drainage;
			const GeneratedWorld&		   world;
			const geometry::globe::Planet& planet;
			double						   radius;
			const GroundArea&			   area;
			bool						   underWetlands;
			WaterNear&					   out;
		};

	} // namespace

	double PlanetWater::widthMeters(float flow) {
		const double width = static_cast<double>(kWidthForFlow) * det_math::sqrt(std::max(0.0, static_cast<double>(flow)));
		return std::clamp(width, static_cast<double>(kNarrowest), static_cast<double>(kWidest));
	}

	void PlanetWater::addRivers(const GroundArea& area, bool underWetlands, WaterNear& out) const {
		Rivers(biomes, ground, area, underWetlands, out).add();
	}

} // namespace worldgen::globe
