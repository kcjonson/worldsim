#pragma once

// ConditionHoursMenu - the two hours a condition holds between, a slider each. The hours are the model's: it is shown them
// again after each change, since the two are never the same.

#include <sitka/components/Slider.h>
#include <sitka/shapes/Rectangle.h>
#include <sitka/shapes/Text.h>

#include <functional>

namespace world_sim {

	class ConditionHoursMenu : public sitka::Rectangle {
	  public:
		struct Args {
			UI_COMMON_ARGS
			int									 hoursInDay = 24;
			int									 from = 0;
			int									 to = 0;
			std::function<void(int from, int to)> onChange;
		};

		explicit ConditionHoursMenu(const Args& args);

		static sitka::Ref<ConditionHoursMenu> open(sitka::Component& opener, const Args& args, int player);

		void show(int from, int to);

		[[nodiscard]] const char*	 typeName() const override { return "ConditionHoursMenu"; }
		[[nodiscard]] sitka::StyleId themeStyle() const override;

	  protected:
		void							   onMount() override;
		[[nodiscard]] sitka::PointerEvents defaultPointerEvents() const override { return sitka::PointerEvents::Auto; }

	  private:
		struct Hour {
			sitka::Ref<sitka::Slider> slider;
			sitka::Ref<sitka::Text>	  text;
		};
		[[nodiscard]] Hour addHour(const char* id, const char* label, int value);
		void			   changed();

		int									 hoursInDay;
		int									 startFrom;
		int									 startTo;
		std::function<void(int from, int to)> onChange;
		Hour								 fromHour;
		Hour								 toHour;
	};

} // namespace world_sim
