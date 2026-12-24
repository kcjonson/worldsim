#pragma once

#include "GroundMesh.h"
#include "MeshWindow.h"

#include <glm/vec3.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace world::globe {

	// Where the points of a window are, in metres from the planet's centre, each worked out the first time it is asked for: a
	// shore asks for those beside it again with every line.
	class WindowSpots {
	  public:
		WindowSpots(const GroundMesh& mesh, const MeshWindow& ofWindow)
			: rows(mesh.rows()),
			  window(ofWindow),
			  numbers(window.size(), 0) {
			inRow.reserve(static_cast<std::size_t>(window.lastRow() - window.firstRow() + 1));
			for (std::int64_t row = window.firstRow(); row <= window.lastRow(); ++row) {
				inRow.push_back(mesh.row(row));
			}
		}

		// visit(number, spot) for points of a row, and at least for all within `reachMeters` of a spot of the ground.
		// `isAsked(number)` says which of them matter.
		template <typename IsAsked, typename Visit>
		void eachNear(std::int64_t row, const RoughSpot& near, double reachMeters, const IsAsked& isAsked, const Visit& visit) {
			const MeshWindow::Run& run = window.run(row);
			// A row bends too little to matter but close to a pole, and closest the way across it is as short.
			const double fromPole = rows.poleMeters() - std::abs(rows.northMeters(row));
			const auto aside = static_cast<std::int64_t>(std::ceil(fromPole < 50.0 * reachMeters ? 1.6 * reachMeters : reachMeters + 1.0));
			const bool isWhole = fromPole < 2.0 * reachMeters || 2 * aside + 1 >= run.points;
			const std::int64_t first =
				isWhole ? 0 : run.within(static_cast<std::int64_t>(near.turn * static_cast<double>(run.points)) - aside);
			const std::int64_t steps = isWhole ? run.count : 2 * aside + 1;
			for (std::int64_t step = 0, within = first; step < steps; ++step, ++within) {
				within = within == run.points ? 0 : within;
				const std::size_t number = run.offset + static_cast<std::size_t>(within);
				if (within < run.count && isAsked(number)) {
					visit(number, at(row, within, number));
				}
			}
		}

	  private:
		const glm::dvec3& at(std::int64_t row, std::int64_t within, std::size_t number) {
			std::uint32_t& kept = numbers[number];
			if (kept == 0) {
				spots.push_back(inRow[static_cast<std::size_t>(row - window.firstRow())].spot(window.run(row).first + within));
				kept = static_cast<std::uint32_t>(spots.size());
			}
			return spots[kept - 1];
		}

		const RowLattice&			 rows;
		const MeshWindow&			 window;
		std::vector<GroundMesh::Row> inRow;
		std::vector<std::uint32_t>	 numbers; // of the spots asked for so far, from 1
		std::vector<glm::dvec3>		 spots;
	};

} // namespace world::globe
