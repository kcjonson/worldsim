#pragma once

// The shipped Human figure and its garments in the asset registry, for the tests of what reads a colonist as he is
// drawn (the click, the selection outline, the marker over his head), and a colonist drawn as it.

#include <assets/AssetRegistry.h>
#include <assets/ViewConfig.h>
#include <ecs/World.h>
#include <ecs/components/AnimationState.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Movement.h>
#include <ecs/components/Transform.h>

#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <filesystem>
#include <numbers>

namespace world_sim::testing {

	struct HumanFigureAssets {
		test_support::TempFolder temporary{"human-figure"};
		bool					 loaded = false;

		HumanFigureAssets() {
			const std::filesystem::path repo = test_support::repoRoot() / "assets";
			std::filesystem::copy(repo / "world" / "creatures" / "Human", temporary.path() / "Human");
			std::filesystem::copy(repo / "world" / "garments", temporary.path() / "garments", std::filesystem::copy_options::recursive);
			std::filesystem::copy(repo / "world" / "materials", temporary.path() / "materials", std::filesystem::copy_options::recursive);
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			registry.clear();
			registry.loadDefinitionsFromFolder(temporary.path().string(), assets::AssetChecks::Authoring);
			const assets::AssetDefinition* human = registry.getDefinition("Human");
			loaded = assets::GameViewConfig::Get().loadFromFile(repo / "config", assets::kViewConfigFile) && human != nullptr && human->figure != nullptr;
		}
		~HumanFigureAssets() { assets::AssetRegistry::Get().clear(); }
		HumanFigureAssets(const HumanFigureAssets&) = delete;
		HumanFigureAssets& operator=(const HumanFigureAssets&) = delete;
	};

	/// What the render system needs to draw `colonist` as the Human figure, standing and facing the viewer.
	inline void drawAsHuman(ecs::World& world, ecs::EntityID colonist) {
		world.addComponent<ecs::Rotation>(colonist, ecs::Rotation{std::numbers::pi_v<float> / 2.0F});
		world.addComponent<ecs::Appearance>(colonist, ecs::Appearance{"Human", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world.addComponent<ecs::AnimationState>(colonist, ecs::AnimationState{});
		world.addComponent<ecs::Velocity>(colonist, ecs::Velocity{{0.0F, 0.0F}});
	}

} // namespace world_sim::testing
