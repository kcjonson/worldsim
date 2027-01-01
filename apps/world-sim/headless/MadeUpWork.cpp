#include "MadeUpWork.h"

#include "scenes/game/dev/GroundRefusal.h"
#include "scenes/game/dev/TestBase.h"
#include "scenes/game/world/orders/MarkOrder.h"

#include <assets/AssetRegistry.h>
#include <ecs/MarkRegistry.h>
#include <ecs/components/Colonist.h>
#include <ecs/systems/MarkSystem.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <math/DeterministicMath.h>
#include <world/coordinates/Frame.h>

#include <glm/vec2.hpp>

#include <cmath>
#include <optional>
#include <vector>

namespace world_sim {

	namespace {

		constexpr float		  kMarkedMeters = 60.0F;
		constexpr std::size_t kColonistsToAFloor = 5;
		constexpr std::size_t kColonistsToAContainer = 10;
		constexpr const char* kContainer = "StorageBox";
		constexpr const char* kFloorMaterial = "Wood";
		constexpr const char* kDeer = "RedDeer";

		/// Spread evenly round a point, the nearest first, `apart` metres from one to the next.
		glm::vec2 spiral(std::size_t index, float apart) {
			constexpr double kGoldenAngle = 2.399963229728653;
			const double	 angle = kGoldenAngle * static_cast<double>(index);
			const double	 radius = static_cast<double>(apart) * std::sqrt(static_cast<double>(index) + 0.5);
			return {
				static_cast<float>(radius * foundation::det_math::cos(angle)), static_cast<float>(radius * foundation::det_math::sin(angle))
			};
		}

		class Giving {
		  public:
			explicit Giving(HeadlessGame& game)
				: game(game),
				  navigation(game.entities().getSystem<ecs::NavigationSystem>()) {}

			bool colonists(std::size_t wanted) {
				std::vector<Arrival> arrivals;
				const std::size_t	 landed = game.entities().count<ecs::Colonist>();
				for (std::size_t index = landed; index < wanted; ++index) {
					const auto point = navigation.nearestPathablePoint(game.home() + spiral(index, 1.5F));
					if (!point) {
						return false;
					}
					arrivals.push_back({.point = *point, .name = "Colonist " + std::to_string(index + 1)});
				}
				game.running().spawnColonists(arrivals);
				return true;
			}

			bool deer(std::size_t wanted) {
				std::size_t standing = 0;
				for (std::size_t index = 0; standing < wanted && index < 20 * wanted; ++index) {
					const auto point = navigation.nearestPathablePoint(game.home() + spiral(index + 1, 8.0F));
					if (!point) {
						continue;
					}
					const ecs::AnimalKey key = game.entities().liveAnimals().nextLooseKey(point->chunk());
					if (game.data().rules().wildAnimals.spawn(game.entities(), key, kDeer, *point) != ecs::kInvalidEntity) {
						++standing;
					}
				}
				return standing == wanted;
			}

			bool marks() {
				const assets::EntryLibrary& entries = game.data().rules().entries;
				const auto&					registry = assets::AssetRegistry::Get();
				ecs::MarkRegistry&			marks = game.entities().getSystem<ecs::MarkSystem>().registry();
				const double				now = game.entities().getSystem<ecs::TimeSystem>().simulationSeconds();
				for (const auto& hit : game.plants().placedNear(game.home(), kMarkedMeters)) {
					const auto kind = markKindOf(entries, registry, hit.entity->defName, MarkTargetType::Placed);
					if (kind.valid()) {
						marks.mark(kind, registry.getDefNameId(hit.entity->defName), hit.point, now);
					}
				}
				return !marks.empty();
			}

			bool floors(std::size_t wanted) {
				construction::ConstructionWorld& built = game.plans().world();
				return somewhere(wanted, 9.0F, [&](const world::WorldPoint& middle) {
					const std::vector<world::WorldPoint> corners{
						middle + glm::vec2(-2.0F, -2.0F),
						middle + glm::vec2(2.0F, -2.0F),
						middle + glm::vec2(2.0F, 2.0F),
						middle + glm::vec2(-2.0F, 2.0F)
					};
					if (!foundationGroundRefusal(&navigation, corners).empty()) {
						return false;
					}
					const world::Frame frame = built.frameAt(corners.front());
					const auto		   floor = built.commitFoundation(frame, frame.millimeters(corners), kFloorMaterial);
					return floor.ok() && game.plans().foundations().spawnBlueprintEntity(floor.id) != ecs::kInvalidEntity;
				});
			}

			bool roomsWithContainers(std::size_t wanted) {
				const auto groundRefusal = [&](const TestBaseBuilding& building) {
					std::vector<world::WorldPoint> corners;
					for (const cedar::Vec2 corner : building.footprint) {
						corners.push_back(building.frame.point(glm::vec2(corner)));
					}
					return foundationGroundRefusal(&navigation, corners);
				};
				return somewhere(wanted, 11.0F, [&](const world::WorldPoint& middle) {
					const TestBaseResult made = buildTestBase(game.plans(), game.entities(), middle, 1, groundRefusal);
					return testBaseFailure(made).empty() && game.items().spawnEntity(kContainer, middle, 0) != ecs::kInvalidEntity;
				});
			}

			bool containers(std::size_t wanted) {
				return somewhere(wanted, 5.0F, [&](const world::WorldPoint& at) {
					if (game.items().refusalAt(kContainer, at, 0, ecs::kInvalidEntity, PlacementSystem::PlacementRules::Dev)) {
						return false;
					}
					game.items().spawnEntity(kContainer, at, 0);
					return true;
				});
			}

		  private:
			/// Tries place after place outward from the landing until so many have been taken.
			template <typename Take>
			bool somewhere(std::size_t wanted, float apart, const Take& take) {
				constexpr std::size_t kTries = 400;
				std::size_t			  taken = 0;
				for (std::size_t index = 1; taken < wanted && index < kTries; ++index) {
					taken += take(game.home() + spiral(index, apart)) ? 1 : 0;
				}
				return taken == wanted;
			}

			HeadlessGame&				 game;
			const ecs::NavigationSystem& navigation;
		};

		std::size_t shareOf(std::size_t colonists, std::size_t each) {
			return (colonists + each - 1) / each;
		}

	} // namespace

	std::string giveWork(HeadlessGame& game, const MadeUpWork& work) {
		Giving giving(game);
		if (!giving.colonists(work.colonists)) {
			return "there is no room to stand by the landing";
		}
		if (!giving.deer(work.deer)) {
			return "the deer have nowhere to stand";
		}
		// In the order OrderRecorder writes what came in one gap, so that a recording of this makes the same entities.
		if (!giving.floors(shareOf(work.colonists, kColonistsToAFloor))) {
			return "there is no ground for the floors";
		}
		if (work.rooms > 0 && !giving.roomsWithContainers(work.rooms)) {
			return "there is no ground for the rooms";
		}
		if (work.rooms == 0 && !giving.containers(shareOf(work.colonists, kColonistsToAContainer))) {
			return "there is no room for the storage containers";
		}
		return giving.marks() ? std::string() : "nothing by the landing can be cut";
	}

} // namespace world_sim
