#include "MeshTriangle.h"

#include <algorithm>
#include <cmath>

namespace world::globe {

	MeshTriangle meshTriangleAt(const GroundMesh& mesh, const glm::dvec3& direction) {
		const RowLattice&		  rows = mesh.rows();
		const RoughSpot			  spot = roughSpot(rows.radiusMeters(), direction);
		const RowLattice::Between between = rows.rowsRound(spot.northMeters);
		const double			  share = between.share;
		const std::int64_t		  southPoints = rows.pointsIn(between.row);
		const std::int64_t		  northPoints = rows.pointsIn(between.row + 1);

		// Every way leads to a pole's one point.
		const auto spreadOf = [](std::int64_t points) {
			return points == 1 ? 1.0e-3 : static_cast<double>(points);
		};
		const double southSpread = spreadOf(southPoints);
		const double northSpread = spreadOf(northPoints);
		const double southColumn = southPoints == 1 ? 0.0 : spot.turn * southSpread;
		const double northColumn = northPoints == 1 ? 0.0 : spot.turn * northSpread;
		const auto	 eastOf = [&](std::int64_t south, std::int64_t north) {
			  return (1.0 - share) * (southColumn - static_cast<double>(south)) * northSpread +
					 share * (northColumn - static_cast<double>(north)) * southSpread;
		};

		// The points nearest any one meridian are joined. From the pair at this one, on to the triangle with the spot in it.
		auto			   south = static_cast<std::int64_t>(std::floor(southColumn + 0.5));
		auto			   north = static_cast<std::int64_t>(std::floor(northColumn + 0.5));
		const std::int64_t way = eastOf(south, north) >= 0.0 ? 1 : -1;
		bool			   isSouthern = true;
		constexpr int	   kFurthest = 3;
		for (int i = 0; i < kFurthest; ++i) {
			if (northPoints == 1 || southPoints == 1) {
				isSouthern = northPoints == 1;
			} else {
				isSouthern = way > 0 ? GroundMesh::southStepsFirst(southPoints, south, northPoints, north)
									 : !GroundMesh::southStepsFirst(southPoints, south - 1, northPoints, north - 1);
			}
			const std::int64_t nextSouth = south + (isSouthern ? way : 0);
			const std::int64_t nextNorth = north + (isSouthern ? 0 : way);
			if (static_cast<double>(way) * eastOf(nextSouth, nextNorth) <= 0.0 || i + 1 == kFurthest) {
				break;
			}
			south = nextSouth;
			north = nextNorth;
		}

		// Two of its points are in one row, the first and the next, and the third in the other.
		const double southOver = (1.0 - share) * (southColumn - static_cast<double>(south));
		const double northOver = share * (northColumn - static_cast<double>(north));
		const double over =
			isSouthern ? southOver + northOver * southSpread / northSpread : northOver + southOver * northSpread / southSpread;
		const double along = static_cast<double>(way) * over;
		const double inRow = isSouthern ? 1.0 - share : share;

		MeshTriangle	out;
		const MeshPoint southPoint{.row = between.row, .index = south};
		const MeshPoint northPoint{.row = between.row + 1, .index = north};
		out.points = {isSouthern ? southPoint : northPoint, isSouthern ? southPoint : northPoint, isSouthern ? northPoint : southPoint};
		out.points[1].index += way;
		out.weights = {std::max(inRow - along, 0.0), std::max(along, 0.0), 1.0 - inRow};
		const double sum = out.weights[0] + out.weights[1] + out.weights[2];
		for (double& weight : out.weights) {
			weight /= sum;
		}
		return out;
	}

	MeshPoint nearestMeshPoint(const GroundMesh& mesh, const glm::dvec3& direction) {
		const MeshTriangle triangle = meshTriangleAt(mesh, direction);
		const auto		   nearest = std::ranges::max_element(triangle.weights) - triangle.weights.begin();
		return triangle.points[static_cast<std::size_t>(nearest)];
	}

} // namespace world::globe
