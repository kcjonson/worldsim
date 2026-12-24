#include "MeshWindow.h"

#include <utility>

namespace world::globe {

	MeshWindow::MeshWindow(std::int64_t firstRow, std::vector<Run> rows)
		: southRow(firstRow),
		  runs(std::move(rows)) {
		for (Run& run : runs) {
			run.offset = total;
			total += static_cast<std::size_t>(run.count);
		}
	}

	bool MeshWindow::has(const MeshPoint& point) const {
		if (point.row < firstRow() || point.row > lastRow()) {
			return false;
		}
		const Run& inRow = run(point.row);
		return inRow.within(point.index) < inRow.count;
	}

	std::size_t MeshWindow::number(const MeshPoint& point) const {
		const Run& inRow = run(point.row);
		return inRow.offset + static_cast<std::size_t>(inRow.within(point.index));
	}

} // namespace world::globe
