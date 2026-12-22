// One frame's use of the collider entity index near home, against range(0) colliding entities about 106 km off (storage
// containers holding far chunks). Queries: a collision query around each of three colonists, twice, as
// PlacedObstacleCollisionSystem asks; its time should not grow with range(0). Refresh: the refresh NavigationSystem
// runs each frame, finding nothing changed; it walks every entity with a Location and an Appearance, so it grows with
// range(0), by the walk alone.

#include "ColliderEntityIndex.h"
#include "EntityPosition.h"
#include "World.h"
#include "components/Appearance.h"
#include "components/Transform.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <ecs/LandingPoints.test.h>

#include <benchmark/benchmark.h>

#include <vector>

namespace {

	using ecs::test::fromLanding;

	constexpr const char* kBox = "Bench_ColliderEntityBox";

	void runColliderEntityFrame(benchmark::State& state, bool queries) {
		assets::AssetDefinition box;
		box.defName = kBox;
		box.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.5F, 0.4F}});
		assets::AssetRegistry::Get().registerTestDefinition(box);
		{
			ecs::World world;
			const auto place = [&world](world::WorldPoint at) {
				const ecs::EntityID entity = world.createEntity();
				ecs::setPosition(world, entity, at);
				world.addComponent<ecs::Rotation>(entity, ecs::Rotation{0.0F});
				world.addComponent<ecs::Appearance>(entity, ecs::Appearance{kBox});
			};
			// A few near home, as a colony's furniture.
			for (int index = 0; index < 8; ++index) {
				place(fromLanding(-20.0F + static_cast<float>(index) * 4.0F, -30.0F));
			}
			for (int64_t index = 0; index < state.range(0); ++index) {
				place(fromLanding(-14600.0F + static_cast<float>(index % 14) * 512.0F, 107880.0F + static_cast<float>(index / 14) * 512.0F));
			}
			ecs::ColliderEntityIndex index;
			static_cast<void>(index.refresh(world, assets::AssetRegistry::Get()));
			const std::vector<world::WorldPoint>		   colonists{fromLanding(-25.0F, -27.0F), fromLanding(-10.0F, -31.0F), fromLanding(5.0F, -28.0F)};
			std::vector<const ecs::ColliderEntityIndex::Entry*> found;
			for (auto _ : state) {
				if (!queries) {
					benchmark::DoNotOptimize(index.refresh(world, assets::AssetRegistry::Get()));
					continue;
				}
				for (int iteration = 0; iteration < 2; ++iteration) {
					for (const world::WorldPoint colonist : colonists) {
						found.clear();
						index.queryBox(colonist + glm::vec2{-3.0F}, glm::vec2{6.0F}, found);
						benchmark::DoNotOptimize(found.data());
					}
				}
			}
		}
		assets::AssetRegistry::Get().clearDefinitions();
	}

	void BM_ColliderEntityQueries(benchmark::State& state) { runColliderEntityFrame(state, true); }

	void BM_ColliderEntityRefresh(benchmark::State& state) { runColliderEntityFrame(state, false); }

} // namespace

BENCHMARK(BM_ColliderEntityQueries)->Arg(0)->Arg(200)->Arg(2000)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_ColliderEntityRefresh)->Arg(0)->Arg(200)->Arg(2000)->Unit(benchmark::kMicrosecond);
