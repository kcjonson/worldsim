#pragma once

#include "MeshWindow.h"

#include "world/Biome.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace world::globe {

	// The biome at each point of a window. A row goes through few of them, so only where they change is kept.
	class PointBiomes {
	  public:
		// `biomes` has one for each point of `window`, or one for all of them. `kept` lies in `window`.
		PointBiomes(const MeshWindow& window, const MeshWindow& kept, const std::vector<Biome>& biomes);

		bool  has(const MeshPoint& point) const { return points.has(point); }
		Biome at(const MeshPoint& point) const; // of a point it has

		// Whether all its points have the same.
		bool  isOne() const { return rowStarts.empty(); }
		Biome first() const { return steps.front().biome; }

		std::size_t bytes() const;

		bool operator==(const PointBiomes& other) const { return rowStarts == other.rowStarts && steps == other.steps; }

	  private:
		// From this point of its row's run on.
		struct Step {
			std::uint16_t from = 0; // a chunk is far less than 65,536 points wide
			Biome		  biome = Biome::Ocean;

			bool operator==(const Step&) const = default;
		};

		MeshWindow				   points;
		std::vector<std::uint32_t> rowStarts; // in `steps`, and its end. Empty when there is one step for all.
		std::vector<Step>		   steps;
	};

} // namespace world::globe
