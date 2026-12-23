// The shipped font atlases, loaded as the apps' App::create loads them but on the null backend, so no GL. Every
// family has to load its own atlas (one that fails draws with the default, silently), and no glyph
// may sit closer to its cell's edge than its quad reads, or it draws slivers of its neighbours:
// salal's FontRenderer::crampedGlyphs, the check tools/generate_sdf_atlas leaves room for. The
// atlases are the font-atlas target's output in fonts/, which theme-tests depends on. Each also holds the
// Latin-1 glyphs the HUD draws (the "2" of "/m²", the degree sign, the multiplication sign): the text
// engine lays out by code point, and a glyph the atlas lacks draws as "??". And each has a distance range
// of at least a sixth of its size, the bound cedar warns below at every start.

#include "BaseShader.h"
#include <cedar/backend/NullBackend.h>
#include <cedar/font/FontRenderer.h>
#include <cedar/primitives/Primitives.h>
#include "theme/Fonts.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <cstddef>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace {

	class FontAtlasesTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			cedar::Primitives::init(std::make_unique<cedar::backend::NullBackend>(), base_shader::source());
			fonts = std::make_unique<cedar::FontRenderer>();
		}

		void TearDown() override {
			fonts.reset(); // Its atlas textures go while the backend is there
			cedar::Primitives::shutdown();
		}

		std::unique_ptr<cedar::FontRenderer> fonts;
	};

	// 0 for a name the atlas's JSON doesn't have
	double numberNamed(const std::string& json, const std::string& name) {
		const std::string key = "\"" + name + "\":";
		const size_t	  at = json.find(key);
		return at == std::string::npos ? 0.0 : std::strtod(json.c_str() + at + key.size(), nullptr);
	}

} // namespace

TEST_F(FontAtlasesTest, EveryFamilyLoadsItsOwnAtlasWithRoomAroundEveryGlyph) {
	std::vector<cedar::FontAtlasSource> sources;
	for (const cedar::FontAtlasSource& atlas : theme::kFontAtlases) {
		sources.push_back(
			{.family = atlas.family,
			 .pngPath = (test_support::repoRoot() / atlas.pngPath).string(),
			 .jsonPath = (test_support::repoRoot() / atlas.jsonPath).string()}
		);
	}
	ASSERT_TRUE(fonts->Initialize(sources, theme::fontDefault));

	const cedar::TextureHandle defaultAtlas = fonts->getAtlasTexture(theme::fontDefault);
	for (const cedar::FontAtlasSource& atlas : theme::kFontAtlases) {
		if (atlas.family != theme::fontDefault) {
			EXPECT_NE(fonts->getAtlasTexture(atlas.family), defaultAtlas)
				<< atlas.jsonPath << " didn't load; its family draws with the default";
		}
		EXPECT_EQ(fonts->crampedGlyphs(atlas.family), "") << atlas.jsonPath << ": these glyphs read past their cells";

		std::ifstream	  jsonFile(test_support::repoRoot() / atlas.jsonPath);
		std::stringstream json;
		json << jsonFile.rdbuf();
		const double size = numberNamed(json.str(), "size");
		EXPECT_GT(size, 0.0) << atlas.jsonPath << " has no size";
		EXPECT_GE(numberNamed(json.str(), "distanceRange") * 6.0, size)
			<< atlas.jsonPath << ": its distance range is too thin for small text";

		for (const int codePoint : {0x00B0, 0x00B2, 0x00D7}) {
			EXPECT_NE(json.str().find("\"unicode\":" + std::to_string(codePoint) + ","), std::string::npos)
				<< atlas.jsonPath << " has no glyph for code point " << codePoint;
		}
	}
}
