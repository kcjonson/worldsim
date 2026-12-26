// GameWorldState.cpp - Implementation of static state holder

#include "GameWorldState.h"

#include "SceneTypes.h"

#include <application/App.h>
#include <cedar/utils/Log.h>
#include <scene/DebugLayer.h>

#include <utility>

namespace world_sim {

	namespace {

		// Releases a world no game scene took. The scene stack doesn't tell a scene that the switch it queued was
		// dropped; a debug layer outlives every scene, updates after the frame's switches have applied, and exits
		// with GL alive. The App owns it, one for all the hand-overs.
		class UntakenWorldRelease final : public app::DebugLayer {
		  public:
			UntakenWorldRelease() { added = true; }
			~UntakenWorldRelease() override { added = false; }

			void update(const app::FrameContext& /*frame*/) override {
				// The update of the frame that queued the switch, which applies in the next
				if (std::exchange(switchJustQueued, false)) {
					return;
				}
				release();
			}
			void render() override {}
			void onExit() override { release(); }

			static inline bool added = false;
			static inline bool switchJustQueued = false;

		  private:
			static void release() {
				if (GameWorldState::Take() != nullptr) {
					LOG_INFO(Game, "Released a loaded world whose switch to the game was dropped");
				}
			}
		};

	} // namespace

	// Static member definition
	std::unique_ptr<GameWorldState> GameWorldState::s_pending = nullptr;

	void GameWorldState::HandOver(app::App& app, std::unique_ptr<GameWorldState> state) {
		SetPending(std::move(state));
		UntakenWorldRelease::switchJustQueued = true;
		if (!UntakenWorldRelease::added) {
			app.addDebugLayer(std::make_unique<UntakenWorldRelease>());
		}
		app.scenes().switchTo(scenes::Game.name);
	}

	void GameWorldState::SetPending(std::unique_ptr<GameWorldState> state) {
		s_pending = std::move(state);
	}

	std::unique_ptr<GameWorldState> GameWorldState::Take() {
		return std::move(s_pending);
	}

	bool GameWorldState::HasPending() {
		return s_pending != nullptr;
	}

} // namespace world_sim
