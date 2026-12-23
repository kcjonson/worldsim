#pragma once

// WorkSparkline - how much of a row's work was open over the last game days, a line as wide as its box, now at the right,
// from none at the bottom to the most there was at the top, and halfway up while it never changed. A colony younger than a day has its hours drawn at a day's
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
		void setTrend(const std::vector<uint32_t>& trend);

		[[nodiscard]] const char* typeName() const override { return "WorkSparkline"; }

	  protected:
		void render() override;

	  private:
		std::vector<cedar::Vec2> points; // none without two to draw a line between
	};

} // namespace world_sim
