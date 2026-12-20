#include <theme/Icons.h>
#include <theme/Theme.h>
#include <theme/Tokens.h>

#include <gtest/gtest.h>
#include <sitka/theme/Theme.h>
#include <sitka/theme/Tokens.h>

#include <algorithm>
#include <string_view>

namespace {

	// Worldsim's theme loads over ui's, under the game's font families, with nothing wrong or missing, and ui's
	// roles read as worldsim's values. The infos are the ui styles worldsim restyles on purpose (styles.button,
	// styles.tab and the rest).
	TEST(Theme, LoadsOverUisTokens) {
		const sitka::ThemeLoad load =
			sitka::Theme::load({.tokens = &theme::tokenTable(), .fontFamilies = theme::fontFamilyNames(), .strict = true});
		for (const sitka::dtcg::Diagnostic& diagnostic : load.diagnostics) {
			if (diagnostic.severity != sitka::dtcg::Diagnostic::Severity::Info) {
				ADD_FAILURE() << diagnostic.path << ": " << diagnostic.message;
			}
		}
		ASSERT_TRUE(load.ok());

		const cedar::Color raised = load.theme.get(sitka::tokens::color::surface::raised);
		const cedar::Color panel = load.theme.get(theme::tokens::theme::color::bgPanel);
		EXPECT_FLOAT_EQ(raised.r, panel.r);
		EXPECT_FLOAT_EQ(raised.g, panel.g);
		EXPECT_FLOAT_EQ(raised.b, panel.b);
		EXPECT_FLOAT_EQ(raised.a, panel.a);
		EXPECT_FLOAT_EQ(load.theme.get(sitka::tokens::motion::duration::fast), 120.0F);
		EXPECT_FLOAT_EQ(load.theme.get(sitka::tokens::radius::sm), 2.0F);
	}

	// The line set, plusBold and the ten asset icons, three of them renamed past the line set's names.
	TEST(ThemeIcons, NameEveryIcon) {
		const sitka::IconAtlasData& atlas = theme::iconAtlas();
		EXPECT_EQ(atlas.names.size(), 66U);
		for (const std::string_view name : {"gear", "chevronDown", "plusBold", "pause", "pause_solid", "zoom_reset", "axe", "hand", "pick", "bow"}) {
			EXPECT_TRUE(std::ranges::any_of(atlas.names, [&](const sitka::IconName& icon) { return icon.name == name; })) << name;
		}
		EXPECT_FALSE(atlas.png.empty());
	}

	// Data names a theme colour by its token name; a name the theme lacks finds none.
	TEST(Theme, FindsAColourByItsName) {
		const std::optional<sitka::ColorToken> warn = theme::colorNamed("status-warn");
		ASSERT_TRUE(warn.has_value());
		EXPECT_EQ(warn->index, theme::tokens::theme::color::statusWarn.index);
		EXPECT_TRUE(theme::colorNamed("mark-chop").has_value());
		EXPECT_FALSE(theme::colorNamed("warn").has_value());
		EXPECT_FALSE(theme::colorNamed("fontSize.fsSm").has_value());
	}

} // namespace
