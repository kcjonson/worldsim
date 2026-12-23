// Reading assets/config/outfits (docs/technical/outfits.md, "The file").

#include "OutfitLoader.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <variant>
#include <vector>

namespace outfits {

	namespace {

		class OutfitLoaderTest : public ::testing::Test {
		  protected:
			void write(const std::string& name, const std::string& text) const {
				const std::filesystem::path path = folder.path() / name;
				std::filesystem::create_directories(path.parent_path());
				std::ofstream(path) << "<Outfits>" << text << "</Outfits>";
			}
			[[nodiscard]] OutfitsLoad load() const {
				return loadOutfits(folder.path(), {.garments = garments, .materials = materials, .colors = colors, .activityRows = rows});
			}
			/// The one error of a colony whose only set is `set`.
			[[nodiscard]] std::string errorOf(const std::string& set) const {
				write("a.xml", choosing + "<outfit name=\"Everyday\">" + set + "</outfit>");
				const OutfitsLoad loaded = load();
				EXPECT_TRUE(loaded.outfits.empty());
				return loaded.errors.size() == 1 ? loaded.errors.front() : std::to_string(loaded.errors.size()) + " errors";
			}

			test_support::TempFolder folder{"outfit-loader"};
			std::vector<std::string> garments = {"LongCoat"};
			std::vector<std::string> materials = {"WoolCloth"};
			std::vector<std::string> colors = {"Olive"};
			std::vector<std::string> rows = {"gathering", "fell_trees"};
			const std::string		 choosing = R"(<choosing farthest="100" toHand="10" ownWorth="50" changeWorth="25"/>)";
		};

		TEST_F(OutfitLoaderTest, TheShippedFileHasOneOutfitWithOneSetThatAlwaysApplies) {
			const OutfitsLoad shipped = loadOutfits(test_support::repoRoot() / "assets" / "config" / "outfits", {});
			ASSERT_EQ(shipped.errors, std::vector<std::string>{});
			ASSERT_EQ(shipped.outfits.size(), 1U);
			EXPECT_EQ(shipped.outfits[0].name, "Everyday");
			ASSERT_EQ(shipped.outfits[0].sets.size(), 1U);
			const OutfitSet& everyday = shipped.outfits[0].sets[0];
			EXPECT_TRUE(std::holds_alternative<WhenAlways>(everyday.condition));
			EXPECT_FALSE(everyday.only);
			EXPECT_EQ(everyday.entries.size(), 9U);
			for (const Entry& entry : everyday.entries) {
				using assets::GarmentLayer;
				EXPECT_NE(entry.spot.layer, GarmentLayer::Armour);
				EXPECT_EQ(entry.worn == WornWhen::AsNeeded, entry.spot.layer == GarmentLayer::Over);
				EXPECT_EQ(entry.worn == WornWhen::IfToHand, entry.spot.layer == GarmentLayer::Underwear);
			}
			EXPECT_GT(shipped.choosing.farthest, shipped.choosing.ownWorth);
		}

		TEST_F(OutfitLoaderTest, ReadsEveryKindOfConditionAndEntry) {
			write("a.xml", choosing + R"(<outfit name="Woodcutters">
				<set when="doing" row="fell_trees"><wear place="body" layer="Over" worn="asNeeded">
					<any kind="coat" material="WoolCloth" color="Olive"/><any garment="LongCoat"/></wear></set>
				<set when="sleeping" only="true"><wear place="legs" layer="Clothes"><nothing/></wear><wear place="back"><any/></wear></set>
			</outfit>)");
			write("mod/b.xml", R"(<outfit name="Miners"><set when="always"/></outfit>)");
			const OutfitsLoad loaded = load();
			ASSERT_EQ(loaded.errors, std::vector<std::string>{});
			ASSERT_EQ(loaded.outfits.size(), 2U);
			EXPECT_EQ(loaded.outfits[1].name, "Miners");
			const std::vector<OutfitSet>& sets = loaded.outfits[0].sets;
			EXPECT_EQ(std::get<WhenDoing>(sets[0].condition).row, "fell_trees");
			const WearAnyOf coats{
				.choices =
					{
						{.kind = "coat", .garment = {}, .material = "WoolCloth", .color = "Olive"},
						{.kind = {}, .garment = "LongCoat", .material = {}, .color = {}},
					}
			};
			EXPECT_EQ(std::get<WearAnyOf>(sets[0].entries.at(0).wear), coats);
			EXPECT_EQ(sets[0].entries.at(0).worn, WornWhen::AsNeeded);
			EXPECT_TRUE(sets[1].only);
			EXPECT_TRUE(std::holds_alternative<WhenSleeping>(sets[1].condition));
			EXPECT_TRUE(std::holds_alternative<WearNothing>(sets[1].entries.at(0).wear));
			EXPECT_FALSE(sets[1].entries.at(1).spot.layer.has_value());
			EXPECT_FLOAT_EQ(loaded.choosing.changeWorth, 25.0F);
		}

		TEST_F(OutfitLoaderTest, NamesTheFileThePlaceAndWhatIsWrong) {
			const std::string set = "a.xml: <outfit name=\"Everyday\"> set 1 ";
			EXPECT_EQ(errorOf(R"(<set when="raining"/>)"), set + "when must be always, doing, or sleeping, got \"raining\"");
			EXPECT_EQ(errorOf(R"(<set when="doing" row="felling"/>)"), set + "row \"felling\" names no row of the work table");
			EXPECT_EQ(errorOf(R"(<set when="always" row="gathering"/>)"), set + "row is only for when=\"doing\"");
			const std::string wear = R"(<set when="always"><wear place="body" layer="Over">)";
			const std::string coat = set + "<wear place=\"body\" layer=\"Over\"> ";
			EXPECT_EQ(errorOf(wear + "</wear></set>"), coat + "must hold either <nothing/> or one <any> or more");
			EXPECT_EQ(errorOf(wear + "<nothing/><any/></wear></set>"), coat + "must hold either <nothing/> or one <any> or more");
			EXPECT_EQ(errorOf(wear + R"(<any garment="LongCote"/></wear></set>)"), coat + "<any> garment \"LongCote\" names no garment");
			EXPECT_EQ(errorOf(wear + R"(<any material="Wol"/></wear></set>)"), coat + "<any> material \"Wol\" names no item");
			EXPECT_EQ(errorOf(wear + R"(<any color="Olvie"/></wear></set>)"), coat + "<any> color \"Olvie\" names no item's <color>");
			EXPECT_EQ(
				errorOf(wear + R"(<any kind="Coat"/></wear></set>)"),
				coat + "<any> kind is lower-case words, one space between two, got \"Coat\""
			);
			for (const std::string kind : {"work_gloves", "coat2", "coat,jacket", "work  gloves", " coat"}) {
				EXPECT_EQ(
					errorOf(wear + "<any kind=\"" + kind + "\"/></wear></set>"),
					coat + "<any> kind is lower-case words, one space between two, got \"" + kind + "\""
				);
			}
			EXPECT_EQ(errorOf(wear + "<any><kind/></any></wear></set>"), coat + "<any>: unknown element <kind>");
			EXPECT_EQ(errorOf(wear + "<nothing><any/></nothing></wear></set>"), coat + "<nothing>: unknown element <any>");
			EXPECT_EQ(
				errorOf(wear + R"(<any kind="coat" garment="LongCoat"/></wear></set>)"), coat + "<any> takes a kind or a garment, not both"
			);
			EXPECT_EQ(
				errorOf(R"(<set when="always"><wear place="back" layer="Over"><any/></wear></set>)"),
				set + "<wear place=\"back\" layer=\"Over\"> layer: the back has none"
			);
			EXPECT_EQ(
				errorOf(R"(<set when="always"><wear place="body"><any/></wear></set>)"),
				set + "<wear place=\"body\"> layer must be one of Underwear, Clothes, Over, Armour"
			);
			EXPECT_EQ(
				errorOf(
					R"(<set when="always"><wear place="feet" layer="Clothes"><any/></wear><wear place="feet" layer="Clothes"><any/></wear></set>)"
				),
				set + "<wear place=\"feet\" layer=\"Clothes\"> is given twice"
			);
			EXPECT_EQ(errorOf(R"(<set when="always" only="yes"/>)"), set + "only must be true or false, got \"yes\"");
		}

		TEST_F(OutfitLoaderTest, NeedsAnOutfitAndTheChoosingNumbersOnce) {
			write("a.xml", choosing);
			EXPECT_EQ(load().errors, std::vector<std::string>{"no file has an <outfit>, and everyone follows one"});
			write("a.xml", R"(<outfit name="Everyday"><set when="always"/></outfit>)");
			EXPECT_EQ(load().errors, std::vector<std::string>{"no file has <choosing>"});
			write("a.xml", choosing + R"(<outfit name="Everyday"><set when="always"/></outfit>)");
			write("b.xml", choosing);
			EXPECT_EQ(load().errors, std::vector<std::string>{"b.xml: <choosing> is given twice"});
			std::filesystem::remove(folder.path() / "b.xml");
			write(
				"a.xml",
				R"(<choosing farthest="100" toHand="10" ownWorth="50" changeWorth="25"><near/></choosing><outfit name="Everyday"><set when="always"/></outfit>)"
			);
			EXPECT_EQ(load().errors, std::vector<std::string>{"a.xml: <choosing>: unknown element <near>"});
		}

	} // namespace

} // namespace outfits
