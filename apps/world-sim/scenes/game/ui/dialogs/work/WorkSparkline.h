#pragma once

// WorkSparkline - how much of a row's work was open over the last game days, a line as wide as its box, now at the right,
// from none at the bottom to the most there was at the top. A colony younger than a day has its hours drawn at a day's
// scale, so they show.

#include <sitka/Component.h>

#include <cstdint>
#include <vector>

namespace world_sim {

	class WorkSparkline : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
		};

		explicit WorkSparkline(const Args& /*args*/) {}

		// WorkPrioritiesModel::Numbers::trend.
		void setTrend(std::vector<uint32_t> value) { trend = std::move(value); }

		[[nodiscard]] const char* typeName() const override { return "WorkSparkline"; }

	  protected:
		void render() override;

	  private:
		std::vector<uint32_t> trend;
	};

} // namespace world_sim
