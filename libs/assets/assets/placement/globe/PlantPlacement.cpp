#include "PlantPlacement.h"

#include "PlantTraits.h"

#include "assets/AssetRegistry.h"
#include "assets/placement/PlacementExecutor.h"
#include "assets/placement/WorldDepthSort.h"

#include <math/DeterministicMath.h>
#include <world/generation/GroveShape.h>

#include <cedar/vector/Types.h>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
#include <tuple>
#include <utility>

namespace assets::globe {

	using geometry::globe::Frame;
	using geometry::globe::Place;
	using geometry::globe::Planet;
	using world::globe::ChunkName;
	using world::globe::PlantCells;

	namespace {

		// Which of a spot's or a plant's numbers a draw is. Another one leaves the rest as they are; renumbering them changes the
		// world.
		enum class Draw : std::uint64_t {
			Order,
			ClumpSize,
			ClumpRadius,
			MemberReach,
			MemberWay,
			Rotation,
			Scale,
			Tint,
		};

		std::uint64_t drawn(std::uint64_t key, Draw draw) {
			return draws::combine(key, static_cast<std::uint64_t>(draw));
		}

		enum class Answer : std::uint8_t { No, Yes, Unknown };

		// Flat metres in a chunk's frame are this near the ground's, over any distance a rule has.
		constexpr double kFlatSlack = 0.001;

		constexpr double kCellMeters = 4.0; // of ground, that spots are found by

		// How many of its own kind, one leading to the next, the ground past a border is made to hold at first. When a chunk
		// needs more, it is all done again with twice as much.
		constexpr double kFirstHops = 1.0;

		// A spot goes by the biome of the nearest mesh point.
		constexpr double kBiomesKnownMeters = static_cast<double>(world::globe::kBiomesBeyondMeters) - 1.0;

		struct Look {
			std::uint32_t templateId = 0;
			MeshYExtent	  extent;
			float		  crown = 0.0F;
			bool		  isKnown = false;
		};

		struct Member {
			Place				  place;
			glm::dvec2			  flat{0.0};
			std::uint64_t		  key = 0;
			std::optional<Answer> stands;
		};

		// A spot where a plant or a clump may start.
		struct Start {
			Place					  place;
			glm::dvec2				  flat{0.0};
			std::uint64_t			  key = 0;
			std::uint64_t			  order = 0;
			double					  chance = 0.0;
			bool					  isOwn = false;
			bool					  isReady = false; // what follows is known
			const BiomePlacement*	  placement = nullptr;
			float					  most = 0.0F; // the chance it has to come under, before relations
			float					  tighten = 1.0F;
			float					  crown = 0.0F;
			std::optional<TreeTraits> traits;
			std::optional<Answer>	  stands;
			std::vector<Member>		  members; // of a clump that stands, once asked for

			bool isBefore(const Start& other) const { return std::tie(order, place) < std::tie(other.order, other.place); }
		};

		// What is known of a kind round a chunk.
		struct Kind {
			bool					   isGathered = false;
			double					   meters = 0.0; // past the border, how far its starts are all here
			std::vector<Start>		   starts;
			std::vector<Look>		   looks; // by the first of its age class, and then by variant
			std::vector<std::uint32_t> firstLook;
			std::optional<bool>		   isTall;

			// The starts by cells of ground.
			glm::dvec2				   corner{0.0};
			std::int64_t			   columns = 0;
			std::int64_t			   rows = 0;
			std::vector<std::uint32_t> cellStarts;
			std::vector<std::uint32_t> byCell;
		};

	} // namespace

	class PlantPlacement::Chunk {
	  public:
		Chunk(const PlantPlacement& ofPlacement, const ChunkArgs& args, double hops)
			: placement(ofPlacement),
			  name(args.ground.name),
			  kinds(ofPlacement.rules.size()),
			  onlyBiome(args.ground.biomes.isOne() ? std::optional(args.ground.biomes.first()) : std::nullopt),
			  mostTrees(crownReach()),
			  groundMeters(setReaches(hops)),
			  water(args.waterIn(areaWithin(groundMeters))),
			  around(
				  {.chunks = ofPlacement.chunks,
				   .planet = args.planet,
				   .water = water.deep,
				   .wadedWater = water.waded,
				   .ground = args.ground,
				   .answers = args.answers,
				   .field = args.field,
				   .meters = groundMeters}
			  ),
			  answers(args.answers) {}

		// Empty when the ground past the border that it looked at was too little.
		std::optional<std::vector<PlacedPlant>> place() {
			std::vector<PlacedPlant> out;
			for (std::uint32_t kind = 0; kind < kinds.size() && !isShort; ++kind) {
				if (placement.rules[kind].mostChance > 0.0 && mayStandHere(kind)) {
					placeKind(kind, out);
				}
			}
			for (const PoleThing& pole : placement.poles) {
				if (pole.chunk == name) {
					out.push_back(pole.placed);
				}
			}
			return isShort ? std::nullopt : std::optional(std::move(out));
		}

	  private:
		const PlantRule& ruleOf(std::uint32_t kind) const { return placement.rules[kind]; }

		bool mayGrowHere(std::uint32_t kind) const { return !onlyBiome || ruleOf(kind).growthIn(*onlyBiome).placement != nullptr; }

		// Whether any starts here, or can reach in from the nearest ground that may have another biome.
		bool mayStandHere(std::uint32_t kind) const { return mayGrowHere(kind) || ruleOf(kind).clumpReach >= kBiomesKnownMeters; }

		static bool isCrowned(const PlantRule& rule) { return rule.def != nullptr && rule.def->placement.crownSpacing > 0.0F; }

		// The largest crown of all kinds that keep theirs apart, those that only grow somewhere past the border too.
		double crownReach() {
			double most = 0.0;
			for (std::uint32_t kind = 0; kind < kinds.size(); ++kind) {
				if (!isCrowned(ruleOf(kind))) {
					continue;
				}
				for (std::size_t ageClass = 0; ageClass < std::max<std::size_t>(ruleOf(kind).def->ageClasses.size(), 1); ++ageClass) {
					const std::uint32_t variants = variantsOf(*ruleOf(kind).def, ageClass);
					for (std::uint32_t variant = 0; variant < variants; ++variant) {
						const TreeTraits traits{
							.ageClass = static_cast<std::uint8_t>(ageClass), .variant = static_cast<std::uint16_t>(variant)
						};
						most = std::max(most, static_cast<double>(lookOf(kind, traits).crown));
					}
				}
			}
			return most;
		}

		static std::uint32_t variantsOf(const AssetDefinition& def, std::size_t ageClass) {
			return std::max<std::uint32_t>(def.ageClasses.empty() ? def.variantCount : def.ageClasses[ageClass].variants, 1);
		}

		// How far past the border each kind's starts have to be known: for a clump's own plants to come in over it, and for
		// what the later kinds read. Gives how far the ground is asked for.
		double setReaches(double hops) {
			double furthest = 0.0;
			double crownsAsked = 0.0; // by the later kinds that keep their crowns apart
			for (std::size_t kind = kinds.size(); kind-- > 0;) {
				const PlantRule& rule = placement.rules[kind];
				if (rule.def == nullptr) {
					continue;
				}
				double& meters = kinds[kind].meters;
				meters = std::max(meters, rule.clumpReach);
				double own = rule.ownReach;
				if (isCrowned(rule)) {
					const double reach = 2.0 * static_cast<double>(rule.def->placement.crownSpacing) * mostTrees;
					meters = std::max(meters, crownsAsked);
					own = std::max(own, reach);
					meters += hops * own;
					crownsAsked = std::max(crownsAsked, meters + reach);
				} else if (own > 0.0) {
					meters += hops * (own + rule.clumpReach);
				}
				meters += kBorderSlackMeters * hops / kFirstHops;
				const double read = meters + (rule.choosesMembers ? rule.clumpReach : 0.0);
				for (const PlantRule::Relation& relation : rule.relations) {
					for (const std::uint32_t target : relation.kinds) {
						if (target != kind) {
							kinds[target].meters =
								std::max(kinds[target].meters, read + relation.meters + placement.rules[target].clumpReach);
						}
					}
				}
				double beside = rule.clumpReach;
				for (const PlantRule::Growth& growth : rule.growths) {
					beside = std::max(beside, growth.near ? growth.near->meters + kWaterByLandMeters : 0.0);
				}
				furthest = std::max(furthest, meters + kBorderSlackMeters + beside);
			}
			return furthest;
		}

		worldgen::globe::GroundArea areaWithin(double meters) const {
			const world::globe::GroundMesh& mesh = placement.chunks.mesh();
			std::vector<Place>				border;
			for (const world::globe::MeshPoint& point : placement.chunks.border(name)) {
				border.push_back(mesh.place(point));
			}
			return worldgen::globe::areaRound(mesh.planet(), placement.chunks.frame(name).origin(), border, meters);
		}

		Start startOf(const PlantCells::Spot& spot, bool isOwn) const {
			return {
				.place = spot.place,
				.flat = around.frame().toMeters(spot.place),
				.key = spot.roll,
				.order = drawn(spot.roll, Draw::Order),
				.chance = spot.chance,
				.isOwn = isOwn,
				.members = {},
			};
		}

		void gather(std::uint32_t number) {
			Kind& kind = kinds[number];
			if (kind.isGathered) {
				return;
			}
			kind.isGathered = true;
			const PlantCells& cells = placement.cells[number];
			if (mayGrowHere(number)) {
				for (const PlantCells::Spot& spot : cells.in(name)) {
					Start start = startOf(spot, true);
					if (makeReady(number, start)) {
						kind.starts.push_back(std::move(start));
					}
				}
			}
			for (const PlantCells::SpotBeyond& beyond : cells.beyond(name, kind.meters)) {
				kind.starts.push_back(startOf(beyond.spot, false));
			}
			fileByCell(kind);
		}

		static void fileByCell(Kind& kind) {
			glm::dvec2 low(std::numeric_limits<double>::max());
			glm::dvec2 high(std::numeric_limits<double>::lowest());
			for (const Start& start : kind.starts) {
				low = glm::min(low, start.flat);
				high = glm::max(high, start.flat);
			}
			if (kind.starts.empty()) {
				return;
			}
			kind.corner = low;
			kind.columns = static_cast<std::int64_t>((high.x - low.x) / kCellMeters) + 1;
			kind.rows = static_cast<std::int64_t>((high.y - low.y) / kCellMeters) + 1;
			const auto cellOf = [&](const Start& start) {
				const glm::dvec2 at = (start.flat - low) / kCellMeters;
				return static_cast<std::size_t>(static_cast<std::int64_t>(at.y) * kind.columns + static_cast<std::int64_t>(at.x));
			};
			kind.cellStarts.assign(static_cast<std::size_t>(kind.columns * kind.rows) + 1, 0);
			for (const Start& start : kind.starts) {
				++kind.cellStarts[cellOf(start) + 1];
			}
			for (std::size_t cell = 1; cell < kind.cellStarts.size(); ++cell) {
				kind.cellStarts[cell] += kind.cellStarts[cell - 1];
			}
			kind.byCell.resize(kind.starts.size());
			std::vector<std::uint32_t> next = kind.cellStarts;
			for (std::uint32_t i = 0; i < kind.starts.size(); ++i) {
				kind.byCell[next[cellOf(kind.starts[i])]++] = i;
			}
		}

		// Whether something of its kind may start there at all, whatever else stands near. Fills in what the rest goes by.
		bool makeReady(std::uint32_t kind, Start& start) {
			start.isReady = true;
			const PlantRule&		 rule = ruleOf(kind);
			const PlantRule::Growth& growth = rule.growthIn(biomeOf(start));
			if (growth.placement == nullptr) {
				return false;
			}
			const auto mayStand = [&] {
				return start.chance < static_cast<double>(start.most) * static_cast<double>(rule.mostBoost);
			};
			start.most = growth.placement->spawnChance;
			if (!mayStand()) {
				return false;
			}
			const bool isSpaced = growth.placement->distribution == Distribution::Spaced;
			if (isSpaced) {
				const glm::dvec3 direction(directionOf(start.place));
				const float		 stand = placement.groves.standAt(direction);
				// What it is at most, before a gap in the stand is looked for.
				if (start.chance >= static_cast<double>(start.most * mostScale(stand)) * static_cast<double>(rule.mostBoost)) {
					return false;
				}
				start.most *= placement.groves.spawnScale(stand, direction);
				if (!mayStand()) {
					return false;
				}
				if (isCrowned(rule)) {
					start.traits = traitsAt(kind, start.place, stand);
				}
				start.tighten = 1.0F - world::grove::kThicketTighten * world::grove::thicketWeight(stand);
			}
			if (around.isWet(start.place) || (growth.near && !around.isNear(start.place, growth.near->surface, growth.near->meters))) {
				return false;
			}
			if (start.traits) {
				start.crown = lookOf(kind, *start.traits).crown;
			}
			start.placement = growth.placement;
			return true;
		}

		static float mostScale(float stand) {
			return world::grove::kGladeSpawnMin + (1.0F - world::grove::kGladeSpawnMin) * world::grove::gladeWeight(stand);
		}

		TreeTraits traitsAt(std::uint32_t kind, const Place& place, std::optional<float> stand = {}) const {
			return plantTraits(
				{.def = *ruleOf(kind).def, .groves = placement.groves, .place = place, .worldSeed = placement.worldSeed, .stand = stand}
			);
		}

		world::Biome biomeOf(const Start& start) { return start.isOwn && onlyBiome ? *onlyBiome : around.biomeAt(start.place); }

		// Whether a start stands, its place and those of all that stand before it being what decide.
		Answer stands(std::uint32_t kind, Start& start) {
			if (!start.stands) {
				start.stands = decide(kind, start);
			}
			return *start.stands;
		}

		Answer decide(std::uint32_t kind, Start& start) {
			if (!start.isReady) {
				makeReady(kind, start);
			}
			if (start.placement == nullptr) {
				return Answer::No;
			}
			// Some come from further out than the ground is asked for, most of all by a corner.
			if (!start.isOwn && around.metersToBorder(start.flat) > kinds[kind].meters + kBorderSlackMeters) {
				return Answer::Unknown;
			}
			const PlantRule& rule = ruleOf(kind);
			bool			 isSure = true;
			if (start.placement->distribution == Distribution::Spaced) {
				const double apart = static_cast<double>(start.placement->spacing.minDistance * start.tighten);
				if (apart > 0.0) {
					const Answer crowded = isAnyNear(kind, kind, start, start, apart);
					if (crowded == Answer::Yes) {
						return Answer::No;
					}
					isSure = crowded == Answer::No;
				}
				if (start.crown > 0.0F) {
					for (std::uint32_t other = 0; other <= kind; ++other) {
						if (!isCrowned(ruleOf(other))) {
							continue;
						}
						const Answer crowded = isCrownNear(kind, other, start);
						if (crowded == Answer::Yes) {
							return Answer::No;
						}
						isSure = isSure && crowded == Answer::No;
					}
				}
			}

			// The least and the most that relations can make of its chance.
			float least = start.most;
			float most = start.most;
			for (const PlantRule::Relation& relation : rule.relations) {
				const Answer near = isRelationNear(kind, relation, start, start);
				const float	 with = relation.factor;
				const float	 without = relation.kind == RelationshipKind::Requires ? 0.0F : 1.0F;
				least *= near == Answer::Yes ? with : near == Answer::No ? without : std::min(with, without);
				most *= near == Answer::Yes ? with : near == Answer::No ? without : std::max(with, without);
			}
			if (start.chance >= static_cast<double>(most)) {
				return Answer::No;
			}
			return isSure && start.chance < static_cast<double>(least) ? Answer::Yes : Answer::Unknown;
		}

		template <typename Spot>
		Answer isRelationNear(std::uint32_t kind, const PlantRule::Relation& relation, const Start& reader, const Spot& at) {
			Answer out = Answer::No;
			for (const std::uint32_t target : relation.kinds) {
				const Answer near = isAnyNear(kind, target, reader, at, relation.meters);
				if (near == Answer::Yes) {
					return near;
				}
				out = near == Answer::Unknown ? near : out;
			}
			return out;
		}

		// Ground metres, to the last bit the same from either end and in every chunk's frame, but that they are only worked out
		// where the flat ones don't settle it.
		bool isWithin(const Place& one, const glm::dvec2& oneFlat, const Place& other, const glm::dvec2& otherFlat, double meters) const {
			const glm::dvec2 gap = otherFlat - oneFlat;
			const double	 squared = glm::dot(gap, gap);
			if (squared > (meters + kFlatSlack) * (meters + kFlatSlack)) {
				return false;
			}
			if (meters > kFlatSlack && squared < (meters - kFlatSlack) * (meters - kFlatSlack)) {
				return true;
			}
			return groundDistanceMeters(placement.chunks.mesh().planet(), std::min(one, other), std::max(one, other)) <= meters;
		}

		// Calls `visit` with the starts of a kind that may lie within so many metres, until it gives true. Says whether all of
		// them are known.
		template <typename Visit>
		bool eachNear(std::uint32_t number, const Start& reader, const glm::dvec2& at, double meters, const Visit& visit) {
			const double out = reader.isOwn ? glm::length(at - reader.flat) : around.metersToBorder(at);
			if (!mayGrowHere(number) && out + meters < kBiomesKnownMeters) {
				return true;
			}
			gather(number);
			Kind& kind = kinds[number];
			if (!kind.starts.empty()) {
				const glm::dvec2   from = glm::floor((at - kind.corner - meters - kFlatSlack) / kCellMeters);
				const glm::dvec2   to = glm::floor((at - kind.corner + meters + kFlatSlack) / kCellMeters);
				const std::int64_t firstColumn = std::max(static_cast<std::int64_t>(from.x), std::int64_t{0});
				const std::int64_t lastColumn = std::min(static_cast<std::int64_t>(to.x), kind.columns - 1);
				const std::int64_t firstRow = std::max(static_cast<std::int64_t>(from.y), std::int64_t{0});
				const std::int64_t lastRow = std::min(static_cast<std::int64_t>(to.y), kind.rows - 1);
				for (std::int64_t row = firstRow; row <= lastRow && firstColumn <= lastColumn; ++row) {
					const std::uint32_t first = kind.cellStarts[static_cast<std::size_t>(row * kind.columns + firstColumn)];
					const std::uint32_t end = kind.cellStarts[static_cast<std::size_t>(row * kind.columns + lastColumn + 1)];
					for (std::uint32_t i = first; i < end; ++i) {
						if (visit(kind.starts[kind.byCell[i]])) {
							return true;
						}
					}
				}
			}
			return out + meters <= kind.meters;
		}

		// Whether a plant of a kind that stands before `reader` is within so many metres of a spot.
		template <typename Spot>
		Answer isAnyNear(std::uint32_t readerKind, std::uint32_t number, const Start& reader, const Spot& at, double meters) {
			const double reach = ruleOf(number).clumpReach;
			Answer		 out = Answer::No;
			const bool	 isAll = eachNear(number, reader, at.flat, meters + reach, [&](Start& start) {
				  if (number == readerKind && !start.isBefore(reader)) {
					  return false;
				  }
				  const bool mayClump = reach > 0.0;
				  if (!isWithin(at.place, at.flat, start.place, start.flat, meters + (mayClump ? reach + kFlatSlack : 0.0))) {
					  return false;
				  }
				  Answer near = stands(number, start);
				  if (near == Answer::No) {
					  return false;
				  }
				  if (start.placement->distribution == Distribution::Clumped) {
					  Answer member = Answer::No;
					  for (Member& plant : membersOf(start)) {
						  if (!isWithin(at.place, at.flat, plant.place, plant.flat, meters)) {
							  continue;
						  }
						  const Answer standing = memberStands(number, start, plant);
						  if (standing == Answer::Yes) {
							  member = standing;
							  break;
						  }
						  member = standing == Answer::Unknown ? standing : member;
					  }
					  near = member == Answer::Yes ? near : member;
				  } else if (mayClump && !isWithin(at.place, at.flat, start.place, start.flat, meters)) {
					  near = Answer::No;
				  }
				  out = near == Answer::No ? out : near;
				  return near == Answer::Yes;
			  });
			return out == Answer::No && !isAll ? Answer::Unknown : out;
		}

		// Whether a crown that stands before a start's is too near its own (PlacementParams::crownSpacing).
		Answer isCrownNear(std::uint32_t kind, std::uint32_t other, const Start& start) {
			const float	 spacing = ruleOf(kind).def->placement.crownSpacing * start.tighten;
			const double furthest = static_cast<double>(spacing) * (static_cast<double>(start.crown) + mostTrees);
			Answer		 out = Answer::No;
			const bool	 isAll = eachNear(other, start, start.flat, furthest, [&](Start& tree) {
				  if ((other == kind && !tree.isBefore(start)) || !isWithin(start.place, start.flat, tree.place, tree.flat, furthest)) {
					  return false;
				  }
				  if (!tree.isReady) {
					  makeReady(other, tree);
				  }
				  if (tree.crown <= 0.0F) {
					  return false;
				  }
				  const float small = std::min(start.crown, tree.crown);
				  const float large = std::max(start.crown, tree.crown);
				  const float need = spacing * (start.crown + tree.crown) * (0.5F + 0.5F * small / large);
				  if (!isWithin(start.place, start.flat, tree.place, tree.flat, static_cast<double>(need))) {
					  return false;
				  }
				  const Answer near = stands(other, tree);
				  out = near == Answer::No ? out : near;
				  return near == Answer::Yes;
			  });
			return out == Answer::No && !isAll ? Answer::Unknown : out;
		}

		std::vector<Member>& membersOf(Start& start) {
			if (start.members.empty()) {
				eachMember(start, [&](const Place& place, std::uint64_t key) {
					start.members.push_back({.place = place, .flat = around.frame().toMeters(place), .key = key, .stands = {}});
				});
			}
			return start.members;
		}

		template <typename Visit>
		void eachMember(const Start& start, const Visit& visit) const {
			const ClumpingParams& clumping = start.placement->clumping;
			const auto			  least = static_cast<std::uint32_t>(std::max(clumping.clumpSizeMin, 0));
			const auto			  most = static_cast<std::uint32_t>(std::max(clumping.clumpSizeMax, 0));
			const std::uint32_t	  size = draws::wholeBetween(drawn(start.key, Draw::ClumpSize), least, most);
			const double		  radius =
				kRoundOfSquare *
				static_cast<double>(draws::between(drawn(start.key, Draw::ClumpRadius), clumping.clumpRadiusMin, clumping.clumpRadiusMax));
			const Frame middle(placement.chunks.mesh().planet(), start.place);
			for (std::uint32_t member = 0; member < size; ++member) {
				const std::uint64_t key = draws::combine(start.key, std::uint64_t{member} + 1);
				const double		reach = radius * std::sqrt(static_cast<double>(draws::unit(drawn(key, Draw::MemberReach))));
				const double		way = 2.0 * std::numbers::pi * static_cast<double>(draws::unit(drawn(key, Draw::MemberWay)));
				visit(middle.toPlace(reach * glm::dvec2(foundation::det_math::cos(way), foundation::det_math::sin(way))), key);
			}
		}

		// Of a clump that stands.
		Answer memberStands(std::uint32_t kind, const Start& start, Member& member) {
			if (!member.stands) {
				member.stands = around.isWet(member.place) ? Answer::No : isMemberLeft(kind, start, member);
			}
			return *member.stands;
		}

		// One grows only where its kind can: where what it needs is near, and nothing that leaves it no chance.
		Answer isMemberLeft(std::uint32_t kind, const Start& start, const Member& member) {
			Answer out = Answer::Yes;
			if (!ruleOf(kind).choosesMembers) {
				return out;
			}
			for (const PlantRule::Relation& relation : ruleOf(kind).relations) {
				const bool isNeeded = relation.kind == RelationshipKind::Requires;
				if (!isNeeded && relation.factor > 0.0F) {
					continue;
				}
				const Answer near = isRelationNear(kind, relation, start, member);
				if (near == Answer::Unknown) {
					out = near;
				} else if ((near == Answer::Yes) != isNeeded) {
					return Answer::No;
				}
			}
			return out;
		}

		Look& lookOf(std::uint32_t number, TreeTraits traits) {
			Kind&				   kind = kinds[number];
			const AssetDefinition& def = *ruleOf(number).def;
			if (kind.looks.empty()) {
				std::uint32_t count = 0;
				for (std::size_t ageClass = 0; ageClass < std::max<std::size_t>(def.ageClasses.size(), 1); ++ageClass) {
					kind.firstLook.push_back(count);
					count += variantsOf(def, ageClass);
				}
				kind.looks.resize(count);
			}
			Look& look = kind.looks[kind.firstLook[traits.ageClass] + traits.variant];
			if (!look.isKnown) {
				AssetRegistry& registry = AssetRegistry::Get(); // which builds templates for any thread
				look.isKnown = true;
				look.templateId = registry.templateId(def.defName, traits);
				const cedar::TessellatedMesh* mesh = registry.getTemplate(look.templateId);
				look.extent = meshYExtent(mesh);
				look.crown = look.templateId == 0 || mesh == nullptr ? 0.0F : steppedCrown(crownRadius(*mesh));
			}
			return look;
		}

		void placeKind(std::uint32_t kind, std::vector<PlacedPlant>& out) {
			gather(kind);
			const double reach = ruleOf(kind).clumpReach;
			// By number, as asking may gather other kinds, though never this one again.
			for (std::size_t i = 0; i < kinds[kind].starts.size(); ++i) {
				Start& start = kinds[kind].starts[i];
				double toBorder = 0.0;
				if (!start.isOwn) {
					if (reach <= 0.0) {
						continue;
					}
					toBorder = around.metersToBorder(start.flat);
					if (toBorder > reach + kBorderSlackMeters) {
						continue;
					}
				}
				const Answer standing = stands(kind, start);
				if (standing == Answer::No) {
					continue;
				}
				if (standing == Answer::Unknown) {
					isShort = true;
					return;
				}
				if (start.placement->distribution != Distribution::Clumped) {
					if (start.isOwn) {
						put(kind, {.place = start.place, .flat = start.flat, .key = start.key, .stands = {}}, start.traits, out);
					}
					continue;
				}
				const bool isInside = start.isOwn && around.metersToBorder(start.flat) > reach + kBorderSlackMeters;
				const auto putMember = [&](Member& member) {
					if (!isInside && placement.chunks.chunkAt(member.place) != name) {
						return;
					}
					const Answer isLeft = memberStands(kind, start, member);
					isShort = isShort || isLeft == Answer::Unknown;
					if (isLeft == Answer::Yes) {
						put(kind, member, std::nullopt, out);
					}
				};
				if (!start.members.empty()) {
					std::ranges::for_each(start.members, putMember);
					continue;
				}
				eachMember(start, [&](const Place& place, std::uint64_t key) {
					Member member{.place = place, .flat = around.frame().toMeters(place), .key = key, .stands = {}};
					putMember(member);
				});
			}
		}

		// Whether something that reaches so far from its place would be drawn over what stands at a pole.
		bool isOnPole(const Place& place, double reachMeters) const {
			return std::ranges::any_of(placement.poles, [&](const PoleThing& pole) {
				return place.z == pole.placed.place.z && // the cube's face the pole is on, so that nearly none are measured
					   groundDistanceMeters(placement.chunks.mesh().planet(), pole.placed.place, place) < pole.reachMeters + reachMeters;
			});
		}

		void put(std::uint32_t number, const Member& spot, const std::optional<TreeTraits>& known, std::vector<PlacedPlant>& out) {
			// The shores that the chunk draws are thinned, and can have moved over it.
			if (answers.isInsideWater(spot.place)) {
				return;
			}
			const AssetDefinition& def = *ruleOf(number).def;
			const TreeTraits	   traits = known ? *known : traitsAt(number, spot.place);
			const Look&			   look = lookOf(number, traits);
			if (isOnPole(spot.place, static_cast<double>(look.crown))) {
				return;
			}
			std::optional<bool>&   isTall = kinds[number].isTall;
			if (!isTall) {
				isTall = AssetRegistry::Get().isTallDef(def.defName);
			}

			PlacedPlant plant{
				.place = spot.place,
				.micrometers = glm::i32vec2(glm::floor(spot.flat * 1e6 + 0.5)),
				.kind = number,
				.key = spot.key,
				.rotation = draws::between(drawn(spot.key, Draw::Rotation), -def.maxRandomRotation, def.maxRandomRotation),
				.scale = draws::between(drawn(spot.key, Draw::Scale), def.placement.scale.min, def.placement.scale.max),
				.isTallOccluder = *isTall,
				.templateId = look.templateId,
				.traits = traits,
			};
			const float brightness = 0.9F + draws::between(drawn(spot.key, Draw::Tint), -0.08F, 0.08F);
			plant.colorTint = {brightness, brightness, brightness, 1.0F};
			plant.anchorRise = computeAnchorY(0.0F, anchorLocalY(&def, traits.ageClass, look.extent, plant.rotation), plant.scale);
			out.push_back(plant);
		}

		const PlantPlacement&			   placement;
		ChunkName						   name;
		std::vector<Kind>				   kinds;
		std::optional<world::Biome>		   onlyBiome; // where the chunk, and all it knows past its border, has one
		double							   mostTrees; // the largest crown's radius
		double							   groundMeters;
		worldgen::globe::WaterNear		   water; // that near
		GroundAround					   around;
		const world::globe::GroundAnswers& answers;
		bool							   isShort = false;
	};

	PlantPlacement::PlantPlacement(const Args& args)
		: chunks(args.chunks),
		  worldSeed(args.worldSeed),
		  names(args.spawnOrder.begin(), args.spawnOrder.end()),
		  rules(plantRules(args.registry, args.spawnOrder)),
		  groves(args.chunks.mesh().rows().radiusMeters(), args.worldSeed) {
		cells.reserve(rules.size());
		for (const PlantRule& rule : rules) {
			cells.emplace_back(
				PlantCells::Args{
					.chunks = chunks,
					.spacingMeters = rule.def == nullptr ? 4.0 : static_cast<double>(rule.def->placement.samplePitch),
					.seed = draws::combine(worldSeed, rule.nameKey),
					.mostChance = rule.mostChance,
				}
			);
		}
		addPole(args.registry, Pole::North);
		addPole(args.registry, Pole::South);
	}

	void PlantPlacement::addPole(const AssetRegistry& registry, Pole pole) {
		// By name, so that of two for one pole it is always the same.
		std::vector<std::string> defNames = registry.getDefinitionNames();
		std::ranges::sort(defNames);
		const auto defName =
			std::ranges::find_if(defNames, [&](const std::string& each) { return registry.getDefinition(each)->placement.pole == pole; });
		if (defName == defNames.end()) {
			return;
		}
		const Planet&				  planet = chunks.mesh().planet();
		const Place					  place = placeToward(planet, glm::i64vec3{0, 0, pole == Pole::North ? 1 : -1});
		const ChunkName				  chunk = chunks.chunkAt(place);
		AssetRegistry&				  looks = AssetRegistry::Get();
		const std::uint32_t			  templateId = looks.templateId(*defName, TreeTraits{});
		const cedar::TessellatedMesh* mesh = looks.getTemplate(templateId);
		poles.push_back(
			{.placed =
				 {.place = place,
				  .micrometers = glm::i32vec2(glm::floor(chunks.frame(chunk).toMeters(place) * 1e6 + 0.5)),
				  .kind = static_cast<std::uint32_t>(names.size()),
				  .key = draws::combine(worldSeed, draws::nameKey(*defName)),
				  .anchorRise = computeAnchorY(0.0F, anchorLocalY(registry.getDefinition(*defName), 0, meshYExtent(mesh), 0.0F), 1.0F),
				  .isTallOccluder = looks.isTallDef(*defName),
				  .templateId = templateId,
				  .traits = {}},
			 .chunk = chunk,
			 .reachMeters = mesh != nullptr ? static_cast<double>(crownRadius(*mesh)) : 0.0}
		);
		names.push_back(*defName);
	}

	std::vector<PlacedPlant> PlantPlacement::place(const ChunkArgs& args) const {
		for (double hops = kFirstHops;; hops *= 2.0) {
			if (std::optional<std::vector<PlacedPlant>> placed = Chunk(*this, args, hops).place()) {
				return *std::move(placed);
			}
		}
	}

} // namespace assets::globe
