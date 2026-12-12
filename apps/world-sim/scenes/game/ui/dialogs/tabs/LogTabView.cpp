#include "LogTabView.h"

namespace world_sim {

	void LogTabView::onMount() {
		sitka::Layout column = getLayout();
		column.display = sitka::Display::Flex;
		column.flexDirection = sitka::FlexDirection::Column;
		setLayout(column);
		list = addChild<ThoughtLogList>({.id = "dossier_log_list", .onFilter = onFilter, .onShowOlder = onShowOlder});
	}

	void LogTabView::update(const ThoughtLogModel& log) {
		list.get()->show(log);
	}

} // namespace world_sim
