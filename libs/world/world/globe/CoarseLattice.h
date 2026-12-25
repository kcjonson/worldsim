#pragma once

#include "GroundMesh.h"
#include "MeshWindow.h"
#include "RowLattice.h"

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace world::globe {

	// The points of a wider lattice round a window of the mesh. What changes slowly is worked out at these and blended
	// between them. A point's value has to come from the point alone, as neighbours each work out the ones they share.
	class CoarseLattice {
	  public:
		CoarseLattice(const GroundMesh& mesh, const MeshWindow& around, double spacingMeters);

		std::size_t size() const { return points.size(); }

		// visit(northMeters, turn, number), row by row, and west to east but for the step over longitude 0.
		template <typename Visit>
		void each(const Visit& visit) const {
			for (std::int64_t row = points.firstRow(); row <= points.lastRow(); ++row) {
				const MeshWindow::Run& run = points.run(row);
				const double		   north = lattice.northMeters(row);
				for (std::int64_t i = 0; i < run.count; ++i) {
					const std::int64_t index = (run.first + i) % run.points;
					visit(north, static_cast<double>(index) / static_cast<double>(run.points), run.offset + static_cast<std::size_t>(i));
				}
			}
		}

		struct Blend {
			std::array<std::size_t, 4> number{};
			std::array<float, 4>	   weight{};

			float of(const std::vector<float>& values) const {
				return values[number[0]] * weight[0] + values[number[1]] * weight[1] + values[number[2]] * weight[2] +
					   values[number[3]] * weight[3];
			}
		};

		// Reads places along one circle, cheapest in order.
		class Reader {
		  public:
			Blend at(double turn);

			// at(turn).of(values) for a run of places, in less time.
			void read(std::span<const double> turns, const std::vector<float>& values, std::span<float> out) const;

		  private:
			friend class CoarseLattice;
			std::array<const MeshWindow::Run*, 2> runs{};
			std::array<std::int64_t, 2>			  cells{-1, -1};
			std::array<std::size_t, 4>			  numbers{};
			float								  share = 0.0F;
		};
		Reader reader(double northMeters) const;

	  private:
		RowLattice lattice;
		MeshWindow points;
	};

} // namespace world::globe
