#pragma once

// FoldControl - the arrow that closes and opens what is under a row, pointing down while it is open.

#include <sitka/components/Control.h>
#include <sitka/shapes/Chevron.h>

#include <functional>

namespace world_sim {

	class FoldControl : public sitka::Control {
	  public:
		static constexpr float kSide = 16.0F;

		struct Args {
			UI_COMMON_ARGS
			std::function<void()> onPress;
		};

		explicit FoldControl(const Args& args)
			: onPress(args.onPress) {}

		void setOpen(bool open);

		[[nodiscard]] const char*	 typeName() const override { return "FoldControl"; }
		[[nodiscard]] sitka::StyleId themeStyle() const override;

	  protected:
		void onMount() override;
		void activate() override { onPress(); }

	  private:
		std::function<void()>	   onPress;
		sitka::Ref<sitka::Chevron> caret;
	};

} // namespace world_sim
