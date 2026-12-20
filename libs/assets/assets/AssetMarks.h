#pragma once

// A thing's own drawing of a mark on it (a "cut" sign on a tree), and when it stands in for the generic badge. See
// /docs/technical/colony-orders.md (Drawing marks).
//
// In an SVG, the group with the id mark-<kind> is the mark: left out of the thing's normal template and drawn only in
// the template marked with that kind. NanoSVG gives a shape the id of the group it is in, so the shapes inside a mark
// group carry no id of their own. A Lua generator is given the kind as its `mark` global and declares the kinds it
// draws with <marks> in its <generator>.

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace assets {

	struct AssetDefinition;

	inline constexpr std::string_view kMarkGroupPrefix = "mark-";

	/// The kind a mark group's id names ("mark-chop" names "chop"); empty for any other id.
	[[nodiscard]] std::string_view markKindOfId(std::string_view id);

	/// What an SVG's mark groups are.
	struct SvgMarks {
		/// One for each mark-<kind> id, in the order they first appear.
		std::vector<std::string> kinds;
		/// The ids of elements inside a mark group that carry an id of their own, which takes them out of the mark.
		std::vector<std::string> strayIds;
	};

	/// The mark groups of the SVG at `path`; empty when it has none or can't be read.
	[[nodiscard]] SvgMarks svgMarks(const std::filesystem::path& path);

	/// Below this height on screen, in logical px, a thing's own mark is too small to read, and the generic badge is
	/// drawn over it. Tuning.
	inline constexpr float kOwnMarkMinScreenHeight = 24.0F;

	/// Whether the thing's own drawing of a mark of `kind` stands in for the generic badge while the thing is
	/// `screenHeight` tall on screen: its drawn height in logical px at the camera's zoom
	/// (WorldCamera::worldDistanceToScreen). The marked template is drawn at every size, so nothing pops; only the badge
	/// comes and goes. The badge (MarkMarkers, through markBadgeShows) calls it, and draws only when it is false.
	[[nodiscard]] bool ownMarkReads(const AssetDefinition& def, std::string_view kind, float screenHeight);

	/// The mark kinds' ids the <mark> entries of the config's orders/ files declare (assets/config/orders/marks.xml), for
	/// checking what the art draws; none when `configRoot` has no orders/ folder.
	[[nodiscard]] std::optional<std::vector<std::string>> readMarkKindIds(const std::filesystem::path& configRoot);

} // namespace assets
