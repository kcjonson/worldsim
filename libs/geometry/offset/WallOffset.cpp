#include "WallOffset.h"

#include "../predicates/Predicates.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace geometry {

	namespace {

		// Left normal of a direction vector under CCW = positive area (the core's
		// convention): rotate (dx, dy) by +90 degrees -> (-dy, dx).
		Vec2i64 leftNormalUnscaled(const Vec2i64& dir) {
			return {-dir.y, dir.x};
		}

		double length(const Vec2i64& v) {
			return std::sqrt(static_cast<double>(v.x) * static_cast<double>(v.x) +
							 static_cast<double>(v.y) * static_cast<double>(v.y));
		}

		Vec2i64 roundVec(double x, double y) {
			return {std::llround(x), std::llround(y)};
		}

		// Point `vertex` offset by `signedHalf` mm along the left normal of `dir`,
		// rounded to the nearest mm. Positive signedHalf is the left side.
		Vec2i64 offsetPoint(const Vec2i64& vertex, const Vec2i64& dir, double signedHalf) {
			const double len = length(dir);
			if (len == 0.0) {
				return vertex;
			}
			const Vec2i64 n = leftNormalUnscaled(dir);
			const double  s = signedHalf / len;
			return roundVec(static_cast<double>(vertex.x) + static_cast<double>(n.x) * s,
							static_cast<double>(vertex.y) + static_cast<double>(n.y) * s);
		}

		// Point `from` moved `dist` mm along the unit direction of `dir`, rounded.
		Vec2i64 advance(const Vec2i64& from, const Vec2i64& dir, double dist) {
			const double len = length(dir);
			if (len == 0.0) {
				return from;
			}
			const double s = dist / len;
			return roundVec(static_cast<double>(from.x) + static_cast<double>(dir.x) * s,
							static_cast<double>(from.y) + static_cast<double>(dir.y) * s);
		}

		// Intersect two lines, each given by a point and a direction. Returns the
		// parameter t along (p0, d0) of the intersection, or false when the
		// directions are parallel. The denominator (cross of the two directions)
		// and the numerator are both the exact 128-bit cross products, so the
		// parallel test is exact: a true non-zero determinant can never round to
		// zero and misclassify the lines. Only the final t = num/denom ratio is
		// taken in double, the one inexact step the caller then rounds to the mm
		// grid (consistent with the module's rounding policy in the header).
		bool lineIntersectParam(const Vec2i64& p0, const Vec2i64& d0, const Vec2i64& p1, const Vec2i64& d1, double& t) {
			const Int128 denom = cross(d0, d1);
			if (denom.sign() == 0) {
				return false;
			}
			const Vec2i64 w		= p1 - p0;
			const Int128  numer = cross(w, d1);
			t					= numer.toDouble() / denom.toDouble();
			return true;
		}

	} // namespace

	Ring band(const Vec2i64& a, const Vec2i64& b, std::int64_t halfThicknessMm) {
		const Vec2i64 dir = b - a;
		const double  h	  = static_cast<double>(halfThicknessMm);

		// Left/right corners at each centerline endpoint. The offset h*n/|dir| is
		// generally non-integer; rounding here is the single inexact step (see
		// header). Walk a-left, b-left, b-right, a-right then orient CCW.
		const Vec2i64 aLeft	 = offsetPoint(a, dir, h);
		const Vec2i64 bLeft	 = offsetPoint(b, dir, h);
		const Vec2i64 bRight = offsetPoint(b, dir, -h);
		const Vec2i64 aRight = offsetPoint(a, dir, -h);

		Ring ring = {aLeft, bLeft, bRight, aRight};
		ensureCounterClockwise(ring);
		return ring;
	}

	bool trimmedBand(const Vec2i64& a, const Vec2i64& b, std::int64_t halfThicknessMm, std::int64_t trimAtA,
					 std::int64_t trimAtB, Ring& out) {
		const Vec2i64 dir = b - a;
		const double  len = length(dir);
		if (len == 0.0) {
			return false;
		}
		if (static_cast<double>(trimAtA) + static_cast<double>(trimAtB) >= len) {
			return false; // cutbacks meet or cross: the band would vanish or invert
		}

		const Vec2i64 a2 = advance(a, dir, static_cast<double>(trimAtA));
		const Vec2i64 b2 = advance(b, -dir, static_cast<double>(trimAtB));
		const double  h	 = static_cast<double>(halfThicknessMm);

		const Vec2i64 aLeft	 = offsetPoint(a2, dir, h);
		const Vec2i64 bLeft	 = offsetPoint(b2, dir, h);
		const Vec2i64 bRight = offsetPoint(b2, dir, -h);
		const Vec2i64 aRight = offsetPoint(a2, dir, -h);

		out = {aLeft, bLeft, bRight, aRight};
		ensureCounterClockwise(out);
		return true;
	}

	namespace {

		// An incident of a junction resolved again because a band failed: whether
		// it is that band, and half its length.
		struct RetryIncident {
			bool   bandFailed = false;
			double halfLength = 0.0;
		};

		// The retry steps a wedge only where its two walls are within this bend of straight, as a tangent: 4 / 11
		// is tan(19.98 degrees). A short wall joining another thickness at one end fails within about 9 degrees of
		// straight, and a 500 mm wall (the shortest legal) with such a join at both ends up to about 18.5; past 20
		// a wall of that length resolves as a miter without the retry. Corners stay far outside, a step is the
		// wrong shape there.
		constexpr std::int64_t kRetryBendTangentNumerator	= 4;
		constexpr std::int64_t kRetryBendTangentDenominator = 11;

		// Exactly: |cross| / -dot <= the tangent, which also requires the two to point more than 90 degrees apart.
		bool withinRetryBend(const Vec2i64& dirL, const Vec2i64& dirR) {
			Int128 bend = cross(dirL * kRetryBendTangentDenominator, dirR);
			if (bend.sign() < 0) {
				bend = -bend;
			}
			return bend <= -dot(dirL * kRetryBendTangentNumerator, dirR);
		}

		// Where a step's thin face meets the cap's line behind the thin corner, or never, walking the corner on
		// moves it no nearer clearing; it is walked only this far, for rounding, before the band is given up.
		constexpr std::int64_t kStepRoundingWalkMm = 4;

	// resolveJunction, where `retry` (one entry per incident, or empty for
	// resolveJunction itself) joins as a step every wedge within the retry bend
	// of straight beside a failed band whose miter would take half of either of
	// its bands or more, and both wedges of such a degree-2 join.
	JunctionResolution resolveJunctionStepping(const Vec2i64& vertex, const std::vector<IncidentSegment>& incidents,
											   double miterLimit, const std::vector<RetryIncident>& retry) {
		JunctionResolution result;

		const std::size_t degree = incidents.size();
		for (const IncidentSegment& s : incidents) {
			if (s.direction == vertex) {
				result.status = OffsetStatus::ZeroLengthSegment;
				return result;
			}
		}

		// Degree 1: free end. The band's own flat cap is the boundary; nothing to
		// trim, no polygon. Degree 0 is meaningless but harmless (empty result).
		if (degree <= 1) {
			for (const IncidentSegment& s : incidents) {
				result.trims.push_back({s.index, 0});
			}
			return result;
		}

		// Sort incidents CCW by outgoing angle. Wedges are between CCW-adjacent
		// pairs; each wedge's apex is where the two facing band edges meet. The
		// order uses the exact angleLess comparator (no atan2, deterministic);
		// two incidents with the exact same outgoing direction tie-break on the
		// local index so the order is a strict total order regardless of input
		// permutation.
		std::vector<std::size_t> order(degree);
		for (std::size_t i = 0; i < degree; ++i) {
			order[i] = i;
		}
		std::sort(order.begin(), order.end(), [&](std::size_t l, std::size_t r) {
			const Vec2i64 dl = incidents[l].direction - vertex;
			const Vec2i64 dr = incidents[r].direction - vertex;
			if (angleLess(dl, dr)) {
				return true;
			}
			if (angleLess(dr, dl)) {
				return false;
			}
			return l < r; // identical direction: deterministic tie-break by index
		});

		std::vector<std::int64_t> trimByLocal(degree, 0);

		// Per CCW-adjacent wedge (i -> i+1, wrapping), the apex is the intersection
		// of segment i's LEFT band edge and segment (i+1)'s RIGHT band edge. The
		// trim each segment needs is the projection of (apex - vertex) onto its own
		// outgoing direction; a segment takes the max over its two wedges so both
		// are cleared. Apexes are kept to weld into the junction polygon later.
		struct WedgeApex {
			Vec2i64 point;
			bool	beveled = false; // miter exceeded the limit -> squared off
		};
		std::vector<WedgeApex> apex(degree);
		std::vector<std::size_t> steps; // wedges joined as a near-straight step
		// A face point at the vertex that a step's edge runs from or through, on
		// the thin or the thick band's face toward the step.
		struct StepPoint {
			Vec2i64		point;
			std::size_t thin;
			std::size_t thick;
			double		thinFace;
			double		thickFace;
			bool		onThick;
			bool		thickIsLeft;
		};
		std::vector<StepPoint> stepPoints;

		for (std::size_t k = 0; k < degree; ++k) {
			const std::size_t li = order[k];
			const std::size_t ri = order[(k + 1) % degree];

			const IncidentSegment& segL = incidents[li];
			const IncidentSegment& segR = incidents[ri];
			const Vec2i64		   dirL = segL.direction - vertex;
			const Vec2i64		   dirR = segR.direction - vertex;
			const double		   hL	= static_cast<double>(segL.halfThicknessMm);
			const double		   hR	= static_cast<double>(segR.halfThicknessMm);

			// Left edge of segL: passes through vertex + leftOffset(dirL, hL).
			// Right edge of segR: passes through vertex - leftOffset(dirR, hR).
			const Vec2i64 pL = offsetPoint(vertex, dirL, hL);
			const Vec2i64 pR = offsetPoint(vertex, dirR, -hR);

			double tParam = 0.0;
			Vec2i64 apexPoint;
			bool	beveled = false;

			if (lineIntersectParam(pL, dirL, pR, dirR, tParam)) {
				apexPoint = roundVec(static_cast<double>(pL.x) + tParam * static_cast<double>(dirL.x),
									 static_cast<double>(pL.y) + tParam * static_cast<double>(dirL.y));
				// Miter length = distance from vertex to apex; cap it.
				const double miterLen	= length(apexPoint - vertex);
				const double maxHalf	= std::max(hL, hR);
				const double miterBound = miterLimit * maxHalf;
				if (maxHalf > 0.0 && miterLen > miterBound) {
					beveled = true;
				}
			} else {
				// Parallel facing edges (straight 180-deg continuation): no apex.
				// Leave apex at the band-corner level; trims stay 0 for this wedge.
				beveled	  = false;
				apexPoint = vertex; // sentinel; not used when both trims stay 0
				apex[k]	  = {apexPoint, false};
				continue;
			}

			// A near-straight join of two thicknesses is a step, not a miter. Off
			// straight by angle d the faces meet sqrt(hL^2 + hR^2 - 2 hL hR cos d) /
			// sin d from the vertex: about h with equal halves, but with unequal ones
			// it grows without bound as d shrinks, and the trims to that apex overrun
			// the segments a few degrees off straight (exactly straight has no apex
			// and is a step already). The cut is the miter bound itself, on the same
			// rounded apex the bevel test uses: a wedge whose apex is inside it is
			// mitered as before, one past it would put the trimmed corners past the
			// bound every other junction vertex keeps. Bands pointing within 90
			// degrees of each other never qualify. At legal corners (30 degrees and
			// up) that leaves a near-straight pair of different thicknesses, within
			// about 7.2 degrees of straight for halves 75/150, 4.8 for 100/150 and
			// 3.6 for 75/100, and an equal pair a hair off straight, whose faces
			// nearly coincide so that rounding their offsets throws the apex far off.
			// Right at the cut the two wedges of a degree-2 join can decide
			// differently; either way the shape is valid.
			//
			// The cutback each segment needs is the projection of this wedge's apex
			// onto its outgoing direction: that is how far the inner faces overlap,
			// and it is the same whether the wedge is mitered or beveled. Beveling
			// only changes the OUTER fill (the far apex is dropped and the two
			// corners are joined by a straight edge), not the trim. A negative
			// projection means the apex is on the far side of the vertex (the outer,
			// reflex wedge) and contributes no trim.
			auto projOnto = [&](const Vec2i64& dir) -> std::int64_t {
				const double len = length(dir);
				if (len == 0.0) {
					return 0;
				}
				const double proj = (static_cast<double>(apexPoint.x - vertex.x) * static_cast<double>(dir.x) +
									 static_cast<double>(apexPoint.y - vertex.y) * static_cast<double>(dir.y)) /
									len;
				return proj > 0.0 ? std::llround(proj) : 0;
			};
			const std::int64_t trimL = projOnto(dirL);
			const std::int64_t trimR = projOnto(dirR);

			// Just inside the cut, the miter's trims can outrun a short wall;
			// resolveWallBands then asks for the step in its place, near straight only.
			const bool stepAsked = !retry.empty() && (retry[li].bandFailed || retry[ri].bandFailed) && withinRetryBend(dirL, dirR) &&
								   (degree == 2 || static_cast<double>(trimL) >= retry[li].halfLength ||
									static_cast<double>(trimR) >= retry[ri].halfLength);
			if ((beveled || stepAsked) && dot(dirL, dirR).sign() < 0) {
				apex[k] = {vertex, false};
				steps.push_back(k);
				continue;
			}

			apex[k]			= {apexPoint, beveled};
			trimByLocal[li] = std::max(trimByLocal[li], trimL);
			trimByLocal[ri] = std::max(trimByLocal[ri], trimR);
		}

		// A step has no apex and asks no trim of its own, like a parallel wedge. It
		// leaves the thicker band's cap where the other wedges put it and cuts the
		// thinner band (of an equal pair, the one whose right face borders the
		// step) back only until its corner facing the step is strictly in
		// front of that cap's line (exact side test on the rounded points, so the
		// two never overlap, and the corner never sits on the polygon's edge along
		// the cap). The polygon closes the step with a straight edge from that corner
		// out to the thicker band's corner.
		//
		// That edge alone can miss either way. Where another wedge has cut the
		// thicker band back, its cap corner sits well along its face, and the edge
		// from the thin corner cuts a triangle out of the thicker wall's footprint;
		// the thicker face's point at the vertex goes into the polygon to cover it
		// (at the cost of a little polygon outside the walls). Where the thicker
		// band is uncut, the edge from the cut-back thin corner leaves a sliver past
		// the thin face, so the edge starts from the thin face's point at the
		// vertex instead, but only where that point is already clear of the cap: on
		// the other side it would lie over the thicker band.
		for (const std::size_t k : steps) {
			const std::size_t left		 = order[k];
			const std::size_t right		 = order[(k + 1) % degree];
			const bool		  leftIsThin = incidents[left].halfThicknessMm < incidents[right].halfThicknessMm;
			const std::size_t thin		 = leftIsThin ? left : right;
			const std::size_t thick		 = leftIsThin ? right : left;
			const double	  thinFace	 = static_cast<double>(incidents[thin].halfThicknessMm) * (leftIsThin ? 1.0 : -1.0);
			const double	  thickHalf	 = static_cast<double>(incidents[thick].halfThicknessMm);
			const Vec2i64	  thinDir	 = incidents[thin].direction - vertex;
			const Vec2i64	  thickDir	 = incidents[thick].direction - vertex;

			const Vec2i64 thickBase = advance(vertex, thickDir, static_cast<double>(trimByLocal[thick]));
			const Vec2i64 capRight	= offsetPoint(thickBase, thickDir, -thickHalf);
			const Vec2i64 capEdge	= offsetPoint(thickBase, thickDir, thickHalf) - capRight;
			const int	  thickSide = cross(capEdge, thickDir).sign();
			auto		  clearOfCap = [&](std::int64_t trim) {
				 const Vec2i64 corner = offsetPoint(advance(vertex, thinDir, static_cast<double>(trim)), thinDir, thinFace);
				 return cross(capEdge, corner - capRight).sign() == -thickSide;
			};

			const double thickFace = leftIsThin ? -thickHalf : thickHalf;
			if (trimByLocal[thick] > 0) {
				stepPoints.push_back({offsetPoint(vertex, thickDir, thickFace), thin, thick, thinFace, thickFace, true, !leftIsThin});
			} else if (clearOfCap(0)) {
				stepPoints.push_back({offsetPoint(vertex, thinDir, thinFace), thin, thick, thinFace, thickFace, false, !leftIsThin});
			}

			std::int64_t trim = trimByLocal[thin];
			if (clearOfCap(trim)) {
				continue;
			}
			// The cap's line runs between two rounded points, so it can lean off square by more than the
			// two bands lean off 90 degrees apart; the corner then runs along it or toward it and never
			// clears. Past the lines' crossing it clears within rounding; with no crossing ahead it never does,
			// and the trim goes straight to the thin segment's length, where its band is gone and the graph is
			// rejected.
			const std::int64_t segmentLength = static_cast<std::int64_t>(std::ceil(length(thinDir)));
			std::int64_t	   walkEnd		 = std::min(segmentLength, trim + kStepRoundingWalkMm);
			double			   tParam		 = 0.0;
			if (lineIntersectParam(offsetPoint(vertex, thinDir, thinFace), thinDir, capRight, capEdge, tParam)) {
				const double crossing = std::ceil(tParam * length(thinDir));
				if (crossing > static_cast<double>(trim)) {
					trim	= static_cast<std::int64_t>(std::min(crossing, static_cast<double>(segmentLength)));
					walkEnd = segmentLength;
				}
			}
			while (trim < walkEnd && !clearOfCap(trim)) {
				++trim;
			}
			trimByLocal[thin] = clearOfCap(trim) ? trim : segmentLength;
		}

		// Degree-2 straight continuation: both trims zero and the single real wedge
		// had no apex (parallel edges). No junction polygon needed; bands abut.
		bool anyTrim = false;
		for (std::int64_t t : trimByLocal) {
			anyTrim = anyTrim || (t > 0);
		}
		if (degree == 2 && !anyTrim) {
			for (std::size_t i = 0; i < degree; ++i) {
				result.trims.push_back({incidents[i].index, 0});
			}
			return result; // empty polygon
		}

		// Build the junction polygon as a star polygon about `vertex`. The fill
		// region is visible from the junction vertex (every band emanates from it),
		// so its boundary points sorted by angle around the vertex form a simple
		// ring. Boundary points are each segment's two EXACT trimmed near-corners
		// (the same rounded points the trimmed bands use, so shared edges coincide
		// verbatim) plus each non-beveled wedge apex (the outer/inner miter point).
		// Beveled wedges contribute no apex: the straight edge between the two
		// neighboring corners is the squared-off bevel.
		std::vector<Vec2i64> pts;
		pts.reserve(degree * 3);
		for (std::size_t k = 0; k < degree; ++k) {
			const std::size_t	   localIdx = order[k];
			const IncidentSegment& seg		= incidents[localIdx];
			const Vec2i64		   dir		= seg.direction - vertex;
			const double		   h		= static_cast<double>(seg.halfThicknessMm);
			const std::int64_t	   trim		= trimByLocal[localIdx];

			const Vec2i64 base	= advance(vertex, dir, static_cast<double>(trim));
			pts.push_back(offsetPoint(base, dir, -h));
			pts.push_back(offsetPoint(base, dir, h));

			const WedgeApex& w = apex[k];
			if (!w.beveled && !(w.point == vertex)) {
				pts.push_back(w.point);
			}
		}
		for (const StepPoint& step : stepPoints) {
			pts.push_back(step.point);
		}

		// Order boundary points CCW about the vertex with the exact angleLess
		// comparator (no atan2, deterministic). Points sharing a ray from the
		// vertex (equal angle) tie-break on exact squared distance then on the
		// point itself, so the comparator is a strict total order: std::sort then
		// never permutes collinear points unpredictably or yields a degenerate,
		// self-touching star. Duplicate points compare equal and are collapsed by
		// the dedup pass below.
		std::sort(pts.begin(), pts.end(), [&](const Vec2i64& l, const Vec2i64& r) {
			const Vec2i64 dl = l - vertex;
			const Vec2i64 dr = r - vertex;
			if (angleLess(dl, dr)) {
				return true;
			}
			if (angleLess(dr, dl)) {
				return false;
			}
			const Int128 distL = dot(dl, dl);
			const Int128 distR = dot(dr, dr);
			if (distL != distR) {
				return distL < distR;
			}
			return l < r; // exact lexicographic final tiebreak
		});
		Ring poly;
		poly.reserve(pts.size());
		for (const Vec2i64& p : pts) {
			if (poly.empty() || !(poly.back() == p)) {
				poly.push_back(p);
			}
		}
		if (poly.size() >= 2 && poly.front() == poly.back()) {
			poly.pop_back();
		}

		// A step's point on one band's face and the other band's corner beside it
		// can round onto one ray from the vertex, where the sort puts the nearer
		// first. Walking counter-clockwise the polygon has to reach the left
		// band's side of the step first, or it doubles back through itself.
		for (const StepPoint& step : stepPoints) {
			auto cornerOf = [&](std::size_t local, double face) {
				const Vec2i64 dir = incidents[local].direction - vertex;
				return offsetPoint(advance(vertex, dir, static_cast<double>(trimByLocal[local])), dir, face);
			};
			const Vec2i64	  thickPoint = step.onThick ? step.point : cornerOf(step.thick, step.thickFace);
			const Vec2i64	  thinPoint	 = step.onThick ? cornerOf(step.thin, step.thinFace) : step.point;
			const auto		  thickAt	 = std::find(poly.begin(), poly.end(), thickPoint);
			const auto		  thinAt	 = std::find(poly.begin(), poly.end(), thinPoint);
			const std::size_t n			 = poly.size();
			if (thickAt == poly.end() || thinAt == poly.end() || thickAt == thinAt ||
				cross(thickPoint - vertex, thinPoint - vertex).sign() != 0 || dot(thickPoint - vertex, thinPoint - vertex).sign() <= 0) {
				continue;
			}
			const std::size_t first	 = static_cast<std::size_t>((step.thickIsLeft ? thinAt : thickAt) - poly.begin());
			const std::size_t second = static_cast<std::size_t>((step.thickIsLeft ? thickAt : thinAt) - poly.begin());
			if ((first + 1) % n == second) {
				std::swap(poly[first], poly[second]);
			}
		}

		result.polygon = poly;
		for (std::size_t i = 0; i < degree; ++i) {
			result.trims.push_back({incidents[i].index, trimByLocal[i]});
		}
		return result;
	}

	} // namespace

	JunctionResolution resolveJunction(const Vec2i64& vertex, const std::vector<IncidentSegment>& incidents,
									   double miterLimit) {
		return resolveJunctionStepping(vertex, incidents, miterLimit, {});
	}

	void simplifyRing(Ring& ring, std::int64_t epsilonMm) {
		std::vector<std::uint8_t> pinned(ring.size(), 0);
		simplifyRing(ring, epsilonMm, pinned);
	}

	namespace {

		// Squared distance from p to segment [a, b], in double: only ranks
		// candidates, never decides a threshold (withinDistanceOfSegment does that
		// exactly), so rounding cannot change which vertices survive the tolerance.
		double rankDistance(const Vec2i64& p, const Vec2i64& a, const Vec2i64& b) {
			const double abx = static_cast<double>(b.x - a.x);
			const double aby = static_cast<double>(b.y - a.y);
			const double apx = static_cast<double>(p.x - a.x);
			const double apy = static_cast<double>(p.y - a.y);
			const double len = abx * abx + aby * aby;
			const double t	 = len > 0.0 ? std::clamp((apx * abx + apy * aby) / len, 0.0, 1.0) : 0.0;
			const double dx	 = apx - abx * t;
			const double dy	 = apy - aby * t;
			return dx * dx + dy * dy;
		}

	} // namespace

	void simplifyRing(Ring& ring, std::int64_t epsilonMm, std::vector<std::uint8_t>& pinned) {
		assert(pinned.size() == ring.size());
		const std::size_t n = ring.size();
		if (n <= 3) {
			return;
		}

		// Runs between consecutive anchors: every pinned vertex, and with fewer than
		// two pins also the vertex farthest from the first anchor, so every run has
		// two distinct ends. Each run is simplified on its own, so its result
		// depends only on the run, never on the ring's start vertex.
		std::vector<std::size_t> anchors;
		for (std::size_t i = 0; i < n; ++i) {
			if (pinned[i] != 0) {
				anchors.push_back(i);
			}
		}
		if (anchors.size() < 2) {
			const std::size_t from	   = anchors.empty() ? 0 : anchors.front();
			std::size_t		  farthest = from;
			Int128			  best(0);
			for (std::size_t i = 0; i < n; ++i) {
				const Vec2i64 d = ring[i] - ring[from];
				if (dot(d, d) > best) {
					best	 = dot(d, d);
					farthest = i;
				}
			}
			if (farthest == from) {
				return; // every vertex coincides
			}
			anchors = {std::min(from, farthest), std::max(from, farthest)};
		}

		// Douglas-Peucker per run: a span keeps its interior only where some vertex
		// lies farther than epsilon from the span's chord (exact test), splitting at
		// the farthest one. Every removed vertex therefore lies within epsilon of
		// the kept polyline, so the error never accumulates along a gentle curve.
		std::vector<std::uint8_t>							keep(n, 0);
		std::vector<std::pair<std::size_t, std::size_t>> spans; // (first vertex, edge count)
		for (std::size_t r = 0; r < anchors.size(); ++r) {
			keep[anchors[r]] = 1;
			spans.emplace_back(anchors[r], (anchors[(r + 1) % anchors.size()] + n - anchors[r]) % n);
		}
		while (!spans.empty()) {
			const auto [first, edges] = spans.back();
			spans.pop_back();
			if (edges < 2) {
				continue;
			}
			const Vec2i64& a		= ring[first];
			const Vec2i64& b		= ring[(first + edges) % n];
			bool		   within	= true;
			std::size_t	   split	= 1;
			double		   farthest = -1.0;
			for (std::size_t k = 1; k < edges; ++k) {
				const Vec2i64& v = ring[(first + k) % n];
				within			 = within && withinDistanceOfSegment(v, a, b, epsilonMm);
				const double d	 = rankDistance(v, a, b);
				if (d > farthest) {
					farthest = d;
					split	 = k;
				}
			}
			if (within) {
				continue;
			}
			keep[(first + split) % n] = 1;
			spans.emplace_back(first, split);
			spans.emplace_back((first + split) % n, edges - split);
		}

		std::size_t kept = 0;
		for (const std::uint8_t k : keep) {
			kept += k;
		}

		// An anchor added only to split the ring (not pinned) may go too, under the
		// same tolerance: when every vertex between its kept neighbors lies within
		// epsilon of their chord.
		for (const std::size_t c : anchors) {
			if (pinned[c] != 0 || kept <= 3) {
				continue;
			}
			std::size_t p = (c + n - 1) % n;
			while (keep[p] == 0) {
				p = (p + n - 1) % n;
			}
			std::size_t q = (c + 1) % n;
			while (keep[q] == 0) {
				q = (q + 1) % n;
			}
			bool within = true;
			for (std::size_t i = (p + 1) % n; i != q && within; i = (i + 1) % n) {
				within = withinDistanceOfSegment(ring[i], ring[p], ring[q], epsilonMm);
			}
			if (within) {
				keep[c] = 0;
				--kept;
			}
		}

		// Never below a triangle: restore the vertex farthest from the first span's
		// chord until there are three.
		while (kept < 3) {
			const Vec2i64& a		= ring[anchors[0]];
			const Vec2i64& b		= ring[anchors[1]];
			std::size_t	   restore	= n;
			double		   farthest = -1.0;
			for (std::size_t i = 0; i < n; ++i) {
				const double d = rankDistance(ring[i], a, b);
				if (keep[i] == 0 && d > farthest) {
					farthest = d;
					restore	 = i;
				}
			}
			keep[restore] = 1;
			++kept;
		}

		Ring					  out(kept);
		std::vector<std::uint8_t> outPinned(kept);
		std::size_t				  w = 0;
		for (std::size_t i = 0; i < n; ++i) {
			if (keep[i] != 0) {
				out[w]		 = ring[i];
				outPinned[w] = pinned[i];
				++w;
			}
		}
		ring   = std::move(out);
		pinned = std::move(outPinned);
	}

	namespace {

		// Validate a produced ring: at least a triangle, simple, non-zero area, and
		// orient CCW. Returns the failing status or Ok.
		OffsetStatus validateAndOrient(Ring& ring) {
			if (ring.size() < 3) {
				return OffsetStatus::DegenerateRing;
			}
			if (signedAreaDoubled(ring).sign() == 0) {
				return OffsetStatus::DegenerateRing;
			}
			ensureCounterClockwise(ring);
			if (!isSimple(ring).pass) {
				return OffsetStatus::NonSimpleRing;
			}
			return OffsetStatus::Ok;
		}

		// How far apart two rings meeting at a junction may put what is one point,
		// or a point on the other's edge. Shared edges coincide exactly except where
		// simplification dropped a band corner from a junction polygon (it stays
		// within kDefaultSimplifyEpsMm of the kept edge), a thinner band's cap lies
		// along a thicker one's, or the two band corners cut back to one miter apex
		// each round about a millimetre from it, in different directions.
		constexpr std::int64_t kSeamToleranceMm = 3;

		// The shortest opening or run of wall between openings that is kept: twice
		// the seam tolerance, so a slot or a stub is never close enough to its
		// neighbour for the outline to fold it shut, and a few millimetres of
		// either is not a wall feature anyway.
		constexpr std::int64_t kMinPieceFeatureMm = 2 * kSeamToleranceMm;

		// A distance from one end of a segment `segmentLength` long, measured from
		// its other end, to the nearest mm.
		std::int64_t fromOtherEnd(double segmentLength, std::int64_t distance) {
			return static_cast<std::int64_t>(std::llround(segmentLength - static_cast<double>(distance)));
		}

		// A segment's gap measured from its lexicographically smaller endpoint, and
		// its index in the segment's list of gaps.
		struct CanonicalGap {
			WallGap		span;
			std::size_t index = 0;
		};

		std::vector<CanonicalGap> canonicalGaps(const WallSegment& segment, const std::vector<WallGap>& segmentGaps) {
			const double segmentLength = length(segment.b - segment.a);
			const bool	 fromA		   = !(segment.b < segment.a);
			std::vector<CanonicalGap> gaps;
			gaps.reserve(segmentGaps.size());
			for (std::size_t index = 0; index < segmentGaps.size(); ++index) {
				const WallGap& gap = segmentGaps[index];
				const WallGap  span = fromA ? gap : WallGap{fromOtherEnd(segmentLength, gap.toMm), fromOtherEnd(segmentLength, gap.fromMm)};
				gaps.push_back({span, index});
			}
			std::sort(gaps.begin(), gaps.end(), [](const CanonicalGap& first, const CanonicalGap& second) {
				if (first.span.fromMm != second.span.fromMm) {
					return first.span.fromMm < second.span.fromMm;
				}
				return first.span.toMm != second.span.toMm ? first.span.toMm < second.span.toMm : first.index < second.index;
			});
			return gaps;
		}

		// How much of the trimmed band, from trimNear to bandEnd along the segment
		// from its lexicographically smaller endpoint, a canonical gap opens.
		double gapOpening(const WallGap& gap, std::int64_t trimNear, double bandEnd) {
			return std::min(static_cast<double>(gap.toMm), bandEnd) - static_cast<double>(std::max(gap.fromMm, trimNear));
		}

		// The cutbacks {at a, at b} of each solid run of a segment's trimmed band
		// between its gaps, in order along the segment. A gap opening less than
		// kMinPieceFeatureMm of the trimmed band is ignored, and a run shorter than
		// that beside a gap is dropped. Worked from the segment's lexicographically
		// smaller endpoint, with a distance from the other end taken as the rounded
		// remainder of the length, so listing the segment either way round gives the
		// same integer cutbacks and, through trimmedBand, the same corners.
		std::vector<std::pair<std::int64_t, std::int64_t>> solidRuns(const WallSegment& segment, const std::vector<WallGap>& segmentGaps,
																	  std::int64_t trimAtA, std::int64_t trimAtB) {
			const double segmentLength = length(segment.b - segment.a);
			const bool	 fromA		   = !(segment.b < segment.a);

			const std::int64_t trimNear = fromA ? trimAtA : trimAtB;
			const std::int64_t trimFar	= fromA ? trimAtB : trimAtA;
			const double	   bandEnd	= segmentLength - static_cast<double>(trimFar);
			const double	   minimum	= static_cast<double>(kMinPieceFeatureMm);
			auto			   longEnough = [&](std::int64_t cutNear, std::int64_t cutFar) {
				  return segmentLength - static_cast<double>(cutNear + cutFar) >= minimum;
			};

			std::vector<std::pair<std::int64_t, std::int64_t>> runs;
			std::int64_t										solidFrom = trimNear;
			for (const CanonicalGap& canonical : canonicalGaps(segment, segmentGaps)) {
				const WallGap& gap = canonical.span;
				if (gapOpening(gap, trimNear, bandEnd) < minimum) {
					continue;
				}
				if (gap.fromMm > solidFrom) {
					const std::int64_t cutFar = std::max(trimFar, fromOtherEnd(segmentLength, gap.fromMm));
					if (longEnough(solidFrom, cutFar)) {
						runs.emplace_back(solidFrom, cutFar);
					}
				}
				solidFrom = std::max(solidFrom, gap.toMm);
			}
			if (solidFrom == trimNear || longEnough(solidFrom, trimFar)) {
				runs.emplace_back(solidFrom, trimFar);
			}
			if (!fromA) {
				for (auto& [cutNear, cutFar] : runs) {
					std::swap(cutNear, cutFar);
				}
			}
			return runs;
		}

		// A point on a segment's centerline `mm` from its `a` end, or from its `b`
		// end, rounded as trimmedBand rounds its cutbacks.
		struct SpanCut {
			std::int64_t mm	   = 0;
			bool		 fromA = true;
		};

		Vec2i64 cutPoint(const WallSegment& segment, const SpanCut& cut) {
			const Vec2i64 direction = segment.b - segment.a;
			return cut.fromA ? advance(segment.a, direction, static_cast<double>(cut.mm))
							 : advance(segment.b, -direction, static_cast<double>(cut.mm));
		}

		// The band between two cuts, with the corners trimmedBand gives a band cut
		// back to either of them.
		Ring bandBetween(const WallSegment& segment, const SpanCut& from, const SpanCut& to) {
			const Vec2i64 direction = segment.b - segment.a;
			const Vec2i64 start		= cutPoint(segment, from);
			const Vec2i64 end		= cutPoint(segment, to);
			const double  half		= static_cast<double>(segment.halfThicknessMm);
			return {offsetPoint(start, direction, half), offsetPoint(end, direction, half), offsetPoint(end, direction, -half),
					offsetPoint(start, direction, -half)};
		}

		// A span of one segment, and whether it is solid wall reaching the trimmed
		// band's `a` or `b` end.
		struct SegmentSpan {
			WallSpan span;
			bool	 reachesA = false;
			bool	 reachesB = false;
		};

		// wallSpans for one segment: the pieces solidRuns cuts, then the gap spans
		// between them.
		std::vector<SegmentSpan> segmentSpans(const WallSegment& segment, const std::vector<WallGap>& segmentGaps, std::int64_t trimAtA,
											  std::int64_t trimAtB) {
			const double	   segmentLength = length(segment.b - segment.a);
			const bool		   fromA		 = !(segment.b < segment.a);
			const std::int64_t trimNear		 = fromA ? trimAtA : trimAtB;
			const std::int64_t trimFar		 = fromA ? trimAtB : trimAtA;
			const double	   bandEnd		 = segmentLength - static_cast<double>(trimFar);

			struct Piece {
				std::int64_t cutNear = 0;
				std::int64_t cutFar	 = 0;
				Ring		 ring;
			};
			std::vector<Piece> pieces;
			for (const auto& [atA, atB] : solidRuns(segment, segmentGaps, trimAtA, trimAtB)) {
				Ring ring;
				if (!trimmedBand(segment.a, segment.b, segment.halfThicknessMm, atA, atB, ring)) {
					continue;
				}
				simplifyRing(ring, kDefaultSimplifyEpsMm);
				if (validateAndOrient(ring) != OffsetStatus::Ok) {
					continue;
				}
				pieces.push_back({fromA ? atA : atB, fromA ? atB : atA, std::move(ring)});
			}

			// Cuts measured from the near end (the lexicographically smaller one) or
			// the far end, and their distance from the near end.
			auto nearCut  = [&](std::int64_t mm) { return SpanCut{mm, fromA}; };
			auto farCut	  = [&](std::int64_t mm) { return SpanCut{mm, !fromA}; };
			auto position = [&](const SpanCut& cut) {
				return cut.fromA == fromA ? static_cast<double>(cut.mm) : segmentLength - static_cast<double>(cut.mm);
			};

			std::vector<CanonicalGap> open;
			for (const CanonicalGap& gap : canonicalGaps(segment, segmentGaps)) {
				if (gapOpening(gap.span, trimNear, bandEnd) >= static_cast<double>(kMinPieceFeatureMm)) {
					open.push_back(gap);
				}
			}

			std::vector<SegmentSpan> spans;
			auto addGapSpans = [&](const SpanCut& from, const SpanCut& to) {
				const double start = position(from);
				const double end   = position(to);
				SpanCut		 cursor	   = from;
				double		 cursorAt  = start;
				std::size_t	 coveredBy = kSolidSpan;
				auto		 closeSpan = [&](const SpanCut& until) {
					  Ring ring = bandBetween(segment, cursor, until);
					  if (validateAndOrient(ring) == OffsetStatus::Ok) {
						  spans.push_back({{std::move(ring), coveredBy}});
					  }
				};
				for (const CanonicalGap& gap : open) {
					const double gapFrom = std::max(static_cast<double>(gap.span.fromMm), static_cast<double>(trimNear));
					const double gapTo	 = std::min(static_cast<double>(gap.span.toMm), bandEnd);
					if (std::min(gapTo, end) <= std::max(gapFrom, start)) {
						continue;
					}
					if (coveredBy == kSolidSpan) {
						coveredBy = gap.index;
						continue;
					}
					const double splitAt = static_cast<double>(gap.span.fromMm);
					if (splitAt >= cursorAt + 1.0 && splitAt <= end - 1.0) {
						const SpanCut split = nearCut(gap.span.fromMm);
						closeSpan(split);
						cursor	  = split;
						cursorAt  = splitAt;
						coveredBy = gap.index;
					}
				}
				assert(coveredBy != kSolidSpan);
				closeSpan(to);
			};

			SpanCut reached = nearCut(trimNear);
			for (Piece& piece : pieces) {
				if (!(piece.cutNear == reached.mm && reached.fromA == fromA)) {
					addGapSpans(reached, nearCut(piece.cutNear));
				}
				const bool atNear = piece.cutNear == trimNear;
				const bool atFar  = piece.cutFar == trimFar;
				spans.push_back({{std::move(piece.ring), kSolidSpan}, fromA ? atNear : atFar, fromA ? atFar : atNear});
				reached = farCut(piece.cutFar);
			}
			if (!(reached.fromA != fromA && reached.mm == trimFar)) {
				addGapSpans(reached, farCut(trimFar));
			}
			return spans;
		}

		// A returned ring taking part in the outline: its vertices (snapped where
		// rings meet), the segment each edge belongs to, and the vertices of
		// neighbouring rings that lie on each edge.
		struct OutlineTile {
			Ring							  points;
			std::vector<std::size_t>		  edgeSegment;
			std::vector<std::vector<Vec2i64>> splits;
		};

		// The corners of `piece` (tile `tile`, as built, before any snapping) at
		// the end it meets `vertex` with: those nearer that end than the far one
		// along `direction` (from the vertex along the segment), exactly.
		void addCornersAt(std::vector<std::pair<std::size_t, std::size_t>>& corners, const Ring& piece, std::size_t tile,
						  const Vec2i64& vertex, const Vec2i64& direction) {
			std::vector<Int128> reach;
			reach.reserve(piece.size());
			for (const Vec2i64& point : piece) {
				reach.push_back(dot(point - vertex, direction));
			}
			const Int128 middleTwice = *std::min_element(reach.begin(), reach.end()) + *std::max_element(reach.begin(), reach.end());
			for (std::size_t v = 0; v < piece.size(); ++v) {
				if (reach[v] + reach[v] < middleTwice) {
					corners.emplace_back(tile, v);
				}
			}
		}

		// The given vertices of the rings meeting at one junction that lie within
		// the tolerance of each other (chained) all move to the lowest of them, so
		// a corner rounded a millimetre differently in two rings is one point. Only
		// a piece's corners at this junction take part: its far end may be close
		// enough to pass for one of them when the piece is a few millimetres long,
		// and snapping it here would fold the piece across the wall.
		void snapTogether(std::vector<OutlineTile>& tiles, const std::vector<std::pair<std::size_t, std::size_t>>& corners) {
			std::vector<Vec2i64> points;
			points.reserve(corners.size());
			for (const auto& [tile, v] : corners) {
				points.push_back(tiles[tile].points[v]);
			}
			std::vector<std::size_t> root(points.size());
			for (std::size_t i = 0; i < root.size(); ++i) {
				root[i] = i;
			}
			auto find = [&](std::size_t i) {
				while (root[i] != i) {
					root[i] = root[root[i]];
					i		= root[i];
				}
				return i;
			};
			for (std::size_t i = 0; i < points.size(); ++i) {
				for (std::size_t k = i + 1; k < points.size(); ++k) {
					const Vec2i64 apart = points[k] - points[i];
					if (!(Int128(kSeamToleranceMm * kSeamToleranceMm) < dot(apart, apart))) {
						root[find(k)] = find(i);
					}
				}
			}
			std::map<std::size_t, Vec2i64> lowest;
			for (std::size_t i = 0; i < points.size(); ++i) {
				const auto [entry, added] = lowest.emplace(find(i), points[i]);
				if (!added && points[i] < entry->second) {
					entry->second = points[i];
				}
			}
			for (std::size_t i = 0; i < points.size(); ++i) {
				tiles[corners[i].first].points[corners[i].second] = lowest[find(i)];
			}
		}

		void collectSplits(OutlineTile& tile, const Ring& other) {
			const Ring&		  ring = tile.points;
			const std::size_t n	   = ring.size();
			for (std::size_t e = 0; e < n; ++e) {
				const Vec2i64& from	 = ring[e];
				const Vec2i64& to	 = ring[(e + 1) % n];
				const Vec2i64  along = to - from;
				for (const Vec2i64& point : other) {
					if (from == to || point == from || point == to) {
						continue;
					}
					const Int128 reach = dot(point - from, along);
					if (reach.sign() <= 0 || !(reach < dot(along, along))) {
						continue;
					}
					if (withinDistanceOfSegment(point, from, to, kSeamToleranceMm)) {
						tile.splits[e].push_back(point);
					}
				}
			}
		}

		// The incident segment a junction polygon edge belongs to: the one whose
		// direction is nearest the edge's midpoint as seen from the vertex.
		std::size_t nearestIncident(const Vec2i64& vertex, const Vec2i64& from, const Vec2i64& to,
									const std::vector<std::pair<Vec2i64, std::size_t>>& directions) {
			const Vec2i64 midpointTwice = from + to - vertex - vertex;
			std::size_t	  best			= 0;
			double		  bestScore		= 0.0;
			for (std::size_t i = 0; i < directions.size(); ++i) {
				const Vec2i64& direction = directions[i].first;
				const double   score	 = dot(midpointTwice, direction).toDouble() / length(direction);
				const bool	   better	 = i == 0 || score > bestScore ||
									   (score == bestScore && angleLess(direction, directions[best].first));
				if (better) {
					best	  = i;
					bestScore = score;
				}
			}
			return directions[best].second;
		}

		// Clockwise turn in (0, 2 pi] from `back` (the incoming edge reversed) to
		// `out`; a turn straight back counts as a full turn.
		double clockwiseTurn(const Vec2i64& back, const Vec2i64& out) {
			constexpr double kFullTurn		  = 6.283185307179586;
			const double	 counterClockwise = std::atan2(cross(back, out).toDouble(), dot(back, out).toDouble());
			const double	 turn			  = counterClockwise > 0.0 ? kFullTurn - counterClockwise : -counterClockwise;
			return turn > 0.0 ? turn : kFullTurn;
		}

		// An outline edge with the region of the ring it came from.
		struct RegionTaggedEdge {
			Vec2i64		from;
			Vec2i64		to;
			std::size_t index  = 0;
			std::size_t region = 0;
			std::size_t tile   = 0;
		};

		// Every tile edge split at the vertices collected on it, edges snapped to
		// nothing dropped, each tagged with its tile's region, sorted by their ends.
		// Where two edges coincide, which one cancels decides the segment the
		// survivor belongs to; they are ordered by their segments' endpoints, not
		// by index, so that does not depend on how the segments were listed.
		std::vector<RegionTaggedEdge> tileEdges(const std::vector<OutlineTile>& tiles, const std::vector<std::size_t>& tileRegion,
												const std::vector<WallSegment>& segments) {
			std::vector<RegionTaggedEdge> edges;
			for (std::size_t tileIndex = 0; tileIndex < tiles.size(); ++tileIndex) {
				const OutlineTile& tile = tiles[tileIndex];
				const Ring&		   ring = tile.points;
				const std::size_t  count = ring.size();
				for (std::size_t edge = 0; edge < count; ++edge) {
					const Vec2i64& from	 = ring[edge];
					const Vec2i64  along = ring[(edge + 1) % count] - from;
					if (along == Vec2i64{0, 0}) {
						continue;
					}
					const std::size_t	 segment = tile.edgeSegment[edge];
					std::vector<Vec2i64> points	 = tile.splits[edge];
					std::sort(points.begin(), points.end(), [&](const Vec2i64& left, const Vec2i64& right) {
						const Int128 reachLeft = dot(left - from, along);
						const Int128 reachRight = dot(right - from, along);
						return reachLeft != reachRight ? reachLeft < reachRight : left < right;
					});
					points.erase(std::unique(points.begin(), points.end()), points.end());
					points.push_back(ring[(edge + 1) % count]);
					Vec2i64 start = from;
					for (const Vec2i64& point : points) {
						edges.push_back({start, point, segment, tileRegion[tileIndex], tileIndex});
						start = point;
					}
				}
			}
			auto segmentEnds = [&](std::size_t index) {
				const WallSegment& segment = segments[index];
				return segment.a < segment.b ? std::pair{segment.a, segment.b} : std::pair{segment.b, segment.a};
			};
			std::sort(edges.begin(), edges.end(), [&](const RegionTaggedEdge& left, const RegionTaggedEdge& right) {
				if (left.from != right.from) {
					return left.from < right.from;
				}
				if (left.to != right.to) {
					return left.to < right.to;
				}
				return segmentEnds(left.index) < segmentEnds(right.index);
			});
			return edges;
		}

		// The index of each edge's reverse among `edges` (sorted by ends) that
		// `pairs` accepts, matched one to one, or kNoReverse.
		constexpr std::size_t kNoReverse = static_cast<std::size_t>(-1);

		template <typename Pairs>
		std::vector<std::size_t> reversePartners(const std::vector<RegionTaggedEdge>& edges, Pairs pairs) {
			auto byEnds = [](const RegionTaggedEdge& left, const RegionTaggedEdge& right) {
				return left.from != right.from ? left.from < right.from : left.to < right.to;
			};
			std::vector<std::size_t> partner(edges.size(), kNoReverse);
			for (std::size_t i = 0; i < edges.size(); ++i) {
				if (partner[i] != kNoReverse) {
					continue;
				}
				const RegionTaggedEdge reverse{edges[i].to, edges[i].from};
				for (auto match = std::lower_bound(edges.begin(), edges.end(), reverse, byEnds);
					 match != edges.end() && match->from == reverse.from && match->to == reverse.to; ++match) {
					const std::size_t j = static_cast<std::size_t>(match - edges.begin());
					if (partner[j] == kNoReverse && j != i && pairs(edges[i], edges[j])) {
						partner[i] = j;
						partner[j] = i;
						break;
					}
				}
			}
			return partner;
		}

		// `remaining` (sorted by `from`) walked into closed loops. Each loop starts at
		// the smallest unused edge; where a loop passes a vertex twice it takes the
		// sharpest clockwise turn, which keeps to the region on its left. `ofAFill`
		// says of each edge whether it is a fill's. A loop with a fill's edge in it
		// that is no wider either way than the smallest feature kept is left out: it
		// is the rounding of corners that stand for one point (the grounds of three
		// seam closures meeting where two seams cross), and no part of the outline.
		// A loop of bands and junctions alone is kept whatever its size, as an
		// outline with no fill always was.
		template <typename Edge>
		std::vector<std::vector<Edge>> walkLoops(const std::vector<Edge>& remaining, const std::vector<std::uint8_t>& ofAFill) {
			assert(ofAFill.size() == remaining.size());
			std::vector<std::vector<Edge>> loops;
			std::vector<std::uint8_t>	   used(remaining.size(), 0);
			for (std::size_t start = 0; start < remaining.size(); ++start) {
				if (used[start] != 0) {
					continue;
				}
				std::vector<Edge> loop;
				std::size_t		  current = start;
				bool			  touchesAFill = false;
				while (used[current] == 0) {
					used[current] = 1;
					touchesAFill = touchesAFill || ofAFill[current] != 0;
					loop.push_back(remaining[current]);
					const Edge& edge = remaining[current];
					if (edge.to == remaining[start].from) {
						break;
					}
					double	   bestTurn = 0.0;
					const auto firstOut = std::lower_bound(remaining.begin(), remaining.end(), edge.to,
														   [](const Edge& candidate, const Vec2i64& point) { return candidate.from < point; });
					for (std::size_t next = static_cast<std::size_t>(firstOut - remaining.begin());
						 next < remaining.size() && remaining[next].from == edge.to; ++next) {
						if (used[next] != 0) {
							continue;
						}
						const double turn = clockwiseTurn(edge.from - edge.to, remaining[next].to - edge.to);
						if (bestTurn == 0.0 || turn < bestTurn) {
							bestTurn = turn;
							current	 = next;
						}
					}
				}
				Vec2i64 low = loop.front().from;
				Vec2i64 high = low;
				for (const Edge& edge : loop) {
					low	 = {std::min(low.x, edge.from.x), std::min(low.y, edge.from.y)};
					high = {std::max(high.x, edge.from.x), std::max(high.y, edge.from.y)};
				}
				if (touchesAFill && high.x - low.x <= kMinPieceFeatureMm && high.y - low.y <= kMinPieceFeatureMm) {
					continue;
				}
				loops.push_back(std::move(loop));
			}
			return loops;
		}

		// The boundary of the union of the tiles: the edges two tiles share (one in
		// each direction) cancelled, and the rest walked into closed loops, listed
		// one after another.
		std::vector<OutlineEdge> outlineLoops(const std::vector<OutlineTile>& tiles, const std::vector<std::size_t>& tileFill,
											  const std::vector<WallSegment>& segments) {
			const std::vector<RegionTaggedEdge> edges = tileEdges(tiles, std::vector<std::size_t>(tiles.size(), 0), segments);
			const std::vector<std::size_t>		partner = reversePartners(edges, [](const RegionTaggedEdge&, const RegionTaggedEdge&) { return true; });
			std::vector<OutlineEdge>			remaining;
			std::vector<std::uint8_t>			ofAFill;
			for (std::size_t i = 0; i < edges.size(); ++i) {
				if (partner[i] == kNoReverse) {
					remaining.push_back({edges[i].from, edges[i].to, edges[i].index});
					ofAFill.push_back(tileFill[edges[i].tile] != kNoFill ? 1 : 0);
				}
			}
			std::vector<OutlineEdge> loops;
			loops.reserve(remaining.size());
			for (std::vector<OutlineEdge>& loop : walkLoops(remaining, ofAFill)) {
				loops.insert(loops.end(), loop.begin(), loop.end());
			}
			return loops;
		}

		// A segment's endpoint at a junction: the segment, and whether the junction
		// is its `a` end.
		struct Incidence {
			std::size_t segIndex;
			bool		atA;
		};

		// Segment endpoints grouped by exact position: the junctions.
		std::map<Vec2i64, std::vector<Incidence>> incidencesByVertex(const std::vector<WallSegment>& segments) {
			std::map<Vec2i64, std::vector<Incidence>> byVertex;
			for (std::size_t i = 0; i < segments.size(); ++i) {
				byVertex[segments[i].a].push_back({i, true});
				byVertex[segments[i].b].push_back({i, false});
			}
			return byVertex;
		}

		JunctionResolution resolveIncidences(const std::vector<WallSegment>& segments, const Vec2i64& vertex,
											 const std::vector<Incidence>& incidences, double miterLimit,
											 const std::vector<RetryIncident>& retry) {
			std::vector<IncidentSegment> incidents;
			incidents.reserve(incidences.size());
			for (std::size_t k = 0; k < incidences.size(); ++k) {
				const Incidence&   inc	 = incidences[k];
				const WallSegment& seg	 = segments[inc.segIndex];
				const Vec2i64	   other = inc.atA ? seg.b : seg.a;
				incidents.push_back({other, seg.halfThicknessMm, k});
			}
			return resolveJunctionStepping(vertex, incidents, miterLimit, retry);
		}

		// The bands and junction polygons of resolved junctions (one per entry of
		// `byVertex`, in its order). Every segment whose band cannot be built from
		// its trims is flagged in `failedBands` (sized to the segments), and the
		// result fails with the first such band's status.
		WallBands assembleWallBands(const std::vector<WallSegment>& segments,
									const std::map<Vec2i64, std::vector<Incidence>>& byVertex,
									const std::vector<JunctionResolution>& resolutions, std::vector<std::uint8_t>& failedBands) {
			WallBands		  result;
			const std::size_t segCount = segments.size();
			result.bands.resize(segCount);

			std::vector<std::int64_t> trimA(segCount, 0);
			std::vector<std::int64_t> trimB(segCount, 0);

			std::size_t junction = 0;
			for (const auto& [vertex, incidences] : byVertex) {
				const JunctionResolution& resolution = resolutions[junction++];
				for (const JunctionTrim& t : resolution.trims) {
					const Incidence& inc = incidences[t.index];
					if (inc.atA) {
						trimA[inc.segIndex] = std::max(trimA[inc.segIndex], t.trimMm);
					} else {
						trimB[inc.segIndex] = std::max(trimB[inc.segIndex], t.trimMm);
					}
				}

				if (!resolution.polygon.empty()) {
					Ring poly = resolution.polygon;
					simplifyRing(poly, kDefaultSimplifyEpsMm);
					const OffsetStatus st = validateAndOrient(poly);
					if (st != OffsetStatus::Ok) {
						result.status = st;
						return result;
					}
					std::vector<std::size_t> incidentSegs;
					incidentSegs.reserve(incidences.size());
					for (const Incidence& inc : incidences) {
						incidentSegs.push_back(inc.segIndex);
					}
					result.junctions.push_back(std::move(poly));
					result.junctionSegments.push_back(std::move(incidentSegs));
				}
			}

			// Once a band fails, the rest are still built, only to flag every band
			// that fails whatever the segments' order.
			for (std::size_t i = 0; i < segCount; ++i) {
				const WallSegment& seg = segments[i];
				Ring			   ring;
				OffsetStatus	   st = OffsetStatus::TrimOverrunsSegment;
				if (trimmedBand(seg.a, seg.b, seg.halfThicknessMm, trimA[i], trimB[i], ring)) {
					simplifyRing(ring, kDefaultSimplifyEpsMm);
					st = validateAndOrient(ring);
				}
				failedBands[i] = st != OffsetStatus::Ok ? 1 : 0;
				if (st != OffsetStatus::Ok) {
					result.segmentsWithoutBand.push_back(i);
					if (result.status == OffsetStatus::Ok) {
						result.status = st;
					}
				} else if (result.status == OffsetStatus::Ok) {
					result.bands[i] = std::move(ring);
				}
			}
			if (result.status != OffsetStatus::Ok) {
				return result;
			}

			result.trimAtA = std::move(trimA);
			result.trimAtB = std::move(trimB);
			return result;
		}

		bool sameResolution(const JunctionResolution& left, const JunctionResolution& right) {
			if (left.status != right.status || left.polygon != right.polygon || left.trims.size() != right.trims.size()) {
				return false;
			}
			for (std::size_t i = 0; i < left.trims.size(); ++i) {
				if (left.trims[i].index != right.trims[i].index || left.trims[i].trimMm != right.trims[i].trimMm) {
					return false;
				}
			}
			return true;
		}

	} // namespace

	WallBands resolveWallBands(const std::vector<WallSegment>& segments, double miterLimit) {
		// Reject zero-length input up front (reject-don't-repair, D4).
		for (const WallSegment& s : segments) {
			if (s.a == s.b) {
				WallBands result;
				result.bands.resize(segments.size());
				result.status = OffsetStatus::ZeroLengthSegment;
				return result;
			}
		}

		const std::map<Vec2i64, std::vector<Incidence>> byVertex = incidencesByVertex(segments);
		std::vector<JunctionResolution>					resolutions;
		resolutions.reserve(byVertex.size());
		for (const auto& [vertex, incidences] : byVertex) {
			resolutions.push_back(resolveIncidences(segments, vertex, incidences, miterLimit, {}));
			if (resolutions.back().status != OffsetStatus::Ok) {
				WallBands result;
				result.bands.resize(segments.size());
				result.status = resolutions.back().status;
				return result;
			}
		}

		std::vector<std::uint8_t> failedBands(segments.size(), 0);
		WallBands				  result = assembleWallBands(segments, byVertex, resolutions, failedBands);
		if (result.status == OffsetStatus::Ok) {
			return result;
		}

		// A near-straight join just inside the step cut is a miter whose trims run
		// about as far as the miter bound, longer than a short wall (or leaving a
		// sliver of it). Each junction at an end of a failed band is resolved again,
		// once, with a step in place of each miter beside that band, within the
		// retry bend of straight, that alone would take half of one of its two bands
		// or more (a band its trims overrun has an end asking that much); such a
		// degree-2 join steps both its wedges. A corner further off straight, or to
		// a third wall beside the failed band, keeps its miter. Whatever still fails
		// (a short wall between two sharp corners) is rejected.
		bool		changed	 = false;
		std::size_t junction = 0;
		for (const auto& [vertex, incidences] : byVertex) {
			JunctionResolution&		   resolution = resolutions[junction++];
			std::vector<RetryIncident> retry(incidences.size());
			bool					   touched = false;
			for (std::size_t k = 0; k < incidences.size(); ++k) {
				const WallSegment& seg = segments[incidences[k].segIndex];
				retry[k]			   = {failedBands[incidences[k].segIndex] != 0, length(seg.b - seg.a) / 2.0};
				touched				   = touched || retry[k].bandFailed;
			}
			if (!touched) {
				continue;
			}
			JunctionResolution stepped = resolveIncidences(segments, vertex, incidences, miterLimit, retry);
			if (!sameResolution(stepped, resolution)) {
				resolution = std::move(stepped);
				changed	   = true;
			}
		}
		if (!changed) {
			return result;
		}
		return assembleWallBands(segments, byVertex, resolutions, failedBands);
	}

	std::vector<std::vector<std::size_t>> connectedWallGraphs(const std::vector<WallSegment>& segments) {
		std::vector<std::size_t> root(segments.size());
		for (std::size_t i = 0; i < root.size(); ++i) {
			root[i] = i;
		}
		auto rootOf = [&](std::size_t i) {
			while (root[i] != i) {
				root[i] = root[root[i]];
				i		= root[i];
			}
			return i;
		};
		std::map<Vec2i64, std::size_t> segmentAt;
		for (std::size_t i = 0; i < segments.size(); ++i) {
			for (const Vec2i64& end : {segments[i].a, segments[i].b}) {
				const auto [entry, added] = segmentAt.emplace(end, i);
				if (!added) {
					const std::size_t mine	 = rootOf(i);
					const std::size_t theirs = rootOf(entry->second);
					root[std::max(mine, theirs)] = std::min(mine, theirs);
				}
			}
		}
		constexpr std::size_t				  kNoGraph = static_cast<std::size_t>(-1);
		std::vector<std::vector<std::size_t>> graphs;
		std::vector<std::size_t>			  graphOfRoot(segments.size(), kNoGraph);
		for (std::size_t i = 0; i < segments.size(); ++i) {
			std::size_t& graph = graphOfRoot[rootOf(i)];
			if (graph == kNoGraph) {
				graph = graphs.size();
				graphs.emplace_back();
			}
			graphs[graph].push_back(i);
		}
		return graphs;
	}

	std::vector<std::vector<WallSpan>> wallSpans(const std::vector<WallSegment>& segments,
												 const std::vector<std::vector<WallGap>>& gaps, const WallBands& bands) {
		assert(gaps.empty() || gaps.size() == segments.size());
		assert(bands.status != OffsetStatus::Ok || (bands.trimAtA.size() == segments.size() && bands.trimAtB.size() == segments.size()));
		std::vector<std::vector<WallSpan>> result(segments.size());
		if (bands.status != OffsetStatus::Ok || bands.trimAtA.size() != segments.size() || bands.trimAtB.size() != segments.size()) {
			return result;
		}
		const std::vector<WallGap> noGaps;
		for (std::size_t i = 0; i < segments.size(); ++i) {
			for (SegmentSpan& span : segmentSpans(segments[i], gaps.empty() ? noGaps : gaps[i], bands.trimAtA[i], bands.trimAtB[i])) {
				result[i].push_back(std::move(span.span));
			}
		}
		return result;
	}

	namespace {

		// The rings of a resolved graph cut at its gaps, ready to outline: every
		// piece, then every junction polygon, snapped where they meet and split
		// at each other's vertices. tileJunction names the junction a tile is
		// (kNoJunction for a piece), tileSegment the segment a piece belongs to.
		constexpr std::size_t kNoJunction = static_cast<std::size_t>(-1);

		struct OutlineTiles {
			std::vector<std::vector<Ring>> pieces;
			std::vector<OutlineTile>	   tiles;
			std::vector<std::size_t>	   tileJunction;
			std::vector<std::size_t>	   tileSegment;
			std::vector<std::size_t>	   tileFill; // the fill a tile is, kNoFill for a piece or a junction
		};

		struct TileBox {
			Vec2i64 low;
			Vec2i64 high;
		};

		TileBox boxOf(const Ring& ring) {
			TileBox box{ring.front(), ring.front()};
			for (const Vec2i64& point : ring) {
				box.low	 = {std::min(box.low.x, point.x), std::min(box.low.y, point.y)};
				box.high = {std::max(box.high.x, point.x), std::max(box.high.y, point.y)};
			}
			return box;
		}

		bool boxesNear(const TileBox& first, const TileBox& second) {
			return first.low.x - kSeamToleranceMm <= second.high.x && second.low.x - kSeamToleranceMm <= first.high.x &&
				   first.low.y - kSeamToleranceMm <= second.high.y && second.low.y - kSeamToleranceMm <= first.high.y;
		}

		// The one of `candidates` a fill's edge from `from` to `to` belongs to: one
		// whose face the edge runs on along, so the edge is that face carried across
		// the fill, and of those, or of them all where there is none, the one whose
		// centreline lies nearest the edge's ends together, the first of two as near.
		std::size_t fillEdgeSegment(const std::vector<WallSegment>& segments, const std::vector<std::size_t>& candidates,
									const Vec2i64& from, const Vec2i64& to) {
			std::size_t best = candidates.front();
			double		bestDistance = 0.0;
			bool		bestOnFace = false;
			for (std::size_t i = 0; i < candidates.size(); ++i) {
				const WallSegment& segment = segments[candidates[i]];
				const double	   runX = static_cast<double>(segment.b.x - segment.a.x);
				const double	   runY = static_cast<double>(segment.b.y - segment.a.y);
				const double	   runLength = std::hypot(runX, runY);
				bool			   onFace = false;
				if (runLength > 0.0) {
					const auto across = [&](const Vec2i64& point) {
						return (runX * static_cast<double>(point.y - segment.a.y) - runY * static_cast<double>(point.x - segment.a.x)) / runLength;
					};
					const double half = static_cast<double>(segment.halfThicknessMm);
					const double tolerance = static_cast<double>(kSeamToleranceMm);
					const double first = across(from);
					const double second = across(to);
					onFace = first * second > 0.0 && std::abs(std::abs(first) - half) <= tolerance && std::abs(std::abs(second) - half) <= tolerance;
				}
				const double distance = distanceToSegment(from, segment.a, segment.b) + distanceToSegment(to, segment.a, segment.b);
				if (i == 0 || (onFace && !bestOnFace) || (onFace == bestOnFace && distance < bestDistance)) {
					best		 = candidates[i];
					bestDistance = distance;
					bestOnFace	 = onFace;
				}
			}
			return best;
		}

		// `point` splits the edge of `tile` it lies nearest, where it lies within the
		// tolerance of that edge and between its ends. One edge and no more: the two
		// faces of a seam may be nearer each other than the tolerance, and a corner on
		// one must not bend the other to it.
		void splitNearestEdge(OutlineTile& tile, const Vec2i64& point) {
			const Ring&		  ring = tile.points;
			const std::size_t count = ring.size();
			std::size_t		  nearest = count;
			double			  nearestDistance = 0.0;
			for (std::size_t edge = 0; edge < count; ++edge) {
				const Vec2i64& from = ring[edge];
				const Vec2i64& to = ring[(edge + 1) % count];
				if (point == from || point == to) {
					return; // a corner of the tile already
				}
				const Vec2i64 along = to - from;
				const Int128  reach = dot(point - from, along);
				if (from == to || reach.sign() <= 0 || !(reach < dot(along, along)) || !withinDistanceOfSegment(point, from, to, kSeamToleranceMm)) {
					continue;
				}
				const double distance = distanceToSegment(point, from, to);
				if (nearest == count || distance < nearestDistance) {
					nearest			= edge;
					nearestDistance = distance;
				}
			}
			if (nearest != count) {
				tile.splits[nearest].push_back(point);
			}
		}

		// Each fill as one more tile, after every piece and junction. A corner of it
		// within the tolerance of a corner of a ring already there is that corner, the
		// nearest of them, so the two rings share it; what that folds flat (a corner
		// doubled, or an edge run out and straight back) is taken off. Then each of its
		// corners splits the one edge it lies on of the rings beside it, the nearest of
		// them all, and each of their corners the one edge of the fill it lies on, so
		// the fill and a ring cancel along what they share as a band and its junction
		// do. A fill folded away to nothing keeps an empty tile, so tiles and fills
		// stay in step.
		void addFillTiles(OutlineTiles& result, const std::vector<WallSegment>& segments, std::span<const WallFill> fills) {
			std::vector<OutlineTile>& tiles = result.tiles;
			std::vector<TileBox>	  boxes;
			boxes.reserve(tiles.size() + fills.size());
			for (const OutlineTile& tile : tiles) {
				boxes.push_back(tile.points.empty() ? TileBox{} : boxOf(tile.points));
			}
			for (std::size_t fillIndex = 0; fillIndex < fills.size(); ++fillIndex) {
				const WallFill& fill = fills[fillIndex];
				assert(!fill.segments.empty());
				Ring ring = fill.ring;
				std::vector<std::size_t> beside;
				if (!ring.empty()) {
					const TileBox box = boxOf(ring);
					for (std::size_t tile = 0; tile < tiles.size(); ++tile) {
						if (!tiles[tile].points.empty() && boxesNear(box, boxes[tile])) {
							beside.push_back(tile);
						}
					}
				}
				std::vector<std::uint8_t> atCorner; // per corner of the ring, whether it is a corner of a tile
				for (Vec2i64& point : ring) {
					const Vec2i64 asGiven = point;
					bool		  snapped = false;
					Int128		  nearest;
					for (const std::size_t tile : beside) {
						for (const Vec2i64& corner : tiles[tile].points) {
							const Vec2i64 apart	   = corner - asGiven;
							const Int128  distance = dot(apart, apart);
							if (Int128(kSeamToleranceMm * kSeamToleranceMm) < distance) {
								continue;
							}
							if (!snapped || distance < nearest || (!(nearest < distance) && corner < point)) {
								point	= corner;
								nearest = distance;
								snapped = true;
							}
						}
					}
					atCorner.push_back(snapped ? 1 : 0);
				}
				// Two corners that follow each other along one edge of a tile, no farther apart than the tolerance, are
				// one point of that edge, the nearer to it: a corner of the closure's fill on a wall's face, and where
				// the fill's edge crosses that face, each rounded its own way. Left as two they would split the edge in
				// the order they lie along it, which need not be the fill's.
				struct OnEdge {
					std::size_t tile = 0;
					std::size_t edge = 0;
					double		distance = 0.0;
				};
				const auto edgeUnder = [&](const Vec2i64& corner) {
					std::optional<OnEdge> under;
					for (const std::size_t tile : beside) {
						const Ring& points = tiles[tile].points;
						for (std::size_t edge = 0; edge < points.size(); ++edge) {
							const Vec2i64& from = points[edge];
							const Vec2i64& to = points[(edge + 1) % points.size()];
							if (from == to || !withinDistanceOfSegment(corner, from, to, kSeamToleranceMm)) {
								continue;
							}
							const double distance = distanceToSegment(corner, from, to);
							if (!under.has_value() || distance < under->distance) {
								under = OnEdge{tile, edge, distance};
							}
						}
					}
					return under;
				};
				for (std::size_t corner = 0; corner < ring.size() && ring.size() > 3;) {
					const std::size_t next = (corner + 1) % ring.size();
					const Vec2i64	  apart = ring[next] - ring[corner];
					if (atCorner[corner] != 0 || atCorner[next] != 0 || Int128(kSeamToleranceMm * kSeamToleranceMm) < dot(apart, apart)) {
						++corner;
						continue;
					}
					const std::optional<OnEdge> first = edgeUnder(ring[corner]);
					const std::optional<OnEdge> second = edgeUnder(ring[next]);
					if (!first.has_value() || !second.has_value() || first->tile != second->tile || first->edge != second->edge) {
						++corner;
						continue;
					}
					const std::size_t gone = first->distance <= second->distance ? next : corner;
					ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(gone));
					atCorner.erase(atCorner.begin() + static_cast<std::ptrdiff_t>(gone));
				}
				for (bool folded = true; folded && ring.size() >= 3;) {
					folded = false;
					for (std::size_t corner = 0; corner < ring.size() && ring.size() >= 3; ++corner) {
						const std::size_t next	= (corner + 1) % ring.size();
						const std::size_t after = (corner + 2) % ring.size();
						if (ring[corner] == ring[next]) {
							ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(next));
							folded = true;
						} else if (ring[corner] == ring[after]) {
							// Out to `next` and straight back: both go, the larger index first.
							ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(std::max(next, after)));
							ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(std::min(next, after)));
							folded = true;
						}
					}
				}
				if (ring.size() < 3 || signedAreaDoubled(ring).sign() <= 0) {
					ring.clear();
				}
				OutlineTile tile{ring, {}, std::vector<std::vector<Vec2i64>>(ring.size())};
				for (std::size_t edge = 0; edge < ring.size(); ++edge) {
					tile.edgeSegment.push_back(fillEdgeSegment(segments, fill.segments, ring[edge], ring[(edge + 1) % ring.size()]));
				}
				const std::size_t added = tiles.size();
				tiles.push_back(std::move(tile));
				boxes.push_back(ring.empty() ? TileBox{} : boxOf(ring));
				result.tileJunction.push_back(kNoJunction);
				result.tileSegment.push_back(fill.segments.front());
				result.tileFill.push_back(fillIndex);
				if (ring.empty()) {
					continue;
				}
				for (const Vec2i64& corner : ring) {
					// A corner that is a ring's corner splits nothing. Any other splits the ring whose edge it lies nearest.
					std::size_t nearestTile = tiles.size();
					double		nearestDistance = 0.0;
					bool		shared = false;
					for (const std::size_t other : beside) {
						const Ring& points = tiles[other].points;
						for (std::size_t edge = 0; edge < points.size() && !shared; ++edge) {
							const Vec2i64& from = points[edge];
							const Vec2i64& to = points[(edge + 1) % points.size()];
							shared = corner == from;
							if (shared || from == to || !withinDistanceOfSegment(corner, from, to, kSeamToleranceMm)) {
								continue;
							}
							const double distance = distanceToSegment(corner, from, to);
							if (nearestTile == tiles.size() || distance < nearestDistance) {
								nearestTile		= other;
								nearestDistance = distance;
							}
						}
					}
					if (!shared && nearestTile != tiles.size()) {
						splitNearestEdge(tiles[nearestTile], corner);
					}
				}
				for (const std::size_t other : beside) {
					for (const Vec2i64& corner : tiles[other].points) {
						splitNearestEdge(tiles[added], corner);
					}
				}
			}
		}

		OutlineTiles buildOutlineTiles(const std::vector<WallSegment>& segments, const std::vector<std::vector<WallGap>>& gaps,
									   const WallBands& bands, std::span<const WallFill> fills) {
			OutlineTiles	  result;
			const std::size_t segCount = segments.size();
			assert(bands.status == OffsetStatus::Ok && bands.bands.size() == segCount);
			assert(gaps.empty() || gaps.size() == segCount);
			const std::vector<WallGap> noGaps;

			// Pieces: the solid spans.
			constexpr std::size_t	 kNoTile = static_cast<std::size_t>(-1);
			std::vector<std::size_t> endTileA(segCount, kNoTile);
			std::vector<std::size_t> endTileB(segCount, kNoTile);
			result.pieces.resize(segCount);
			for (std::size_t i = 0; i < segCount; ++i) {
				for (SegmentSpan& span : segmentSpans(segments[i], gaps.empty() ? noGaps : gaps[i], bands.trimAtA[i], bands.trimAtB[i])) {
					if (span.span.gap != kSolidSpan) {
						continue;
					}
					if (span.reachesA) {
						endTileA[i] = result.pieces[i].size();
					}
					if (span.reachesB) {
						endTileB[i] = result.pieces[i].size();
					}
					result.pieces[i].push_back(std::move(span.span.ring));
				}
			}

			// The junctions again, as resolveWallBands grouped them, and where each
			// polygon sits.
			const std::map<Vec2i64, std::vector<Incidence>> byVertex = incidencesByVertex(segments);
			std::map<Vec2i64, std::size_t>					polygonAt;
			for (std::size_t j = 0; j < bands.junctions.size(); ++j) {
				const WallSegment& first  = segments[bands.junctionSegments[j][0]];
				const WallSegment& second = segments[bands.junctionSegments[j][1]];
				polygonAt[(first.a == second.a || first.a == second.b) ? first.a : first.b] = j;
			}

			// Outline tiles: every piece, then every junction polygon.
			std::vector<OutlineTile>&			  tiles = result.tiles;
			std::vector<std::vector<std::size_t>> pieceTile(segCount);
			for (std::size_t i = 0; i < segCount; ++i) {
				for (const Ring& piece : result.pieces[i]) {
					pieceTile[i].push_back(tiles.size());
					tiles.push_back({piece, std::vector<std::size_t>(piece.size(), i), std::vector<std::vector<Vec2i64>>(piece.size())});
					result.tileJunction.push_back(kNoJunction);
					result.tileSegment.push_back(i);
				}
			}
			std::vector<std::vector<std::size_t>>							  meetings;
			std::vector<std::vector<std::pair<std::size_t, std::size_t>>> meetingCorners;
			std::map<Vec2i64, std::size_t>									  meetingAt;
			for (const auto& [vertex, incidences] : byVertex) {
				if (incidences.size() < 2) {
					continue;
				}
				// The rings meeting here: the junction polygon, if any, and each incident
				// segment's piece that reaches this end. Only these can share an edge.
				std::vector<std::size_t>						 meeting;
				std::vector<std::pair<std::size_t, std::size_t>> corners;
				const auto										 polygon = polygonAt.find(vertex);
				if (polygon != polygonAt.end()) {
					const Ring&									 ring = bands.junctions[polygon->second];
					std::vector<std::pair<Vec2i64, std::size_t>> directions;
					for (const Incidence& inc : incidences) {
						const WallSegment& seg = segments[inc.segIndex];
						directions.emplace_back((inc.atA ? seg.b : seg.a) - vertex, inc.segIndex);
					}
					OutlineTile tile{ring, {}, std::vector<std::vector<Vec2i64>>(ring.size())};
					for (std::size_t e = 0; e < ring.size(); ++e) {
						tile.edgeSegment.push_back(nearestIncident(vertex, ring[e], ring[(e + 1) % ring.size()], directions));
					}
					for (std::size_t v = 0; v < ring.size(); ++v) {
						corners.emplace_back(tiles.size(), v);
					}
					meeting.push_back(tiles.size());
					tiles.push_back(std::move(tile));
					result.tileJunction.push_back(polygon->second);
					result.tileSegment.push_back(bands.junctionSegments[polygon->second].front());
				}
				for (const Incidence& inc : incidences) {
					const std::size_t end = inc.atA ? endTileA[inc.segIndex] : endTileB[inc.segIndex];
					if (end != kNoTile) {
						const WallSegment& seg = segments[inc.segIndex];
						addCornersAt(corners, result.pieces[inc.segIndex][end], pieceTile[inc.segIndex][end], vertex,
									 (inc.atA ? seg.b : seg.a) - vertex);
						meeting.push_back(pieceTile[inc.segIndex][end]);
					}
				}
				meetingAt[vertex] = meetings.size();
				meetings.push_back(std::move(meeting));
				meetingCorners.push_back(std::move(corners));
			}
			// A band shorter than twice the tolerance between two junctions can have
			// its far corners within the tolerance of its near ones, so its two
			// junctions snap as one meeting: either the band folds away whole, or it
			// keeps its corners, never one end snapped across it and the other not.
			std::vector<std::size_t> group(meetings.size());
			for (std::size_t m = 0; m < group.size(); ++m) {
				group[m] = m;
			}
			auto groupOf = [&](std::size_t m) {
				while (group[m] != m) {
					m = group[m] = group[group[m]];
				}
				return m;
			};
			for (std::size_t i = 0; i < segCount; ++i) {
				const WallSegment& seg	= segments[i];
				const double	   left = length(seg.b - seg.a) - static_cast<double>(bands.trimAtA[i] + bands.trimAtB[i]);
				const auto		   atA	= meetingAt.find(seg.a);
				const auto		   atB	= meetingAt.find(seg.b);
				if (endTileA[i] != kNoTile && endTileA[i] == endTileB[i] && left < static_cast<double>(2 * kSeamToleranceMm) &&
					atA != meetingAt.end() && atB != meetingAt.end()) {
					group[groupOf(atA->second)] = groupOf(atB->second);
				}
			}
			std::map<std::size_t, std::vector<std::pair<std::size_t, std::size_t>>> groupCorners;
			std::map<std::size_t, std::vector<std::size_t>>							groupTiles;
			for (std::size_t m = 0; m < meetings.size(); ++m) {
				std::vector<std::pair<std::size_t, std::size_t>>& corners = groupCorners[groupOf(m)];
				corners.insert(corners.end(), meetingCorners[m].begin(), meetingCorners[m].end());
				std::vector<std::size_t>& grouped = groupTiles[groupOf(m)];
				for (const std::size_t tile : meetings[m]) {
					if (std::find(grouped.begin(), grouped.end(), tile) == grouped.end()) {
						grouped.push_back(tile);
					}
				}
			}
			for (const auto& entry : groupCorners) {
				snapTogether(tiles, entry.second);
			}
			// A ring's own vertices split its edges too: a corner a step leaves within
			// the tolerance of the polygon's edge along the thicker cap has to split that
			// edge as it splits the band's cap, or the two would not cancel.
			for (const auto& entry : groupTiles) {
				for (const std::size_t tile : entry.second) {
					for (const std::size_t other : entry.second) {
						collectSplits(tiles[tile], tiles[other].points);
					}
				}
			}
			result.tileFill.assign(tiles.size(), kNoFill);
			addFillTiles(result, segments, fills);
			return result;
		}

	} // namespace

	namespace {

		// A tongue of a piece of ground: where its outline runs out along an edge of what the piece was cut from and
		// comes back along the walls cut out of it, the two ways no farther apart than the outline takes two corners
		// for one. A closure's corners and the bands' are rounded to the millimetre one by one, so where an edge of
		// the closure's fill runs along an edge of a band the ground between them is a tongue a millimetre or two
		// wide, or one the booleans' simplification has folded flat or inside out. Ground as thin between two walls
		// is no tongue: it is the slot the closure fills.
		constexpr double kFillTongueMm = static_cast<double>(kSeamToleranceMm);
		// A tongue no wider than the booleans' simplification keeps two edges apart is one whatever it runs along: the
		// ground left where a tongue was taken off the closure before.
		constexpr double kFoldedTongueMm = static_cast<double>(kBooleanSimplifyEpsMm);
		// The two ways of a tongue run within 26 degrees of each other.
		constexpr double kFillTongueCosine = 0.9;
		// How near an edge of what a piece was cut from its corners on that edge are: the booleans' simplification, and
		// the rounding of a crossing to the millimetre.
		constexpr std::int64_t kFillEdgeMm = 2;

		// `ring`, cut from `cutFrom`, without its tongues.
		void trimTongues(Ring& ring, std::span<const Ring> cutFrom) {
			const auto across = [](const Vec2i64& from, const Vec2i64& to) {
				return std::pair{static_cast<double>(to.x - from.x), static_cast<double>(to.y - from.y)};
			};
			const auto alongAnEdge = [&](const Vec2i64& from, const Vec2i64& to) {
				const Vec2i64 middle{from.x + (to.x - from.x) / 2, from.y + (to.y - from.y) / 2};
				return std::any_of(cutFrom.begin(), cutFrom.end(), [&](const Ring& edges) {
					return vertexTouchesRing(from, edges, kFillEdgeMm) && vertexTouchesRing(middle, edges, kFillEdgeMm) &&
						   vertexTouchesRing(to, edges, kFillEdgeMm);
				});
			};
			// Whether the corners from `tip` on, `corners` of them, are a tongue's tip, and the ring without them if so.
			const auto without = [&](std::size_t tip, std::size_t corners) {
				const std::size_t count = ring.size();
				Ring			  rest;
				if (count < corners + 3) {
					return rest;
				}
				const Vec2i64& before = ring[(tip + count - 1) % count];
				const Vec2i64& first  = ring[tip];
				const Vec2i64& last	  = ring[(tip + corners - 1) % count];
				const Vec2i64& after  = ring[(tip + corners) % count];
				const auto [outX, outY]	  = across(first, before);
				const auto [backX, backY] = across(last, after);
				const double out  = std::hypot(outX, outY);
				const double back = std::hypot(backX, backY);
				if (out <= 0.0 || back <= 0.0 || outX * backX + outY * backY < kFillTongueCosine * out * back) {
					return rest;
				}
				// The nearer end of the two ways, from the line of the other.
				double width = 0.0;
				if (out <= back) {
					const auto [x, y] = across(last, before);
					width			  = std::abs(x * backY - y * backX) / back;
				} else {
					const auto [x, y] = across(first, after);
					width			  = std::abs(x * outY - y * outX) / out;
				}
				if (width > kFillTongueMm || (width > kFoldedTongueMm && !alongAnEdge(before, first) && !alongAnEdge(last, after))) {
					return rest;
				}
				for (std::size_t kept = 0; kept + corners < count; ++kept) {
					rest.push_back(ring[(tip + corners + kept) % count]);
				}
				if (signedAreaDoubled(rest).sign() <= 0) {
					rest.clear();
				}
				return rest;
			};
			for (bool trimmed = true; trimmed;) {
				trimmed = false;
				for (std::size_t tip = 0; tip < ring.size() && !trimmed; ++tip) {
					const Vec2i64& next = ring[(tip + 1) % ring.size()];
					const auto [x, y]	= across(ring[tip], next);
					// A tip is one corner, or two under a tongue's width apart.
					for (const std::size_t corners : {std::size_t{2}, std::size_t{1}}) {
						if (corners == 2 && std::hypot(x, y) > kFillTongueMm) {
							continue;
						}
						if (Ring rest = without(tip, corners); !rest.empty()) {
							ring	= std::move(rest);
							trimmed = true;
							break;
						}
					}
				}
			}
		}

	} // namespace

	std::vector<Ring> wallFillRings(const RegionPolygon& piece, std::span<const Ring> cutFrom) {
		std::vector<Ring>		   rings;
		std::vector<RegionPolygon> waiting{piece};
		while (!waiting.empty()) {
			RegionPolygon next = std::move(waiting.back());
			waiting.pop_back();
			// The cut: through the middle of the first hole wide enough to have one, across its longer way.
			bool		 cut = false;
			bool		 acrossX = false;
			std::int64_t at = 0;
			for (const Ring& hole : next.holes) {
				const TileBox	   box = boxOf(hole);
				const std::int64_t spanX = box.high.x - box.low.x;
				const std::int64_t spanY = box.high.y - box.low.y;
				if (std::max(spanX, spanY) >= 2) {
					cut		= true;
					acrossX = spanX >= spanY;
					at		= acrossX ? box.low.x + spanX / 2 : box.low.y + spanY / 2;
					break;
				}
			}
			if (!cut) {
				trimTongues(next.outer, cutFrom);
				// A ring no wider either way than the smallest feature kept is no ground of its own: the rounding where
				// two closures' grounds end a few millimetres apart.
				const TileBox box = boxOf(next.outer);
				if (box.high.x - box.low.x > kMinPieceFeatureMm || box.high.y - box.low.y > kMinPieceFeatureMm) {
					rings.push_back(std::move(next.outer));
				}
				continue;
			}
			const TileBox box = boxOf(next.outer);
			const Vec2i64 low{box.low.x - 1, box.low.y - 1};
			const Vec2i64 high{box.high.x + 1, box.high.y + 1};
			const Ring	  before = acrossX ? Ring{low, {at, low.y}, {at, high.y}, {low.x, high.y}} : Ring{low, {high.x, low.y}, {high.x, at}, {low.x, at}};
			const Ring	  after	 = acrossX ? Ring{{at, low.y}, {high.x, low.y}, high, {at, high.y}} : Ring{{low.x, at}, {high.x, at}, high, {low.x, high.y}};
			for (const Ring& side : {before, after}) {
				for (RegionPolygon& part : regionOfFills({{next.outer}, {side}}, {next.holes})) {
					waiting.push_back(std::move(part));
				}
			}
		}
		return rings;
	}

	WallPiecesAndOutline wallPiecesAndOutline(const std::vector<WallSegment>& segments,
											  const std::vector<std::vector<WallGap>>& gaps, const WallBands& bands,
											  std::span<const WallFill> fills) {
		OutlineTiles		 built = buildOutlineTiles(segments, gaps, bands, fills);
		WallPiecesAndOutline result;
		result.outline = outlineLoops(built.tiles, built.tileFill, segments);
		result.pieces  = std::move(built.pieces);
		return result;
	}

	WallRegionOutlines wallRegionOutlines(
		const std::vector<WallSegment>&			 segments,
		const std::vector<std::vector<WallGap>>& gaps,
		const WallBands&						 bands,
		std::span<const std::size_t>			 regionOf,
		std::span<const std::size_t>			 junctionOwner,
		std::span<const WallFill>				 fills,
		std::span<const std::size_t>			 fillOwner
	) {
		assert(regionOf.size() == segments.size() && junctionOwner.size() == bands.junctions.size());
		assert(fillOwner.size() == fills.size());
		OutlineTiles	   built = buildOutlineTiles(segments, gaps, bands, fills);
		WallRegionOutlines result;
		result.junctionOwner.assign(junctionOwner.begin(), junctionOwner.end());

		std::size_t				 regionCount = 0;
		std::vector<std::size_t> tileRegion;
		std::vector<std::size_t> tileOwner;
		tileRegion.reserve(built.tiles.size());
		tileOwner.reserve(built.tiles.size());
		for (std::size_t t = 0; t < built.tiles.size(); ++t) {
			const std::size_t owner = built.tileFill[t] != kNoFill			 ? fillOwner[built.tileFill[t]]
									  : built.tileJunction[t] == kNoJunction ? built.tileSegment[t]
																			 : result.junctionOwner[built.tileJunction[t]];
			tileRegion.push_back(regionOf[owner]);
			tileOwner.push_back(owner);
		}
		for (const std::size_t region : regionOf) {
			regionCount = std::max(regionCount, region + 1);
		}

		// Edges cancel only between two rings of one region; an edge whose reverse
		// lies in another region is a seam, kept on both sides.
		const std::vector<RegionTaggedEdge> edges = tileEdges(built.tiles, tileRegion, segments);
		const std::vector<std::size_t>		sameRegion =
			reversePartners(edges, [](const RegionTaggedEdge& l, const RegionTaggedEdge& r) { return l.region == r.region; });
		std::vector<RegionTaggedEdge> kept;
		for (std::size_t i = 0; i < edges.size(); ++i) {
			if (sameRegion[i] == kNoReverse) {
				kept.push_back(edges[i]);
			}
		}
		const std::vector<std::size_t> across =
			reversePartners(kept, [](const RegionTaggedEdge& l, const RegionTaggedEdge& r) { return l.region != r.region; });

		std::vector<std::vector<RegionEdge>>   byRegion(regionCount);
		std::vector<std::vector<std::uint8_t>> ofAFill(regionCount);
		for (std::size_t i = 0; i < kept.size(); ++i) {
			const bool seam = across[i] != kNoReverse;
			ofAFill[kept[i].region].push_back(built.tileFill[kept[i].tile] != kNoFill ? 1 : 0);
			byRegion[kept[i].region].push_back(
				{.from = kept[i].from,
				 .to = kept[i].to,
				 .index = seam ? tileOwner[kept[i].tile] : kept[i].index,
				 .kind = seam ? RegionEdgeKind::Seam : RegionEdgeKind::Wall,
				 .across = seam ? tileOwner[kept[across[i]].tile] : kNoWallAcross}
			);
		}
		result.regions.reserve(regionCount);
		for (std::size_t region = 0; region < regionCount; ++region) {
			result.regions.push_back(walkLoops(byRegion[region], ofAFill[region]));
		}
		result.pieces = std::move(built.pieces);
		return result;
	}

} // namespace geometry
