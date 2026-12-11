#include "scenes/game/dev/ViewConfigCommand.h"

#include <assets/ConstructionRegistry.h>
#include <assets/ViewConfig.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace {

	std::filesystem::path shippedConfig() {
		return test_support::repoRoot() / "assets" / "config";
	}

	std::string readFile(const std::filesystem::path& path) {
		std::ifstream file(path);
		return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
	}

	class DevCommandHandler : public ::testing::Test {
	  protected:
		void SetUp() override {
			std::filesystem::create_directories(temporary.path() / "rendering");
			std::filesystem::create_directories(temporary.path() / "construction");
			std::filesystem::copy_file(
				shippedConfig() / "rendering" / "view.xml", temporary.path() / "rendering" / "view.xml", std::filesystem::copy_options::overwrite_existing
			);
			ASSERT_TRUE(assets::GameViewConfig::Get().loadFromFile(shippedConfig(), "rendering/view.xml"));
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((shippedConfig() / "construction").string()));
		}
		void TearDown() override { assets::ConstructionRegistry::Get().clear(); }

		/// The shipped rendering.xml with its glass colour replaced, as the copy the reload reads.
		void writeRendering(const std::string& glassColor) {
			std::string			   text = readFile(shippedConfig() / "construction" / "rendering.xml");
			const std::string	   shipped = "<glassColor>#8FCCF2B8</glassColor>";
			const std::size_t	   at = text.find(shipped);
			ASSERT_NE(at, std::string::npos);
			text.replace(at, shipped.size(), "<glassColor>" + glassColor + "</glassColor>");
			std::ofstream(temporary.path() / "construction" / "rendering.xml") << text;
		}

		test_support::TempFolder temporary{"view-config-command"};
	};

	TEST_F(DevCommandHandler, ViewConfigReloadsRendering) {
		const std::uint64_t revision = assets::ConstructionRegistry::Get().renderingRevision();

		writeRendering("#FF0000FF");
		const world_sim::ViewConfigAnswer taken = world_sim::reloadViewConfigs(temporary.path());
		EXPECT_TRUE(taken.refusal.empty()) << taken.refusal;
		EXPECT_NE(taken.fields.find("\"renderingChanged\":[\"Opening glassColor\"]"), std::string::npos) << taken.fields;
		EXPECT_NE(taken.fields.find("\"changed\":[]"), std::string::npos) << taken.fields;
		EXPECT_EQ(assets::ConstructionRegistry::Get().renderingRevision(), revision + 1);
		EXPECT_FLOAT_EQ(assets::ConstructionRegistry::Get().rendering().opening.glassColor.r, 1.0F);

		// A bad colour is refused by name and the running look stays.
		writeRendering("#FF00");
		const world_sim::ViewConfigAnswer refused = world_sim::reloadViewConfigs(temporary.path());
		EXPECT_NE(refused.refusal.find("glassColor must be a colour"), std::string::npos) << refused.refusal;
		EXPECT_NE(refused.refusal.find("construction/rendering.xml kept its running config"), std::string::npos) << refused.refusal;
		EXPECT_EQ(assets::ConstructionRegistry::Get().renderingRevision(), revision + 1);
		EXPECT_FLOAT_EQ(assets::ConstructionRegistry::Get().rendering().opening.glassColor.r, 1.0F);
	}

} // namespace
