#include "ConstrainedDelaunay.h"

#include "../predicates/Predicates.h"
#include "CdtBuilder.h"

#include <algorithm>
#include <cassert>

namespace geometry {

	namespace {

		// Input bounds (see the header): the frame puts coordinate differences at three
		// times the input's extent, and inCircle is exact to ~2^30 mm of difference.
		[[maybe_unused]] constexpr std::int64_t kMaxAbsCoordinate = std::int64_t{1} << 61;
		[[maybe_unused]] constexpr std::int64_t kMaxExtent		   = (std::int64_t{1} << 30) / 3;

		struct FlatKind {
			using Point = Vec2i64;

			static constexpr bool kRestoresAtEnd = true;

			static Orientation orientation(const std::vector<Vec2i64>& vertices, std::uint32_t a, std::uint32_t b, std::uint32_t p) {
				return geometry::orientation(vertices[a], vertices[b], vertices[p]);
			}

			static InCircle inCircle(const std::vector<Vec2i64>& vertices, std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t p) {
				return geometry::inCircle(vertices[a], vertices[b], vertices[c], vertices[p]);
			}

			static bool sameWay(const std::vector<Vec2i64>& vertices, std::uint32_t a, std::uint32_t b, std::uint32_t p) {
				return dot(vertices[p] - vertices[a], vertices[b] - vertices[a]).sign() > 0;
			}

			static void addFrame(std::vector<Vec2i64>& vertices) {
				Vec2i64 lo = vertices.front();
				Vec2i64 hi = vertices.front();
				for (const Vec2i64& p : vertices) {
					lo = {std::min(lo.x, p.x), std::min(lo.y, p.y)};
					hi = {std::max(hi.x, p.x), std::max(hi.y, p.y)};
				}
				// The header's bounds: |coordinate| <= 2^61 keeps the extent and the frame's
				// corners inside int64, and an extent within kMaxExtent keeps inCircle exact.
				assert(lo.x >= -kMaxAbsCoordinate && lo.y >= -kMaxAbsCoordinate && hi.x <= kMaxAbsCoordinate &&
					   hi.y <= kMaxAbsCoordinate && "buildConstrainedDelaunay: coordinate outside +/-2^61");
				const std::int64_t margin = std::max({hi.x - lo.x, hi.y - lo.y, std::int64_t{1}});
				assert(margin <= kMaxExtent && "buildConstrainedDelaunay: input too wide for exact inCircle");
				vertices.push_back({lo.x - margin, lo.y - margin});
				vertices.push_back({hi.x + margin, lo.y - margin});
				vertices.push_back({hi.x + margin, hi.y + margin});
				vertices.push_back({lo.x - margin, hi.y + margin});
			}
		};

	} // namespace

	CdtWorkspace::CdtWorkspace() : store(std::make_unique<Storage>()) {}
	CdtWorkspace::~CdtWorkspace()									  = default;
	CdtWorkspace::CdtWorkspace(CdtWorkspace&& other) noexcept			  = default;
	CdtWorkspace& CdtWorkspace::operator=(CdtWorkspace&& other) noexcept = default;

	ConstrainedDelaunay buildConstrainedDelaunay(
		const std::vector<Vec2i64>& vertices, const std::vector<std::array<std::uint32_t, 2>>& constraints) {
		CdtWorkspace		workspace;
		ConstrainedDelaunay out;
		buildConstrainedDelaunay(vertices, constraints, workspace, out);
		return out;
	}

	void buildConstrainedDelaunay(const std::vector<Vec2i64>& vertices, const std::vector<std::array<std::uint32_t, 2>>& constraints,
								  CdtWorkspace& workspace, ConstrainedDelaunay& out) {
		cdt::triangulate(FlatKind{}, vertices, constraints, workspace, out);
	}

} // namespace geometry
