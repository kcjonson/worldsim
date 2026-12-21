#pragma once

#include "PlacedNothing.test.h"

#include <ecs/LandingPoints.test.h>
#include <world/chunk/ChunkManager.h>
#include <world/chunk/SyntheticWorldSampler.h>

#include <memory>

namespace ecs::testing {

	/// The ready all-land chunk region round the origin, radius 2, for a NavigationSystem to mesh. Generated once per
	/// process and shared by every test that wires it: a NavigationSystem writes nothing in it.
	inline world::ChunkManager* openLandChunks() {
		static const std::unique_ptr<world::ChunkManager> chunks = [] {
			auto manager = std::make_unique<world::ChunkManager>(std::make_unique<world::SyntheticWorldSampler>(7U, world::SyntheticMap{}));
			manager->setLoadRadius(2);
			manager->setUnloadRadius(4);
			manager->update(ecs::test::kLanding);
			manager->finishPendingGeneration();
			placeEveryChunk(*manager);
			return manager;
		}();
		return chunks.get();
	}

} // namespace ecs::testing
