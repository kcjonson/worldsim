// Finding a config folder's files in load order.

#include "assets/ConfigFiles.h"

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

	class ConfigFilesTest : public ::testing::Test {
	  protected:
		void touch(const std::string& name) {
			std::filesystem::create_directories((folder / name).parent_path());
			std::ofstream file(folder / name);
		}

		std::vector<std::string> relativeNames(const assets::ConfigFiles& found) const {
			std::vector<std::string> names;
			for (const std::filesystem::path& file : found.files) {
				names.push_back(std::filesystem::relative(file, folder).generic_string());
			}
			return names;
		}

		test_support::TempFolder temporary{"config-files"};
		std::filesystem::path	 folder = temporary.path();
	};

} // namespace

TEST_F(ConfigFilesTest, TheFoldersOwnFilesComeFirstThenSubfoldersInPathOrder) {
	touch("zeta.xml");
	touch("alpha.xml");
	touch("mods/b/late.xml");
	touch("mods/a/early.xml");
	touch("aaa/first.xml");
	touch("notes.txt");

	const assets::ConfigFiles found = assets::configFilesIn(folder);
	ASSERT_FALSE(found.error.has_value()) << *found.error;
	EXPECT_EQ(
		relativeNames(found),
		(std::vector<std::string>{"alpha.xml", "zeta.xml", "aaa/first.xml", "mods/a/early.xml", "mods/b/late.xml"})
	);
}

TEST_F(ConfigFilesTest, ATrailingSeparatorOnTheFolderKeepsItsOwnFilesFirst) {
	touch("zeta.xml");
	touch("aaa/first.xml");

	const assets::ConfigFiles found = assets::configFilesIn(folder / "");
	ASSERT_FALSE(found.error.has_value()) << *found.error;
	EXPECT_EQ(relativeNames(found), (std::vector<std::string>{"zeta.xml", "aaa/first.xml"}));
}

TEST_F(ConfigFilesTest, AFileIsNamedRelativeToItsFolderWithForwardSlashes) {
	touch("mods/later.xml");
	EXPECT_EQ(assets::configFileName(folder / "mods" / "later.xml", folder), "mods/later.xml");
}

#ifdef _WIN32
TEST_F(ConfigFilesTest, ANameTheSystemsEncodingCantHoldIsAnErrorNamingTheFolder) {
	const std::wstring half = L"\xD83C"; // of a surrogate pair, which no code page holds
	touch("alpha.xml");
	std::ofstream(folder / (half + L".txt")) << "notes";
	EXPECT_FALSE(assets::configFilesIn(folder).error.has_value()) << "a file that isn't read may have any name";

	for (const std::filesystem::path& unnamed : {folder / (half + L".xml"), folder / half}) {
		if (unnamed.has_extension()) {
			std::ofstream(unnamed) << "<Recipes/>";
		} else {
			std::filesystem::create_directory(unnamed);
		}
		const assets::ConfigFiles found = assets::configFilesIn(folder);
		EXPECT_EQ(
			found.error.value_or(""),
			folder.generic_string() + ": a file or folder in it has a name the system's encoding can't hold, so the game can't open it; rename it"
		);
		EXPECT_TRUE(found.files.empty());
		std::filesystem::remove(unnamed);
	}
}
#endif

TEST_F(ConfigFilesTest, AMissingFolderIsAnError) {
	const assets::ConfigFiles found = assets::configFilesIn(folder / "missing");
	ASSERT_TRUE(found.error.has_value());
	EXPECT_NE(found.error->find("not a folder"), std::string::npos) << *found.error;
	EXPECT_TRUE(found.files.empty());
}
