#include "theme/Theme.h"

#include "theme/Fonts.h"

#include <theme/Icons.h>
#include <theme/Tokens.h>

#include <sitka/theme/Theme.h>
#include <cedar/utils/Log.h>

#include <array>
#include <utility>

namespace theme {

	namespace {
		constexpr std::array<sitka::FontFamilyName, 3> kFontFamilyNames{{
			{.name = "display", .family = fontDisplay},
			{.name = "body", .family = fontUi},
			{.name = "mono", .family = fontMono},
		}};
	} // namespace

	std::span<const sitka::FontFamilyName> fontFamilyNames() {
		return kFontFamilyNames;
	}

	std::optional<sitka::ColorToken> colorNamed(std::string_view name) {
		constexpr std::string_view kPrefix = "theme.color.";
		const sitka::TokenTable&   table = tokenTable();
		for (std::size_t index = 0; index < table.tokens.size(); ++index) {
			const sitka::TokenEntry& entry = table.tokens[index];
			if (entry.type == sitka::dtcg::TokenType::Color && entry.path.size() == kPrefix.size() + name.size() &&
				entry.path.starts_with(kPrefix) && entry.path.ends_with(name)) {
				return sitka::ColorToken{.table = &table, .index = static_cast<std::uint32_t>(index)};
			}
		}
		return std::nullopt;
	}

	void apply(sitka::Context& context) {
		sitka::ThemeLoad load = sitka::Theme::load({.tokens = &tokenTable(), .fontFamilies = fontFamilyNames()});
		for (const sitka::dtcg::Diagnostic& diagnostic : load.diagnostics) {
			// The infos are the ui styles worldsim restyles on purpose (styles.button, styles.tab and the rest).
			if (diagnostic.severity == sitka::dtcg::Diagnostic::Severity::Info) {
				LOG_DEBUG(UI, "theme: %s: %s", diagnostic.path.c_str(), diagnostic.message.c_str());
			} else {
				LOG_WARNING(UI, "theme: %s: %s", diagnostic.path.c_str(), diagnostic.message.c_str());
			}
		}
		context.setTheme(std::move(load.theme));
		context.icons().add(iconAtlas());
	}

} // namespace theme
