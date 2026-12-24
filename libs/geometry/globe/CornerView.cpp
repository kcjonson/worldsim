#include "CornerView.h"

#include <algorithm>

namespace geometry::globe {

	namespace {

		constexpr std::size_t kViews = 8;

	} // namespace

	CornerView::Signs CornerView::signsOf(std::size_t view) {
		const auto sign = [view](std::size_t axis) {
			return std::int64_t{(view >> axis & 1U) == 0 ? 1 : -1};
		};
		return {sign(0), sign(1), sign(2)};
	}

	std::optional<CornerView> CornerView::showing(const Planet& planet, std::span<const Segment> lines) {
		const std::int64_t		 radius = planet.radiusMillimeters();
		std::array<bool, kViews> fits;
		fits.fill(true);
		for (const auto& [start, end] : lines) {
			const std::array<std::int64_t, 3> starts{start.x, start.y, start.z};
			const std::array<std::int64_t, 3> ends{end.x, end.y, end.z};
			for (std::size_t view = 0; view < kViews; ++view) {
				const Signs signs = signsOf(view);
				bool		together = false;
				for (std::size_t axis = 0; axis < 3; ++axis) {
					together = together || (starts[axis] == signs[axis] * radius && ends[axis] == starts[axis]);
				}
				fits[view] = fits[view] && together;
			}
		}
		for (std::size_t view = 0; view < kViews; ++view) {
			if (fits[view]) {
				return CornerView(planet, signsOf(view));
			}
		}
		return std::nullopt;
	}

	bool CornerView::shows(const Place& place) const {
		return signs[0] * place.x == radius || signs[1] * place.y == radius || signs[2] * place.z == radius;
	}

	// The cross product of two of these is the signs' dot product with the places' own cross product. On a face in view
	// that is the face's own flat cross product, so all three faces keep their left and their area.
	Vec2i64 CornerView::flat(const Place& place) const {
		return {signs[0] * place.y - signs[1] * place.x, place.z - signs[2] * signs[0] * place.x};
	}

	// Moving a place by the signs, along the way the view looks, changes nothing in flat. So start from the one with x at
	// 0 and move it until its largest number toward the corner is the radius.
	Place CornerView::place(const Vec2i64& point) const {
		const std::int64_t largest = std::max({std::int64_t{0}, signs[0] * signs[1] * point.x, signs[2] * point.y});
		const std::int64_t along = radius - largest;
		return {signs[0] * along, signs[0] * point.x + signs[1] * along, point.y + signs[2] * along};
	}

} // namespace geometry::globe
