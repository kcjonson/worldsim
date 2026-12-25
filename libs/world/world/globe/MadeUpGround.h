#pragma once

// Ground for the tests of whatever stands on it, at any place on a planet: open land, with creeks and lakes put where a test
// wants them, before the ground is made or after.

#include "ChunkGround.h"
#include "GroundKeeper.h"
#include "GroundTestWorld.h"

#include "world/chunk/HoldKind.h"
#include "world/chunk/SurfaceFieldParams.h"

#include <globe/Frame.h>
#include <globe/Place.h>
#include <globe/WaterOutline.h>
#include <math/DeterministicMath.h>
#include <worldgen/data/Biome.h>
#include <worldgen/globe/PlanetBiomes.h>

#include <glm/vec2.hpp>

#include <cmath>
#include <cstddef>
#include <memory>
#include <mutex>
#include <span>
#include <utility>
#include <vector>

namespace world::globe::test_support {

	// A lake with a straight shore through a place.
	struct LakeArgs {
		geometry::globe::Place shore{0, 0, 0};
		double				   heading = 0.0; // radians south of east along the shore, with the lake to the left
		double				   shoreMeters = 60.0;
		double				   acrossMeters = 30.0;
	};

	inline geometry::globe::GroundPatch makeLake(const geometry::globe::Planet& planet, const LakeArgs& args) {
		constexpr double			  kStepMeters = 1.5;
		const geometry::globe::Frame  frame(planet, args.shore);
		const glm::dvec2			  ahead(foundation::det_math::cos(args.heading), foundation::det_math::sin(args.heading));
		const glm::dvec2			  left(ahead.y, -ahead.x);
		const std::vector<glm::dvec2> corners = {
			ahead * (-0.5 * args.shoreMeters),
			ahead * (0.5 * args.shoreMeters),
			ahead * (0.5 * args.shoreMeters) + left * args.acrossMeters,
			ahead * (-0.5 * args.shoreMeters) + left * args.acrossMeters,
		};
		geometry::globe::GroundPatch out{.loops = {{}}};
		for (std::size_t corner = 0; corner < corners.size(); ++corner) {
			const glm::dvec2 along = corners[(corner + 1) % corners.size()] - corners[corner];
			const int		 steps = static_cast<int>(std::ceil(glm::length(along) / kStepMeters));
			for (int step = 0; step < steps; ++step) {
				out.loops.front().push_back(frame.toPlace(corners[corner] + along * (static_cast<double>(step) / steps)));
			}
		}
		return out;
	}

	class MadeUpGround {
	  public:
		explicit MadeUpGround(
			const geometry::globe::Planet& planet,
			worldgen::Biome				   biome = worldgen::Biome::TemperateGrassland,
			std::size_t					   workers = 2
		)
			: round(planet),
			  biomes(makeUniform(planet, biome)),
			  allChunks(std::make_shared<const GroundChunks>(planet)),
			  kept(
				  {.chunks = allChunks,
				   .make = [this](ChunkName name) { return make(name); },
				   .field = defaultSurfaceFieldParams(biomes.world().params.seed),
				   .workers = workers}
			  ) {}

		const geometry::globe::Planet& planet() const { return round; }
		const GroundChunks&			   chunks() const { return *allChunks; }
		GroundKeeper&				   keeper() { return kept; }

		// Holds all within so many metres of a place, and waits until it is made.
		GroundKeeper::HoldId stand(const geometry::globe::Place& place, double meters, HoldKind kind = HoldKind::Mover) {
			const GroundKeeper::HoldId id = kept.hold({.kind = kind, .outline = {place}, .takeMeters = meters, .keepMeters = meters});
			kept.finish();
			return id;
		}

		// These change ground that is made already at an update once it is made again, or at `finish`.
		void addCreek(const RiverArgs& creek) { add(makeRiver(creek), false); }
		void addFord(const RiverArgs& creek) { add(makeRiver(creek), true); }
		void addFord(const LakeArgs& ford) { add({makeLake(round, ford)}, true); }
		void addLake(const LakeArgs& lake) { add({makeLake(round, lake)}, false); }

		// As it would be made now, whether it is held or not.
		ChunkGround make(ChunkName name) const {
			const std::shared_ptr<const Water> now = waterNow();
			return makeChunkGround({.chunks = *allChunks, .planet = biomes, .water = now->deep, .name = name, .wadedWater = now->waded});
		}

	  private:
		struct Water {
			std::vector<geometry::globe::GroundPatch> deep;
			std::vector<geometry::globe::GroundPatch> waded;
		};

		std::shared_ptr<const Water> waterNow() const {
			const std::lock_guard lock(mutex);
			return water;
		}

		void add(std::vector<geometry::globe::GroundPatch> patches, bool isWaded) {
			Water more = *waterNow();
			auto& some = isWaded ? more.waded : more.deep;
			some.insert(some.end(), patches.begin(), patches.end());
			{
				const std::lock_guard lock(mutex);
				water = std::make_shared<const Water>(std::move(more));
			}
			for (const geometry::globe::GroundPatch& patch : patches) {
				kept.remake(patch.loops.front());
			}
		}

		geometry::globe::Planet				round;
		worldgen::globe::PlanetBiomes		biomes;
		std::shared_ptr<const GroundChunks> allChunks;
		mutable std::mutex					mutex;
		std::shared_ptr<const Water>		water = std::make_shared<const Water>();
		GroundKeeper						kept; // last, so that no worker outlives what it reads
	};

} // namespace world::globe::test_support
