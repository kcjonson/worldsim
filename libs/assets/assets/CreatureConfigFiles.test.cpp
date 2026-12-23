// Finding a creature folder's config files by their root element, and the one error each fault gives.

#include "assets/CreatureConfigFiles.h"

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace assets;

namespace {

	class CreatureConfigFilesTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			std::filesystem::create_directories(folder);
			write(
				"Cow.xml",
				"<AssetDefinitions><AssetDef><defName>Cow</defName><motion>walk.motion.xml</motion></AssetDef></AssetDefinitions>"
			);
			write("walk.motion.xml", "<Motion/>");
			write("mood.xml", "<Mood/>");
			write("memory.xml", "<Memory/>");
			write("traits.xml", "<Traits/>");
			write("attributes.xml", "<Attributes/>");
		}

		void write(const std::string& name, const std::string& body) const { std::ofstream(folder / name) << body; }

		/// The folder's one error; fails the test when there is not exactly one.
		[[nodiscard]] std::string onlyError() const {
			const CreatureConfigFiles found = creatureConfigFiles(folder);
			EXPECT_EQ(found.errors.size(), 1U) << ::testing::PrintToString(found.errors);
			return found.errors.size() == 1 ? found.errors.front() : std::string();
		}

		static std::vector<std::string> names(const std::vector<std::filesystem::path>& files) {
			std::vector<std::string> named;
			for (const std::filesystem::path& file : files) {
				named.push_back(file.filename().string());
			}
			return named;
		}

		test_support::TempFolder temporary{"creature-config"};
		std::filesystem::path	 root = temporary.path();
		std::filesystem::path	 folder = root / "creatures" / "Cow";
	};

	constexpr const char* kRoots = "(<Mood>, <Memory>, <Traits>, <Attributes>, <creature>, <behavior>)";

} // namespace

#ifdef _WIN32
TEST_F(CreatureConfigFilesTest, ANameTheSystemsEncodingCantHoldIsAnErrorNamingItsFolder) {
	const std::wstring half = L"\xD83C"; // of a surrogate pair, which no code page holds
	std::ofstream(folder / (half + L".xml")) << "<Traits/>";
	EXPECT_EQ(onlyError(), "[creatures] creatures/Cow: a file or folder in it has a name the system's encoding can't hold, so the game can't open it; rename it");
	const CreatureConfigFiles unnamed = creatureConfigFiles(root / "creatures" / half);
	ASSERT_EQ(unnamed.errors.size(), 1U);
	EXPECT_TRUE(unnamed.errors.front().ends_with("/creatures: a creature's folder here has a name the system's encoding can't hold, so the game can't open it; rename it"))
		<< unnamed.errors.front();
}
#endif

TEST_F(CreatureConfigFilesTest, EachFileGoesToItsRootsListInFileNameOrder) {
	write("a-more-traits.xml", "<!-- a comment first --><Traits/>");
	write("notes.txt", "not xml");
	write("herd.xml", "<creature/>");
	write("being_milked.xml", "<behavior/>");
	write("grazing.xml", "<behavior/>");

	const CreatureConfigFiles found = creatureConfigFiles(folder);
	EXPECT_TRUE(found.errors.empty()) << ::testing::PrintToString(found.errors);
	EXPECT_EQ(names(found.creature), (std::vector<std::string>{"herd.xml"}));
	EXPECT_EQ(names(found.behaviors), (std::vector<std::string>{"being_milked.xml", "grazing.xml"}));
	EXPECT_EQ(names(found.traits), (std::vector<std::string>{"a-more-traits.xml", "traits.xml"}));
	EXPECT_EQ(names(found.mood), (std::vector<std::string>{"mood.xml"}));
	EXPECT_EQ(names(found.memory), (std::vector<std::string>{"memory.xml"}));
	EXPECT_EQ(names(found.attributes), (std::vector<std::string>{"attributes.xml"}));
	EXPECT_EQ(found.folder, folder);
}

TEST_F(CreatureConfigFilesTest, TheDefinitionAndItsMotionFileAreNotConfig) {
	const CreatureConfigFiles found = creatureConfigFiles(folder / "");
	EXPECT_TRUE(found.errors.empty()) << ::testing::PrintToString(found.errors);
	EXPECT_EQ(names(found.mood), (std::vector<std::string>{"mood.xml"}));
}

TEST_F(CreatureConfigFilesTest, AnotherRootIsOneErrorNamingTheFile) {
	write("herd.xml", "<Herd/>");
	EXPECT_EQ(onlyError(), std::string("[creatures] herd.xml: the root element <Herd> is not one a creature folder holds ") + kRoots);
}

TEST_F(CreatureConfigFilesTest, ABrokenOrMisRootedMoodFileIsOneErrorNamingIt) {
	write("mood.xml", "<Mood><Easing pointsPerGameHour=\"5\">");
	EXPECT_EQ(onlyError().rfind("[creatures] mood.xml: not readable XML: ", 0), 0U);

	write("mood.xml", "<Mod/>");
	EXPECT_EQ(onlyError(), std::string("[creatures] mood.xml: the root element <Mod> is not one a creature folder holds ") + kRoots);

	write("mood.xml", "<Mood/>");
	write("memory.xml", "<Memory>");
	EXPECT_EQ(onlyError().rfind("[creatures] memory.xml: not readable XML: ", 0), 0U);
}

TEST_F(CreatureConfigFilesTest, AKindWithNoFileIsNoFaultOfTheFoldersButMissingKindsNamesIt) {
	std::filesystem::remove(folder / "attributes.xml");
	std::filesystem::remove(folder / "traits.xml");
	const CreatureConfigFiles found = creatureConfigFiles(folder);
	EXPECT_TRUE(found.errors.empty()) << ::testing::PrintToString(found.errors);
	EXPECT_EQ(
		missingKinds(found),
		(std::vector<std::string>{
			"[creatures] creatures/Cow: no file has a <Traits> root",
			"[creatures] creatures/Cow: no file has a <Attributes> root",
		})
	);
}

TEST_F(CreatureConfigFilesTest, AFolderWithOnlyItsDefinitionIsClean) {
	for (const char* name : {"mood.xml", "memory.xml", "traits.xml", "attributes.xml"}) {
		std::filesystem::remove(folder / name);
	}
	write("cow.svg", "<svg/>");
	const CreatureConfigFiles found = creatureConfigFiles(folder);
	EXPECT_TRUE(found.errors.empty()) << ::testing::PrintToString(found.errors);
	EXPECT_EQ(missingKinds(found).size(), 4U);
}

TEST_F(CreatureConfigFilesTest, ASecondMoodFileIsOneError) {
	write("z-mood.xml", "<Mood/>");
	EXPECT_EQ(onlyError(), "[creatures] creatures/Cow: more than one file has a <Mood> root: mood.xml, z-mood.xml");
}

TEST_F(CreatureConfigFilesTest, ASubfolderIsAnErrorNamingIt) {
	std::filesystem::create_directories(folder / "mods");
	std::ofstream(folder / "mods" / "traits.xml") << "<Traits/>";
	EXPECT_EQ(onlyError(), "[creatures] mods: a subfolder, which a creature folder may not have");
}

TEST_F(CreatureConfigFilesTest, AnUnreadableDefinitionIsTheOneError) {
	write("Cow.xml", "<AssetDefinitions><AssetDef>");
	const std::string error = onlyError();
	EXPECT_EQ(error.rfind("[creatures] Cow.xml: not readable XML: ", 0), 0U) << error;
	EXPECT_EQ(error.find("walk.motion.xml"), std::string::npos) << "nothing derived from the definition it could not read";
}

TEST_F(CreatureConfigFilesTest, AMissingFolderIsAnError) {
	const CreatureConfigFiles found = creatureConfigFiles(folder / "missing");
	ASSERT_EQ(found.errors.size(), 1U);
	EXPECT_EQ(found.errors.front(), "[creatures] Cow/missing: not a folder");
}

TEST_F(CreatureConfigFilesTest, AMissingOrSecondMemoryFileIsOneError) {
	std::filesystem::remove(folder / "memory.xml");
	const CreatureConfigFiles found = creatureConfigFiles(folder);
	EXPECT_TRUE(found.errors.empty()) << ::testing::PrintToString(found.errors);
	EXPECT_EQ(missingKinds(found), (std::vector<std::string>{"[creatures] creatures/Cow: no file has a <Memory> root"}));

	write("memory.xml", "<Memory/>");
	write("more-memory.xml", "<Memory/>");
	EXPECT_EQ(onlyError(), "[creatures] creatures/Cow: more than one file has a <Memory> root: memory.xml, more-memory.xml");
}

TEST_F(CreatureConfigFilesTest, AMissingDefinitionIsTheOneError) {
	std::filesystem::remove(folder / "Cow.xml");
	EXPECT_EQ(onlyError(), "[creatures] Cow.xml: missing; it is the creature's definition");

	write("cow.xml", "<AssetDefinitions/>");
	EXPECT_EQ(onlyError(), "[creatures] Cow.xml: missing; it is the creature's definition") << "matched by exact name on every platform";
}

TEST_F(CreatureConfigFilesTest, DefinitionsInAnotherFileSayTheFileIsNamedForItsFolder) {
	write("Cow-old.xml", "<AssetDefinitions/>");
	EXPECT_EQ(
		onlyError(),
		"[creatures] Cow-old.xml: asset definitions outside the definition file, which is named for its folder exactly (Cow.xml)"
	);
}

TEST_F(CreatureConfigFilesTest, AMotionFileTheDefinitionNoLongerNamesSaysSo) {
	write("Cow.xml", "<AssetDefinitions><AssetDef><defName>Cow</defName></AssetDef></AssetDefinitions>");
	EXPECT_EQ(onlyError(), "[creatures] walk.motion.xml: a motion file the definition does not name in a <motion> element");
}

TEST_F(CreatureConfigFilesTest, TwoFaultsAreTwoErrors) {
	write("herd.xml", "<Herd/>");
	std::filesystem::create_directories(folder / "mods");
	const CreatureConfigFiles found = creatureConfigFiles(folder);
	EXPECT_EQ(
		found.errors,
		(std::vector<std::string>{
			"[creatures] mods: a subfolder, which a creature folder may not have",
			std::string("[creatures] herd.xml: the root element <Herd> is not one a creature folder holds ") + kRoots,
		})
	);
}

TEST_F(CreatureConfigFilesTest, FilesTheFigureNamesAreSkipped) {
	write(
		"Cow.xml",
		"<AssetDefinitions><AssetDef><defName>Cow</defName>"
		"<figure skeleton=\"skeleton.xml\" body=\"body.xml\" clips=\"clips.xml\" face=\"face.xml\" hair=\"hair.xml\"/></AssetDef></AssetDefinitions>"
	);
	for (const char* file : {"skeleton.xml", "body.xml", "clips.xml", "face.xml", "hair.xml"}) {
		write(file, "<Anything/>");
	}
	// The motion file is no longer named, so it is the one unknown root left.
	EXPECT_NE(onlyError().find("walk.motion.xml"), std::string::npos);
}
