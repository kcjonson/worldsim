#pragma once

// What world-sim's scenes on salal's ui share; each gives its ui worldsim's theme with theme::apply in onEnter.
// Tokens are worldsim's own design tokens, read through the scene's theme; text() turns a type role
// into a style. Diamond is the mark the title blocks carry, which salal's shapes haven't got.

#include <application/App.h>
#include <theme/Tokens.h>
#include <sitka/Context.h>
#include <sitka/shapes/Text.h>
#include <sitka/theme/Tokens.h>

#include <optional>

namespace world_sim {

	namespace tokens = ::theme::tokens::theme;

	// A type role: a family, a size and a colour from the tokens, tracked by `tracking` em of the size.
	struct Type {
		sitka::FontFamilyToken			   family = sitka::tokens::font::family::body;
		sitka::DimensionToken			   size = tokens::fontSize::fsMd;
		sitka::ColorToken				   color = tokens::color::text;
		std::optional<sitka::NumberToken> tracking;
		cedar::TextTransform	   transform = cedar::TextTransform::None;
		cedar::HorizontalAlign	   align = cedar::HorizontalAlign::Left;
	};

	[[nodiscard]] sitka::Style text(const sitka::Theme& theme, const Type& type);

	// How far a focused control's ring stands out from its box: the room it wants inside whatever clips it.
	[[nodiscard]] float focusRingReach(const sitka::Theme& theme);

	// A square turned a quarter in its box's middle, `radius` px from centre to point, in the accent.
	class Diamond : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
			float radius = 11.0F;
		};

		explicit Diamond(const Args& args)
			: radius(args.radius) {}

		[[nodiscard]] const char* typeName() const override { return "Diamond"; }

	  protected:
		void										  render() override;
		[[nodiscard]] std::optional<cedar::Vec2> intrinsicSize(std::optional<float> width, float availableWidth) const override;

	  private:
		float radius;
	};

} // namespace world_sim
