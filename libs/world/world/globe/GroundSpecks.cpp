#include "GroundSpecks.h"

#include "MeshStrips.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace world::globe {

	namespace {

		constexpr std::size_t kGroundCount = kGroundSurfaces.size();
		constexpr float		  kClearMeters = 1.0F;

		// Whether so many of the points joined to one are alike, or not. What the window doesn't have counts as either.
		struct BesideArgs {
			const std::vector<std::uint8_t>& here;
			const MeshWindow&				 window;
			std::int64_t					 row = 0;
			std::int64_t					 inRun = 0;
			bool							 alike = false;
			int								 count = 1;
		};
		bool hasBeside(const BesideArgs& args) {
			const MeshWindow::Run& run = args.window.run(args.row);
			const std::uint8_t	   own = args.here[run.offset + static_cast<std::size_t>(args.inRun)];
			const std::int64_t	   index = run.first + args.inRun;
			int					   left = args.count;
			const auto			   look = [&](const MeshWindow::Run& there, std::int64_t from, std::int64_t to) {
				for (std::int64_t at = from; at <= to && left > 0; ++at) {
					const std::int64_t within = there.within(at);
					const bool		   isMissing = within >= there.count;
					left -= isMissing || (args.here[there.offset + static_cast<std::size_t>(within)] == own) == args.alike ? 1 : 0;
				}
				return left <= 0;
			};
			if (look(run, index - 1, index - 1) || look(run, index + 1, index + 1)) {
				return true;
			}
			if (args.row > args.window.firstRow()) {
				const MeshWindow::Run& south = args.window.run(args.row - 1);
				if (look(south, southJoinedTo(south.points, index - 1, run.points), southJoinedTo(south.points, index, run.points))) {
					return true;
				}
			}
			if (args.row < args.window.lastRow()) {
				const MeshWindow::Run& north = args.window.run(args.row + 1);
				return look(north, northJoinedTo(run.points, index - 1, north.points), northJoinedTo(run.points, index, north.points));
			}
			return false;
		}

	} // namespace

	void dropSpecks(GroundCover& cover, const GroundMesh& mesh, const MeshWindow& window) {
		const auto eachRow = [&](const auto& visit) {
			for (std::int64_t row = window.firstRow(); row <= window.lastRow(); ++row) {
				if (!mesh.rows().isPole(row)) {
					visit(row, window.run(row));
				}
			}
		};

		std::vector<std::size_t> dropped;
		eachRow([&](std::int64_t row, const MeshWindow::Run& run) {
			const std::uint8_t* const here = cover.here.data() + run.offset;
			for (std::int64_t i = 0; i < run.count; ++i) {
				const bool isInside = i > 0 && i + 1 < run.count && here[i - 1] == here[i] && here[i + 1] == here[i];
				if (!isInside && !hasBeside({.here = cover.here, .window = window, .row = row, .inRun = i, .alike = true, .count = 2})) {
					dropped.push_back(run.offset + static_cast<std::size_t>(i));
				}
			}
		});
		for (const std::size_t number : dropped) {
			const auto	  amounts = std::span(cover.amounts).subspan(number * kGroundCount, kGroundCount);
			std::uint8_t& own = amounts[cover.here[number]];
			const auto	  next = std::ranges::find(amounts, static_cast<std::uint8_t>(255 - own));
			std::swap(own, *next);
			cover.here[number] = static_cast<std::uint8_t>(next - amounts.begin());
		}

		const std::uint8_t clear = amountOf(kClearMeters, true);
		eachRow([&](std::int64_t row, const MeshWindow::Run& run) {
			for (std::int64_t i = 0; i < run.count; ++i) {
				const std::size_t number = run.offset + static_cast<std::size_t>(i);
				if (cover.toEdge[number] >= kClearMeters || hasBeside({.here = cover.here, .window = window, .row = row, .inRun = i})) {
					continue;
				}
				cover.toEdge[number] = kClearMeters;
				for (std::uint8_t& amount : std::span(cover.amounts).subspan(number * kGroundCount, kGroundCount)) {
					amount = std::min(amount, static_cast<std::uint8_t>(255 - clear));
				}
				cover.amounts[number * kGroundCount + cover.here[number]] = clear;
			}
		});
	}

} // namespace world::globe
