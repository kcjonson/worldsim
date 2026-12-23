#pragma once

// WorkEdgeFade - the work table's cells and heads fading out at a side they run on past: colonists scrolled out of view.

#include <sitka/Component.h>

namespace world_sim {

	class WorkEdgeFade : public sitka::Component {
	  public:
		static constexpr float kWidth = 48.0F;

		enum class Side : uint8_t { Left, Right };

		struct Args {
			UI_COMMON_ARGS
			Side side = Side::Right;
		};

		explicit WorkEdgeFade(const Args& args)
			: side(args.side) {}

		[[nodiscard]] const char* typeName() const override { return "WorkEdgeFade"; }

	  protected:
		void render() override;

	  private:
		Side side;
	};

} // namespace world_sim
