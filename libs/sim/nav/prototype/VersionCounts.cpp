#include "VersionCounts.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <span>

namespace prototype {

	namespace {

		std::string text(double value) {
			char out[40];
			std::snprintf(out, sizeof out, "%.4f", value);
			return out;
		}

		void putCopied(const PutColumn& put, const std::string& when, std::span<const PatchRecord> patches) {
			std::int64_t copied = 0;
			std::int64_t changed = 0;
			for (const PatchRecord& patch : patches) {
				copied += patch.copiedBytes;
				changed += patch.trianglesChanged;
			}
			const auto each = [copied](std::int64_t count) {
				return text(static_cast<double>(copied) / static_cast<double>(std::max<std::int64_t>(count, 1)));
			};
			// Both makings of chunks that were made again count, here and in `lines_cut` and `triangles_changed`: this is work done,
			// and not how much the mesh changed.
			put("copied_bytes_a_patch_" + when, each(static_cast<std::int64_t>(patches.size())));
			put("copied_bytes_a_triangle_" + when, each(changed));
		}

	} // namespace

	void CopyCounts::add(const geometry::globe::KindMesh& made, const geometry::globe::KindMesh& base, std::int64_t copiedBytes) {
		for (const auto& [name, pages] : made.copiedSince(base)) {
			geometry::globe::CopiedPages& all = byArray[name];
			all.leaves += pages.leaves;
			all.leafBytes += pages.leafBytes;
			all.branches += pages.branches;
			all.branchBytes += pages.branchBytes;
		}
		allBytes += copiedBytes;
		forkBytes += copiedBytes - made.shares().copiedBytes();
		mostBytes = std::max(mostBytes, made.shares().sharedLedger()->bytes.load());
	}

	void putVersionColumns(const PutColumn& put, const VersionCounts& counts, const std::vector<PatchRecord>& patches) {
		const SearchCounts& searches = counts.searches;
		put("no_way_asked_again", std::to_string(searches.noWayAskedAgain));
		put("no_way_then_found", std::to_string(searches.noWayThenFound));
		put("way_closed", std::to_string(searches.wayClosed));
		put("way_closed_at_cap", std::to_string(searches.closedAtCap));
		put("way_may_be_longer", std::to_string(searches.mayBeLonger));
		put("most_restarts", std::to_string(searches.mostRestarts));
		put("patches_gave_way", std::to_string(counts.gaveWay));
		put("steps_held_for_room", std::to_string(counts.holds.steps));
		put("walls_held_for_room", std::to_string(counts.holds.wallsHeld));
		put("walls_asked_while_held", std::to_string(counts.holds.wallsAsked));
		put("scratch_mb", text(static_cast<double>(counts.scratchBytes) / 1.0e6));
		double freeing = 0.0;
		double longest = 0.0;
		for (const WorkTime& each : counts.freeing) {
			freeing += each.processorSeconds;
			longest = std::max(longest, each.elapsedSeconds());
		}
		put("freeing_processor_ms", text(freeing * 1000.0));
		put("freeing_max_ms", text(longest * 1000.0));
		const std::span<const PatchRecord> all(patches);
		const std::size_t				   quarter = all.size() / 4;
		putCopied(put, "early", all.first(quarter));
		putCopied(put, "late", all.last(quarter));
	}

} // namespace prototype
