// A loaded world handed to the game scene, over the real scene stack: taken when the switch applies, released with
// the app still up when it doesn't.

#include "GameWorldState.h"

#include <application/App.h>
#include <platform/HeadlessPlatform.h>
#include <worldgen/data/GeneratedWorld.h>

#include <gtest/gtest.h>

#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace world_sim::testing {

	namespace {

		class StubScene final : public app::Scene {
		  public:
			explicit StubScene(std::function<void()> entered = {})
				: entered(std::move(entered)) {}
			const char* name() const override { return "stub"; }
			void		render(float /*alpha*/) override {}
			void		onEnter(app::App& /*app*/) override {
				   if (entered) {
					   entered();
				   }
			}
			void update(const app::FrameContext& /*frame*/) override {
				if (onUpdate) {
					std::exchange(onUpdate, {})();
				}
			}
			std::function<void()> onUpdate;

		  private:
			std::function<void()> entered;
		};

		class WorldHandOverTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				auto headless = std::make_unique<app::HeadlessPlatform>(1280, 720);
				platform = headless.get();
				app = app::App::create({.applicationName = "world-sim-tests"}, std::move(headless));
				ASSERT_NE(app, nullptr);
				app->scenes().add("loading", [] { return std::make_unique<StubScene>(); });
				app->scenes().add("menu", [] { return std::make_unique<StubScene>(); });
				app->scenes().add("game", [this] { return std::make_unique<StubScene>([this] { taken = GameWorldState::Take(); }); });
			}

			void TearDown() override {
				taken.reset();
				app.reset();
			}

			void frame() {
				platform->clock().advance(1.0 / 60.0);
				(void)app->tick();
			}

			// A frame whose top scene hands a world over, as the loading scene does
			void handOver() {
				ASSERT_TRUE(app->scenes().switchTo("loading"));
				frame();
				auto state = std::make_unique<GameWorldState>();
				auto planet = std::make_shared<const worldgen::GeneratedWorld>();
				waiting = planet;
				state->planet = std::move(planet);
				auto shared = std::make_shared<std::unique_ptr<GameWorldState>>(std::move(state));
				static_cast<StubScene*>(app->scenes().top())->onUpdate = [this, shared] {
					GameWorldState::HandOver(*app, std::move(*shared));
				};
				frame();
				ASSERT_TRUE(GameWorldState::HasPending());
			}

			app::HeadlessPlatform*						  platform = nullptr;
			std::unique_ptr<app::App>					  app;
			std::unique_ptr<GameWorldState>				  taken;
			std::weak_ptr<const worldgen::GeneratedWorld> waiting;
		};

	} // namespace

	// Twice, since the second hand-over finds the first's release already in place.
	TEST_F(WorldHandOverTest, TheGameSceneTakesTheWorld) {
		for (int game = 0; game < 2; ++game) {
			handOver();
			frame();
			ASSERT_NE(taken, nullptr) << "game " << game;
			EXPECT_FALSE(waiting.expired());
			taken.reset();
		}
	}

	TEST_F(WorldHandOverTest, AnotherSwitchInItsPlaceReleasesTheWorld) {
		for (int game = 0; game < 2; ++game) {
			handOver();
			ASSERT_TRUE(app->scenes().switchTo("menu"));
			frame();
			frame();
			EXPECT_FALSE(GameWorldState::HasPending()) << "game " << game;
			EXPECT_TRUE(waiting.expired()) << "game " << game;
			EXPECT_EQ(app->scenes().topName(), "menu");
		}
	}

	TEST_F(WorldHandOverTest, AnExitBeforeTheSwitchReleasesTheWorldWithTheAppStillUp) {
		handOver();
		app->shutdown();
		EXPECT_FALSE(GameWorldState::HasPending());
		EXPECT_TRUE(waiting.expired());
	}

} // namespace world_sim::testing
