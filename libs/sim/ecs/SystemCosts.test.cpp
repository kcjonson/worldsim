#include "World.h"

#include "components/Movement.h"
#include "AnimalKeys.test.h"

#include <gtest/gtest.h>

namespace ecs {
	namespace {

		class VisitsMovers : public ISystem {
		  public:
			void update(float /*deltaTime*/) override {
				for (auto [entity, velocity] : world->view<Velocity>()) {
					const MoverTimer timer = world->moverTimer(entity);
				}
			}
			[[nodiscard]] int		  priority() const override { return 1; }
			[[nodiscard]] const char* name() const override { return "VisitsMovers"; }
		};

		TEST(SystemCostsTest, MoversAreCountedByKindOnlyWhileTheyAreTimed) {
			World world;
			world.registerSystem<VisitsMovers>();
			for (int index = 0; index < 3; ++index) {
				const EntityID mover = world.createEntity();
				world.addComponent<Velocity>(mover, Velocity{});
				if (index == 0) {
					world.addComponent<WildAnimal>(mover, test::testAnimal());
				}
			}

			world.update(0.1F);
			ASSERT_EQ(world.systemCosts().size(), 1U);
			EXPECT_EQ(world.systemCosts()[0].updates, 1U);
			EXPECT_EQ(world.systemCosts()[0].colonists.visits, 0U);

			world.timeMovers(true);
			world.resetSystemCosts();
			world.update(0.1F);
			world.update(0.1F);
			EXPECT_STREQ(world.systemCosts()[0].name, "VisitsMovers");
			EXPECT_EQ(world.systemCosts()[0].updates, 2U);
			EXPECT_EQ(world.systemCosts()[0].colonists.visits, 4U);
			EXPECT_EQ(world.systemCosts()[0].animals.visits, 2U);
		}

	} // namespace
} // namespace ecs
