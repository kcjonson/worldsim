#pragma once

// DayDial - the TopBar's sun arc beside the time: where the sun stands at the centre of the view. Left to right is
// morning to evening by the sun's hour angle, up is its height, and the horizon line splits day from night; through a
// polar day it stays above the line and through a polar night below it.

#include <ecs/DayPhase.h>

#include <sitka/Component.h>

namespace world_sim {

	class DayDial : public sitka::Component {
	  public:
		static constexpr float kWidth = 30.0F;
		static constexpr float kHeight = 18.0F;

		struct Args {
			UI_COMMON_ARGS
		};

		explicit DayDial(const Args& args);

		void setSun(ecs::DayPhase phase, float elevationRadians, float hourAngleRadians);

		[[nodiscard]] const char* typeName() const override { return "DayDial"; }

	  protected:
		void onMount() override;
		void render() override;

	  private:
		ecs::DayPhase phase = ecs::DayPhase::Day;
		float		  elevationRadians = 0.0F;
		float		  hourAngleRadians = 0.0F;
	};

} // namespace world_sim
