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
			std::filesystem::copy_file(
				shippedConfig() / "construction" / "materials.xml", temporary.path() / "construction" / "materials.xml",
				std::filesystem::copy_options::overwrite_existing
			);
			ASSERT_TRUE(assets::GameViewConfig::Get().loadFromFile(shippedConfig(), "rendering/view.xml"));
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((shippedConfig() / "construction").string()));
		}
		void TearDown() override {
			assets::ConstructionRegistry::Get().clear();
			EXPECT_TRUE(assets::GameViewConfig::Get().loadFromFile(shippedConfig(), "rendering/view.xml"));
		}

		/// The shipped rendering.xml with its glass colour replaced, as the copy the reload reads.
		void writeRendering(const std::string& glassColor) {
			std::string			   text = readFile(shippedConfig() / "construction" / "rendering.xml");
			const std::string	   shipped = "<glassColor>#8FCCF2B8</glassColor>";
			const std::size_t	   at = text.find(shipped);
			ASSERT_NE(at, std::string::npos);
			text.replace(at, shipped.size(), "<glassColor>" + glassColor + "</glassColor>");
			std::ofstream(temporary.path() / "construction" / "rendering.xml") << text;
		}

		/// The shipped materials.xml with Wood's floor colour replaced, as the copy the reload reads.
		void writeMaterials(const std::string& floorColor) {
			std::string		  text = readFile(shippedConfig() / "construction" / "materials.xml");
			const std::string shipped = "<color>#A8764BFF</color>";
			const std::size_t at = text.find(shipped);
			ASSERT_NE(at, std::string::npos);
			text.replace(at, shipped.size(), "<color>" + floorColor + "</color>");
			std::ofstream(temporary.path() / "construction" / "materials.xml") << text;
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
		EXPECT_NE(taken.fields.find("\"patternsChanged\":[]"), std::string::npos) << taken.fields;
		EXPECT_EQ(assets::ConstructionRegistry::Get().renderingRevision(), revision + 1);
		EXPECT_FLOAT_EQ(assets::ConstructionRegistry::Get().rendering().opening.glassColor.r, 1.0F);

		// A bad colour is refused by name and the running look stays.
		writeRendering("#FF00");
		const world_sim::ViewConfigAnswer refused = world_sim::reloadViewConfigs(temporary.path());
		EXPECT_NE(refused.refusal.find("glassColor must be a colour"), std::string::npos) << refused.refusal;
		EXPECT_NE(refused.refusal.find("construction/rendering.xml kept its running config"), std::string::npos) << refused.refusal;
		EXPECT_EQ(assets::ConstructionRegistry::Get().renderingRevision(), revision + 1);
		EXPECT_FLOAT_EQ(assets::ConstructionRegistry::Get().rendering().opening.glassColor.r, 1.0F);

		// A good view.xml beside a bad rendering.xml: the first is taken, the second refused, and the answer says both.
		std::string view = readFile(temporary.path() / "rendering" / "view.xml");
		const std::string taper = "taperFraction=\"0.2\"";
		const std::size_t at = view.find(taper);
		ASSERT_NE(at, std::string::npos);
		view.replace(at, taper.size(), "taperFraction=\"0.3\"");
		std::ofstream(temporary.path() / "rendering" / "view.xml") << view;
		const world_sim::ViewConfigAnswer mixed = world_sim::reloadViewConfigs(temporary.path());
		EXPECT_NE(mixed.refusal.find("view.xml was taken, changing 1 key(s)"), std::string::npos) << mixed.refusal;
		EXPECT_NE(mixed.refusal.find("construction/rendering.xml kept its running config"), std::string::npos) << mixed.refusal;
		EXPECT_FLOAT_EQ(assets::GameViewConfig::Get().config().walls.taperFraction, 0.3F);
		EXPECT_EQ(assets::ConstructionRegistry::Get().renderingRevision(), revision + 1);
	}

	TEST_F(DevCommandHandler, ViewConfigReloadsPatterns) {
		const std::uint64_t revision = assets::ConstructionRegistry::Get().renderingRevision();
		const std::uint64_t floorRevision = assets::ConstructionRegistry::Get().floorPatternRevision();
		const auto			wood = []() { return assets::ConstructionRegistry::Get().getMaterial("Wood"); };
		writeRendering("#8FCCF2B8");

		// The floor's colour changes and the wall's does not.
		writeMaterials("#3060C0FF");
		const world_sim::ViewConfigAnswer taken = world_sim::reloadViewConfigs(temporary.path());
		EXPECT_TRUE(taken.refusal.empty()) << taken.refusal;
		EXPECT_NE(taken.fields.find("\"patternsChanged\":[\"Wood floor palette\"]"), std::string::npos) << taken.fields;
		EXPECT_NE(taken.fields.find("\"renderingChanged\":[]"), std::string::npos) << taken.fields;
		EXPECT_NE(taken.fields.find("\"floorPatternRevision\":" + std::to_string(floorRevision + 1)), std::string::npos) << taken.fields;
		EXPECT_EQ(assets::ConstructionRegistry::Get().renderingRevision(), revision) << "a floor's colour is no wall's";
		EXPECT_EQ(assets::ConstructionRegistry::Get().floorPatternRevision(), floorRevision + 1);
		EXPECT_EQ(wood()->floorPattern.palette.front().b, 0xC0);
		EXPECT_EQ(wood()->wallPattern.palette.front().r, 0xC8);

		// A bad colour is refused by name and the running patterns stay.
		writeMaterials("#3060");
		const world_sim::ViewConfigAnswer refused = world_sim::reloadViewConfigs(temporary.path());
		EXPECT_NE(refused.refusal.find("<Material name=\"Wood\"> <pattern> <palette> color must be a colour"), std::string::npos) << refused.refusal;
		EXPECT_NE(refused.refusal.find("construction/materials.xml kept its running patterns"), std::string::npos) << refused.refusal;
		EXPECT_EQ(assets::ConstructionRegistry::Get().floorPatternRevision(), floorRevision + 1);
		EXPECT_EQ(wood()->floorPattern.palette.front().b, 0xC0);
	}

} // namespace
