#include "World.h"

#include "components/Movement.h"
#include "AnimalKeys.test.h"

#include <gtest/gtest.h>

#include <utility>
#include <vector>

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

		/// One of two priorities, by turns.
		template <int kNumber>
		class Numbered : public ISystem {
		  public:
			explicit Numbered(std::vector<int>& ran)
				: ran(ran) {}
			void					  update(float /*deltaTime*/) override { ran.push_back(kNumber); }
			[[nodiscard]] int		  priority() const override { return kNumber % 2; }
			[[nodiscard]] const char* name() const override { return "Numbered"; }

		  private:
			std::vector<int>& ran;
		};

		template <int... kNumbers>
		void registerNumbered(World& world, std::vector<int>& ran, std::integer_sequence<int, kNumbers...> /*numbers*/) {
			(world.registerSystem<Numbered<kNumbers>>(ran), ...);
		}

		// More than a sort takes one by one, which keeps the order of equals whether it means to or not.
		TEST(SystemOrderTest, SystemsOfOnePriorityRunAsTheyWereRegistered) {
			constexpr int	 kSystems = 80;
			World			 world;
			std::vector<int> ran;
			registerNumbered(world, ran, std::make_integer_sequence<int, kSystems>{});
			world.update(0.1F);
			std::vector<int> expected;
			for (const int priority : {0, 1}) {
				for (int number = priority; number < kSystems; number += 2) {
					expected.push_back(number);
				}
			}
			EXPECT_EQ(ran, expected);
		}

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
