// Loading a figure's files and a garment: the shipped human reads clean, and each fault is one named problem.

#include "assets/figure/FigureLoader.h"

#include "assets/AssetDefinition.h"
#include "assets/AssetRegistry.h"
#include "assets/AssetRegistry.test.h"
#include "assets/MoodConfig.h"
#include "assets/WorkConfig.h"
#include "assets/figure/Figure.test.h"
#include "assets/figure/GarmentDrawings.test.h"
#include "assets/figure/MeasuredGarments.test.h"

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>

using namespace assets;

namespace {

	class FigureLoaderTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			std::filesystem::copy(test_support::repoRoot() / "assets" / "world" / "creatures" / "Human", folder);
		}

		/// Replaces the one `from` in `file` with `to`.
		void edit(const char* file, const std::string& from, const std::string& to) const {
			std::stringstream text;
			text << std::ifstream(folder / file, std::ios::binary).rdbuf();
			std::string		  body = text.str();
			const size_t	  at = body.find(from);
			ASSERT_NE(at, std::string::npos) << from;
			ASSERT_EQ(body.find(from, at + 1), std::string::npos) << from;
			body.replace(at, from.size(), to);
			std::ofstream(folder / file, std::ios::binary) << body;
		}

		[[nodiscard]] std::shared_ptr<const FigureDef> load() {
			document.load_file((folder / "Human.xml").string().c_str());
			return loadFigure(document.child("AssetDefinitions").child("AssetDef"), folder, "Human", report);
		}

		/// Loads, expecting no figure and a problem that says `text`.
		void expectProblem(const std::string& text) {
			EXPECT_EQ(load(), nullptr);
			bool found = false;
			std::string all;
			for (const ValidationIssue& issue : report.issues) {
				found = found || issue.message.find(text) != std::string::npos;
				all += issue.message + "\n";
			}
			EXPECT_TRUE(found) << "no problem says \"" << text << "\":\n" << all;
		}

		static std::shared_ptr<const GarmentDef> garment(const std::string& body, ValidationReport& report, const std::string& item = kGarmentItem) {
			pugi::xml_document document;
			document.load_string(("<AssetDef><defName>Vest</defName><assetType>garment</assetType>" + item + body + "</AssetDef>").c_str());
			return loadGarment(document.child("AssetDef"), "garments/Vest/Vest.xml", "Vest", report);
		}

		/// Every shipped cloth, leather, and the rest, beside what the test loads through the registry.
		void copyMaterials() const {
			const std::filesystem::path world = test_support::repoRoot() / "assets" / "world";
			std::filesystem::copy(world / "materials", temporary.path() / "materials", std::filesystem::copy_options::recursive);
			AssetRegistry::Get().setSharedScriptsPath(world.parent_path() / "shared" / "scripts");
		}

		/// An item def something is made of.
		static AssetDefinition material(const std::string& name, const std::string& group, std::optional<ItemProperties::Color> color) {
			AssetDefinition def;
			def.defName = name;
			def.itemProperties = ItemProperties{.color = std::move(color)};
			def.placement.groups = {group};
			return def;
		}

		test_support::TempFolder temporary{"figure-loader"};
		std::filesystem::path	 folder = temporary.path() / "Human";
		pugi::xml_document		 document;
		ValidationReport		 report;
	};

} // namespace

TEST_F(FigureLoaderTest, ShippedHumanAndItsOutfitLoadClean) {
	HumanFigure human = loadHumanFigure();
	for (const ValidationIssue& issue : human.report.issues) {
		ADD_FAILURE() << issue.field << ": " << issue.message << " (" << issue.context << ")";
	}
	ASSERT_NE(human.figure, nullptr);
	const FigureDef& figure = *human.figure;
	EXPECT_EQ(figure.detailLevels, (std::vector<float>{4.0F, 8.0F, 24.0F, 48.0F, 96.0F}));
	EXPECT_EQ(figure.tessellation.ringPoints, (std::vector<int>{6, 6, 8, 12, 16}));
	EXPECT_EQ(figure.skeleton.limbs.size(), 2U);
	EXPECT_EQ(figure.skeleton.boneCount(), 8U);
	EXPECT_EQ(figure.skeleton.boneIndex("forearm"), SkeletonDef::limbBone(1, 1));
	EXPECT_EQ(figure.body.parts.size(), 8U);
	for (const char* clip : {"stand", "walk", "work", "workAtSurface", "sleep", "sit"}) {
		EXPECT_NE(figure.clip(clip), nullptr) << clip;
	}
	EXPECT_GT(figure.clip("walk")->stride, 0.0F);
	EXPECT_TRUE(figure.clip("sleep")->lying);
	EXPECT_TRUE(figure.clip("sit")->seated);
	EXPECT_FALSE(figure.clip("sit")->lying);
	EXPECT_EQ(figure.clip("workAtSurface")->hands, ClipHands::Pinned);
	for (const char* clip : {"carry", "hold"}) {
		ASSERT_NE(figure.clip(clip), nullptr) << clip;
		EXPECT_EQ(figure.clip(clip)->hands, ClipHands::Holding) << clip;
	}
	EXPECT_NE(figure.face.expression("asleep"), nullptr);
	EXPECT_FLOAT_EQ(figure.face.featureLod[static_cast<size_t>(FaceFeature::Iris)], 24.0F);
	ASSERT_NE(figure.hair.style("Bun"), nullptr);
	EXPECT_FLOAT_EQ(figure.hair.style("Bun")->marksLod, 96.0F);
	EXPECT_EQ(figure.hair.styles.size(), 7U);
	ASSERT_NE(figure.hair.style("Long"), nullptr);
	ASSERT_TRUE(figure.hair.style("Long")->fall.has_value());
	EXPECT_EQ(figure.hair.style("Long")->fall->keys.size(), 3U);
	EXPECT_FALSE(figure.hair.style("Bob")->beard);
	EXPECT_FLOAT_EQ(figure.hair.beards.chance, 0.45F);
	EXPECT_EQ(figure.hair.beards.full.masses.size(), 1U);
	ASSERT_EQ(human.settler.size(), 3U);
	addMeasuredGarments(human, temporary.path());
	// A decal's lod is the larger of its own and its piece's.
	const GarmentPieceDef& belt = human.garments.at("MeasuredCoat")->pieces.back();
	EXPECT_FLOAT_EQ(belt.lod, 24.0F);
	EXPECT_FLOAT_EQ(belt.decals.front().lod, 48.0F);
	EXPECT_EQ(belt.decals.front().colorSource, DecalColorSource::Fixed);
	EXPECT_EQ(figureFileNames(document.child("none")).size(), 0U);
	// What a body is rolled from (section 4.3).
	const BodyRanges& ranges = figure.body.ranges;
	EXPECT_FLOAT_EQ(ranges.height.from, 1.52F);
	EXPECT_FLOAT_EQ(ranges.height.to, 1.92F);
	EXPECT_FLOAT_EQ(ranges.shoulders.muscle, 0.012F);
	EXPECT_FLOAT_EQ(ranges.most(ranges.hips), 0.192F + 0.022F);
	EXPECT_FLOAT_EQ(ranges.girth.power, 1.25F);
	EXPECT_FLOAT_EQ(ranges.chest.power, 1.6F);
	EXPECT_EQ(figure.body.skins.size(), 6U);
	EXPECT_EQ(figure.body.hairColors.size(), 8U);
	EXPECT_EQ(figure.body.skins[1].toVec4(), figure.body.base.skin.toVec4());
}

TEST_F(FigureLoaderTest, ABodysRangesAndPalettesAreWhole) {
	edit("body.xml", "<height    from=\"1.52\"  to=\"1.92\"/>", "<height from=\"1.92\" to=\"1.52\"/>");
	expectProblem("<height>: 'to' is at least 'from', and 'power' is above 0");
	report = {};
	edit("body.xml", "<height from=\"1.92\" to=\"1.52\"/>", "");
	expectProblem("<ranges> has a <height>");
	report = {};
	edit("body.xml", "<girth     from=\"0\"     to=\"1\" power=\"1.25\"/>", "<girth from=\"0\" to=\"1\" muscle=\"0.1\"/><height from=\"1.52\" to=\"1.92\"/>");
	expectProblem("<girth> has an unknown attribute 'muscle'");
	report = {};
	edit("body.xml", "<palette name=\"skin\" colors=\"#F0C8A4 ", "<palette name=\"skin\" colors=\"tan ");
	expectProblem("'tan' is not #RRGGBB");
	report = {};
	edit("body.xml", "<palette name=\"hair\"", "<palette name=\"fur\"");
	expectProblem("<Body> has one <palette name=\"hair\"> of 1 to 255 colours");
}

// A term of the girth reaches over the girths the def rolls and no others.
TEST_F(FigureLoaderTest, TheBaseBodyIsOneTheRangesRoll) {
	edit("body.xml", "<base height=\"1.72\"", "<base height=\"1.95\"");
	expectProblem("<base>: 'height' is 1.95, and <ranges> rolls it from 1.52 to 1.92");
	report = {};
	edit("body.xml", "<base height=\"1.95\"", "<base height=\"1.92\"");
	edit("body.xml", "hips=\"0.168\" girth=\"0.3\"", "hips=\"0.21\" girth=\"0.3\"");
	edit("body.xml", "<girth     from=\"0\"     to=\"1\" power=\"1.25\"/>", "<girth from=\"0\" to=\"0.5\"/>");
	expectProblem("<base>: 'hips' is 0.21, and <ranges> rolls it from 0.142 to 0.203");
}

TEST_F(FigureLoaderTest, ATessellationListMatchesTheDetailLevels) {
	edit("Human.xml", "ringPoints=\"6 6 8 12 16\"", "ringPoints=\"6 8 12 16\"");
	expectProblem("'ringPoints' is one whole number a detail level (5)");
}

TEST_F(FigureLoaderTest, AFigureNeedsItsDetailLevelsWithTheReferenceDensity) {
	edit("Human.xml", "<detailLevels>4, 8, 24, 48, 96</detailLevels>", "<detailLevels>4, 8, 20, 48, 96</detailLevels>");
	expectProblem("lists the reference density, 24");
}

TEST_F(FigureLoaderTest, ALodIsADensityOfZeroOrMore) {
	edit("face.xml", "<feature name=\"iris\" lod=\"24\"/>", "<feature name=\"iris\" lod=\"-1\"/>");
	expectProblem("'lod' is a number of pixels a metre, 0 or more");
}

TEST_F(FigureLoaderTest, APartsEndKeysAreAtEveryLevel) {
	edit("body.xml", "<key at=\"1\"   width=\"ankle\" depth=\"ankle*1.08\"/>", "<key at=\"1\" width=\"ankle\" depth=\"ankle*1.08\" lod=\"24\"/>");
	expectProblem("its first and last keys have no 'lod'");
}

TEST_F(FigureLoaderTest, AClipsChannelIsOneTheSkeletonHas) {
	edit("clips.xml", "<drive channel=\"leg.out\" offset=\"4\"/>", "<drive channel=\"tail.out\" offset=\"4\"/>");
	expectProblem("'tail.out' is no channel of the skeleton");
}

TEST_F(FigureLoaderTest, ASectionNamesOnlyWhatIsNamedBeforeIt) {
	edit("body.xml", "width=\"waist\"", "width=\"girdle\"");
	expectProblem("names 'girdle', which is no body length and no value named before it");
}

TEST_F(FigureLoaderTest, AnEyeLevelAttributeIsRefusedWhereItDoesNothing) {
	edit("skeleton.xml", "across=\"hipOffset\" up=\"-0.02\"", "across=\"hipOffset\" up=\"-0.02\" eyeLevelUp=\"-0.05\"");
	expectProblem("'eyeLevelUp' is for a limb on the spine's top joint");
	report = {};
	edit("skeleton.xml", " eyeLevelUp=\"-0.05\"", "");
	edit("skeleton.xml", "<bone name=\"shin\"", "<bone eyeLevelOut=\"25\" name=\"shin\"");
	expectProblem("'eyeLevelOut' is for a bone whose 'end' is foot");
}

TEST_F(FigureLoaderTest, EveryBoneHasAPart) {
	edit("body.xml", "<part bone=\"hand\"", "<part bone=\"paw\"");
	expectProblem("the bone 'hand' has no <part>");
}

TEST_F(FigureLoaderTest, AClipsExpressionIsOneOfTheFace) {
	edit("clips.xml", "expression=\"asleep\"", "expression=\"dozing\"");
	expectProblem("'dozing' is no expression of the face");
}

TEST_F(FigureLoaderTest, AnUnknownElementOrMissingFileIsAProblem) {
	edit("hair.xml", "<marks kind=\"whorl\" lod=\"96\"/>", "<fringe length=\"0.04\"/>");
	expectProblem("has an unknown element <fringe>");
	report = {};
	std::filesystem::remove(folder / "face.xml");
	expectProblem("not readable XML");
}

TEST_F(FigureLoaderTest, AGarmentsPiecesAndColours) {
	const char* good = "<garment fits=\"Human\" wornIn=\"Tops\" materialGroup=\"cloth\"><color name=\"main\"/>"
					   "<piece bone=\"torso\" from=\"0.2\" to=\"0.9\" standOff=\"0.01 0.02\" lod=\"8\"><ring color=\"skin\" width=\"0.01\" at=\"0.5\"/></piece></garment>";
	const std::shared_ptr<const GarmentDef> vest = garment(good, report);
	ASSERT_NE(vest, nullptr);
	EXPECT_FLOAT_EQ(vest->pieces[0].standOffEnd, 0.02F);
	EXPECT_FLOAT_EQ(vest->pieces[0].decals[0].lod, 8.0F);
	EXPECT_EQ(vest->pieces[0].decals[0].colorSource, DecalColorSource::Skin);

	EXPECT_EQ(garment("<garment fits=\"Human\" wornIn=\"Tops\" materialGroup=\"cloth\"><color name=\"trim\" value=\"#112233\"/><piece bone=\"torso\" from=\"0\" to=\"1\" standOff=\"0.01\"/></garment>", report), nullptr);
	EXPECT_EQ(garment("<garment fits=\"Human\" wornIn=\"Tops\" materialGroup=\"cloth\"><color name=\"main\"/><piece bone=\"torso\" from=\"0.5\" to=\"0.2\" standOff=\"0.01\"/></garment>", report), nullptr);
	EXPECT_EQ(garment("<garment fits=\"Human\" wornIn=\"Tops\" materialGroup=\"cloth\"><color name=\"main\"/><hang from=\"hips\"/></garment>", report), nullptr);
	EXPECT_EQ(garment("", report), nullptr);
	report = {};
	EXPECT_EQ(garment("<garment fits=\"Human\" wornIn=\"Tops\"><color name=\"main\"/><piece bone=\"torso\" from=\"0\" to=\"1\" standOff=\"0.01\"/></garment>", report), nullptr);
	EXPECT_EQ(report.issues.front().message, "<garment> needs a 'materialGroup'");
	report = {};
	EXPECT_EQ(garment("<garment fits=\"Human\" wornIn=\"Tops\" materialGroup=\"cloth\"><color name=\"main\">#112233</color><piece bone=\"torso\" from=\"0\" to=\"1\" standOff=\"0.01\"/></garment>", report), nullptr);
	EXPECT_NE(report.issues.front().message.find("has text in it (#112233), which colours nothing"), std::string::npos) << report.issues.front().message;
}

TEST_F(FigureLoaderTest, AGarmentSaysHowMuchOfEachEffectItHas) {
	const auto withEffects = [&](const std::string& effects) {
		report = {};
		return garment("<garment fits=\"Human\" wornIn=\"Tops\" materialGroup=\"cloth\">" + effects + "<color name=\"main\"/><piece bone=\"torso\" from=\"0\" to=\"1\" standOff=\"0.01\"/></garment>", report);
	};
	const std::shared_ptr<const GarmentDef> vest = withEffects("<effect name=\"warmth\" value=\"2.5\"/><effect name=\"radiation\" value=\"-1\"/>");
	ASSERT_NE(vest, nullptr);
	ASSERT_EQ(vest->effects.size(), 2U);
	EXPECT_EQ(vest->effects[0].name, "warmth");
	EXPECT_FLOAT_EQ(vest->effects[0].value, 2.5F);
	for (const auto& [effects, message] : std::initializer_list<std::pair<const char*, const char*>>{
			 {"<effect value=\"1\"/>", "<effect> needs a 'name'"},
			 {"<effect name=\"warmth\"/>", "<effect name=\"warmth\"> needs a 'value'"},
			 {"<effect name=\"warmth\" value=\"1\"/><effect name=\"warmth\" value=\"2\"/>", "<garment> has two <effect name=\"warmth\">"},
		 }) {
		EXPECT_EQ(withEffects(effects), nullptr) << effects;
		ASSERT_EQ(report.issues.size(), 1U) << effects;
		EXPECT_EQ(report.issues[0].message, message);
	}
}

TEST_F(FigureLoaderTest, AGarmentStatesItsSlotsAndItsPlaceInTheTreeOfTypes) {
	const auto worn = [&](const std::string& attributes) {
		report = {};
		return garment("<garment fits=\"Human\" materialGroup=\"cloth\" " + attributes + "><color name=\"main\"/><piece bone=\"torso\" from=\"0\" to=\"1\" standOff=\"0.01\"/></garment>", report);
	};
	const std::shared_ptr<const GarmentDef> dress = worn("wornIn=\"Tops Bottoms\"");
	ASSERT_NE(dress, nullptr);
	EXPECT_EQ(dress->wornIn, (std::vector<ClothingSlot>{ClothingSlot::Tops, ClothingSlot::Bottoms}));
	EXPECT_FALSE(dress->onBack || dress->armour);
	EXPECT_TRUE(dress->everyday && dress->type.empty());
	const std::shared_ptr<const GarmentDef> pack = worn("onBack=\"true\"");
	ASSERT_NE(pack, nullptr);
	EXPECT_TRUE(pack->wornIn.empty() && pack->onBack);
	const std::shared_ptr<const GarmentDef> coat = worn("wornIn=\"Outerwear\" armour=\"true\" everyday=\"false\" type=\"Coats/Bulletproof Coats\"");
	ASSERT_NE(coat, nullptr);
	EXPECT_TRUE(coat->armour);
	EXPECT_FALSE(coat->everyday);
	EXPECT_EQ(coat->type, (std::vector<std::string>{"Coats", "Bulletproof Coats"}));
	const std::string coats = "\xE5\xA4\x96\xE5\xA5\x97"; // in Chinese, which has no capitals
	const std::shared_ptr<const GarmentDef> translated = worn("wornIn=\"Outerwear\" type=\"" + coats + "\"");
	ASSERT_NE(translated, nullptr);
	EXPECT_EQ(translated->type, std::vector<std::string>{coats});

	for (const auto& [attributes, message] : std::initializer_list<std::pair<const char*, const char*>>{
			 {"type=\"Coats\"", "<garment> needs a 'wornIn', or onBack=\"true\""},
			 {"onBack=\"false\"", "<garment> needs a 'wornIn', or onBack=\"true\""},
			 {"wornIn=\"Tops Arms\"", "'wornIn' has 'Arms', which is none of Underwear, Tops, Bottoms, Footwear, Midlayer, Belt, Outerwear, Hands, Neck, Face, Eyes, Head"},
			 {"wornIn=\"tops\"", "'wornIn' has 'tops', which is none of"},
			 {"wornIn=\"Back\"", "'wornIn' has 'Back', which is none of"},
			 {"wornIn=\"Tops Tops\"", "'wornIn' has 'Tops' twice"},
			 {"onBack=\"yes\" wornIn=\"Neck\"", "<garment>: 'onBack' is true or false (yes)"},
			 {"everyday=\"no\" wornIn=\"Tops\"", "<garment>: 'everyday' is true or false (no)"},
			 {"onBack=\"true\" type=\"Packs\"", "a garment with no 'wornIn' is in no slot's tree of types, so it has no 'type'"},
			 {"wornIn=\"Outerwear\" type=\"\"", "each starting with a capital, as in Coats/Bulletproof Coats ('')"},
			 {"wornIn=\"Outerwear\" type=\"coats\"", "('coats')"},
			 {"wornIn=\"Outerwear\" type=\"Coats/\"", "('Coats/')"},
			 {"wornIn=\"Outerwear\" type=\"Coats / Parkas\"", "('Coats / Parkas')"},
			 {"wornIn=\"Outerwear\" type=\"Long  Coats\"", "('Long  Coats')"},
			 {"wornIn=\"Tops\" layer=\"Over\"", "has an unknown attribute 'layer'"},
		 }) {
		EXPECT_EQ(worn(attributes), nullptr) << attributes;
		ASSERT_EQ(report.issues.size(), 1U) << attributes;
		EXPECT_NE(report.issues[0].message.find(message), std::string::npos) << report.issues[0].message;
		EXPECT_NE(report.issues[0].context.find("Vest.xml"), std::string::npos) << "it names the file";
	}
}

// A garment is a thing somebody holds, stores, and owns: one whose def isn't such an item isn't loaded.
TEST_F(FigureLoaderTest, AGarmentThatIsNoOneHandItemOfClothingIsNotLoaded) {
	const std::string vest = "<garment fits=\"Human\" wornIn=\"Tops\" materialGroup=\"cloth\"><color name=\"main\"/>"
							 "<piece bone=\"torso\" from=\"0\" to=\"1\" standOff=\"0.01\"/></garment>";
	const std::string category = "<category>Clothing</category>";
	const std::string item = "<item><stackSize>1</stackSize><mass>1</mass></item>";
	const std::string carryable = "<capabilities><carryable quantity=\"1\"/></capabilities>";
	const std::string rule = "a garment is an item of the category Clothing that stacks to 1 and is held in one hand: ";
	for (const auto& [written, fault] : std::initializer_list<std::pair<std::string, std::string>>{
			 {category + carryable, "it has no <item>"},
			 {item + carryable, "it has no <category>"},
			 {"<category>Tool</category>" + item + carryable, "its <category> is Tool"},
			 {category + item + carryable + "<handsRequired>2</handsRequired>", "its <handsRequired> is 2"},
			 {category + "<item><stackSize>5</stackSize><mass>1</mass></item>" + carryable, "its <stackSize> is 5"},
			 {carryable, "it has no <item>, it has no <category>"},
		 }) {
		ValidationReport report;
		EXPECT_EQ(garment(vest, report, written), nullptr) << fault;
		ASSERT_EQ(report.issues.size(), 1U) << fault;
		EXPECT_EQ(report.issues.front().message, rule + fault);
		EXPECT_EQ(report.issues.front().severity, Severity::Error);
	}
	for (const auto& [written, missing] : std::initializer_list<std::pair<std::string, std::string>>{
			 {category + "<item/>" + carryable, "a garment has a <mass> in its <item>; with none it is 1 kg"},
			 {category + item, "a garment has a <carryable> in its <capabilities>; with none nobody picks it up"},
		 }) {
		ValidationReport report;
		EXPECT_NE(garment(vest, report, written), nullptr) << missing;
		ASSERT_EQ(report.issues.size(), 1U) << missing;
		EXPECT_EQ(report.issues.front().message, missing);
		EXPECT_EQ(report.issues.front().severity, Severity::Warning);
	}
}

// What a garment has beyond pieces (section 4.7): each is read with its lod, and each fault is a problem.
TEST_F(FigureLoaderTest, AGarmentsHangCapPackShellAndCover) {
	const std::string colors = "<garment fits=\"Human\" wornIn=\"Tops\" onBack=\"true\" materialGroup=\"cloth\"><color name=\"main\"/><color name=\"trim\" value=\"#445566\"/>";
	const std::shared_ptr<const GarmentDef> all = garment(
		colors +
			"<hang from=\"hips\" hem=\"1.3\" standOff=\"0.03\" flare=\"1.1\" lod=\"8\"><line color=\"trim\" width=\"0.01\" points=\"0.1,0 0.9,0\"/></hang>"
			"<cap bone=\"upperArm\" radii=\"0.08 0.08 0.06\" shift=\"0.01 0 0.02\" lod=\"24\"/>"
			"<pack bone=\"torso\" from=\"0.4\" to=\"0.9\" halfWidth=\"0.15\" halfDepth=\"0.08\" squareness=\"3\" capTone=\"1.2\" trimLod=\"48\">"
			"<ring at=\"0.6\" width=\"0.014\"/></pack>"
			"<shell bone=\"torso\" from=\"0.4\" to=\"0.9\" standOff=\"0.004\"><line color=\"trim\" width=\"0.02\" points=\"0.9,40 0.5,60\"/></shell>"
			"<cover edge=\"helmet\" scale=\"1.07\"><ridge lod=\"48\" width=\"0.02\" tone=\"1.2\" to=\"-30\"/>"
			"<nasal lod=\"24\" drop=\"32\" width=\"0.03\" trimWidth=\"0.02\"/></cover></garment>",
		report
	);
	ASSERT_NE(all, nullptr);
	ASSERT_EQ(all->hangs.size(), 1U);
	EXPECT_FLOAT_EQ(all->hangs[0].hem, 1.3F);
	EXPECT_FLOAT_EQ(all->hangs[0].decals[0].lod, 8.0F) << "a mark's lod is no lower than what it is drawn on";
	EXPECT_FLOAT_EQ(all->caps[0].radii.z, 0.06F);
	EXPECT_FLOAT_EQ(all->packs[0].trimLod, 48.0F);
	EXPECT_FLOAT_EQ(all->packs[0].squareness, 3.0F);
	EXPECT_TRUE(all->packs[0].ring);
	EXPECT_FALSE(all->packs[0].backLine);
	EXPECT_FLOAT_EQ(all->cover->nasalDrop, 32.0F);
	EXPECT_EQ(all->shells[0].decals.size(), 1U);
	ASSERT_TRUE(all->cover.has_value());
	EXPECT_TRUE(all->cover->ridge && all->cover->nasal);
	EXPECT_FALSE(all->cover->edgeLine);
	const ClipDef standing;
	const ClipDef lying{.lying = true};
	const ClipDef seated{.seated = true};
	EXPECT_TRUE(all->wornDuring(standing));
	EXPECT_FALSE(all->wornDuring(lying) || all->wornDuring(seated)) << "a pack is put by to lie down and to sit";
	const std::string cap = "<cap bone=\"upperArm\" radii=\"0.08 0.08 0.06\"/></garment>";
	const auto		  clothing = garment(colors + cap, report);
	EXPECT_TRUE(clothing->wornDuring(lying) && clothing->wornDuring(seated));
	const auto armour = garment("<garment fits=\"Human\" wornIn=\"Midlayer\" armour=\"true\" materialGroup=\"cloth\">" + colors.substr(colors.find("<color")) + cap, report);
	ASSERT_NE(armour, nullptr);
	EXPECT_TRUE(armour->wornDuring(standing) && armour->wornDuring(seated));
	EXPECT_FALSE(armour->wornDuring(lying)) << "armour comes off to sleep";

	report = {};
	const std::string pack = "<pack bone=\"torso\" from=\"0.4\" to=\"0.9\" halfWidth=\"0.15\" halfDepth=\"0.08\" squareness=\"3\" capTone=\"1.2\"/></garment>";
	EXPECT_NE(garment(colors + pack, report), nullptr);
	EXPECT_EQ(garment("<garment fits=\"Human\" wornIn=\"Outerwear\" materialGroup=\"cloth\">" + colors.substr(colors.find("<color")) + pack, report), nullptr);
	ASSERT_EQ(report.issues.size(), 1U);
	EXPECT_EQ(report.issues[0].message, "<garment> with a <pack> is worn on the back: it needs onBack=\"true\"");
	EXPECT_NE(report.issues[0].context.find("Vest.xml"), std::string::npos) << "it names the file";

	for (const char* fault : {
			 "<hang from=\"hips\" hem=\"2.5\" standOff=\"0.03\"/>",
			 "<hang from=\"hips\" hem=\"1.3\" standOff=\"0.03\" flare=\"0.8\"/>",
			 "<cap bone=\"upperArm\" radii=\"0.08 0 0.06\"/>",
			 "<pack bone=\"torso\" from=\"0.4\" to=\"0.9\" halfWidth=\"0\" halfDepth=\"0.08\" squareness=\"3\" capTone=\"1.2\"/>",
			 // A look's number is written, not left to the code.
			 "<pack bone=\"torso\" from=\"0.4\" to=\"0.9\" halfWidth=\"0.15\" halfDepth=\"0.08\" capTone=\"1.2\"/>",
			 "<pack bone=\"torso\" from=\"0.4\" to=\"0.9\" halfWidth=\"0.15\" halfDepth=\"0.08\" squareness=\"3\" capTone=\"1.2\"><ring at=\"0.6\"/></pack>",
			 "<cover edge=\"helmet\"><ridge width=\"0.02\" tone=\"1.2\"/></cover>",
			 "<cover edge=\"helmet\"><nasal drop=\"32\" width=\"0\" trimWidth=\"0.02\"/></cover>",
			 "<shell bone=\"torso\" from=\"0.4\" to=\"0.9\" standOff=\"-0.01\"/>",
			 "<cover edge=\"helmet\" scale=\"2\"/>",
			 "<cover edge=\"helmet\"/><cover edge=\"helmet\"/>",
			 "<cover edge=\"helmet\"><marks/></cover>",
		 }) {
		EXPECT_EQ(garment(colors + fault + "</garment>", report), nullptr) << fault;
	}
}

// Garments drawn on slots (garment-slots.md, sections 1 and 10): every fault is said once, and names its file.
TEST_F(FigureLoaderTest, EachFaultOfASlotGarmentIsReportedOnce) {
	const std::string cloth = "<path data-color=\"main\" d=\"M0,0 H100 V200 H0 Z\"/>";
	const TestGarment good{
		.name = "Vest",
		.garment = "",
		.drawings = {{"body-front.svg", kBodySize, cloth}, {"body-back.svg", kBodySize, cloth}, {"left-arm-front.svg", kArmSize, cloth}, {"left-arm-back.svg", kArmSize, cloth}},
	};
	const std::string mirrored = "<slot name=\"right-arm\" mirror=\"left-arm\"/>";
	int				  tried = 0;
	const auto		  load = [&](const std::string& children, const std::vector<TestDrawing>& drawings) {
		   report = {};
		   TestGarment garment = good;
		   garment.garment = "<garment fits=\"Human\" wornIn=\"Tops\" materialGroup=\"cloth\">" + children + "</garment>";
		   garment.drawings = drawings;
		   return loadTestGarment(temporary.path() / std::to_string(tried++), garment, report);
	};
	const std::string main = "<color name=\"main\"/>";
	const auto		  with = [&](std::initializer_list<TestDrawing> more) {
		   std::vector<TestDrawing> drawings = good.drawings;
		   for (const TestDrawing& drawing : more) {
			   const auto same = std::ranges::find(drawings, drawing.file, &TestDrawing::file);
			   same == drawings.end() ? drawings.push_back(drawing) : void(*same = drawing);
		   }
		   return drawings;
	};
	const auto without = [&](const char* file) {
		std::vector<TestDrawing> drawings = good.drawings;
		std::erase_if(drawings, [&](const TestDrawing& drawing) { return drawing.file == file; });
		return drawings;
	};

	const auto vest = load(main + "<color name=\"trim\" shade=\"0.5\"/><slot name=\"body\" loose=\"0.02 0.03\"/>" + mirrored, good.drawings);
	ASSERT_NE(vest, nullptr);
	EXPECT_TRUE(report.issues.empty()) << report.issues.front().message;
	ASSERT_EQ(vest->slots.size(), 3U);
	EXPECT_EQ(vest->slots[0].slot, GarmentSlot::Body);
	EXPECT_FLOAT_EQ(vest->slots[0].looseEnd, 0.03F);
	EXPECT_FLOAT_EQ(vest->slots[1].looseStart, 0.012F);
	EXPECT_EQ(vest->slots[2].mirrorOf, GarmentSlot::LeftArm);
	EXPECT_EQ(vest->materialGroup, "cloth");
	EXPECT_EQ(vest->colors[1].shade, std::optional<float>(0.5F));
	const FigureWorn dyed = wornGarment(*vest, {0.2F, 0.4F, 0.6F, 1.0F});
	EXPECT_FLOAT_EQ(dyed.colors[0].g, 0.4F) << "main is what it is made of";
	EXPECT_NEAR(dyed.colors[1].g, 0.2F, 1.0e-5F);

	struct Fault {
		std::string				 children;
		std::vector<TestDrawing> drawings;
		const char*				 message;
		const char*				 file = "Vest.xml";
		Severity				 severity = Severity::Error;
	};
	const auto body = [&](const std::string& shapes) { return with({{"body-front.svg", kBodySize, shapes}}); };
	// Beside a body-front.svg it would be that file on Windows.
	std::vector<TestDrawing> capitals = without("body-front.svg");
	capitals.push_back({"Body-Front.SVG", kBodySize, cloth});
	std::string nested = cloth;
	for (int depth = 0; depth < 130; ++depth) {
		nested = "<g>" + nested + "</g>";
	}
	std::string busy = "<path d=\"M0,0";
	for (int corner = 0; corner < 2100; ++corner) {
		const std::string down = std::to_string(static_cast<float>(corner) * 0.1F);
		busy += " H100 V" + down + " H20";
	}
	busy += " Z\"/>";
	const std::vector<Fault> faults = {
		{main + mirrored, with({{"coat-front.svg", kBodySize, cloth}}), "coat-front.svg is no slot's drawing", "coat-front.svg"},
		{main + mirrored, with({{"body-front.svg", "100 100", cloth}}), "body-front.svg: the viewBox is '0 0 100 100', and body's is '0 0 200 260'", "body-front.svg"},
		{main + mirrored, capitals, "Body-Front.SVG isn't read: a drawing's name is in lower case, body-front.svg", "Body-Front.SVG"},
		{main + mirrored, with({{"drawings/body-front.svg", kBodySize, cloth}}), "drawings/body-front.svg isn't read: a garment's drawings go beside its XML file", "body-front.svg"},
		{main + mirrored, body(""), "body-front.svg: draws nothing: draw the cloth in it, or delete the file", "body-front.svg"},
		{main + mirrored, body("<path fill=\"none\" d=\"M0,0 H100 V200 H0 Z\"/>"), "body-front.svg: draws nothing: draw the cloth in it, or delete the file", "body-front.svg"},
		{main + mirrored, body("<path d=\"M0,-9 H100 V-2 H0 Z\"/>"), "draws only outside its template, 0 0 200 260", "body-front.svg"},
		{main + mirrored, with({{"head-front.svg", "200 200", "<path d=\"M0,0 H20 V20 H0 Z\"/>"}}), "head-front.svg: draws only outside its template, the circle of radius 100", "head-front.svg"},
		{main + mirrored, body("<style>.a { fill: #112233 }</style>" + cloth), "<style> is not drawn", "body-front.svg"},
		{main + mirrored, body("<g clip-path=\"url(#a)\">" + cloth + "</g>"), "clip-path", "body-front.svg"},
		{main + mirrored, body("<text>shirt</text>" + cloth), "<text> is not drawn", "body-front.svg"},
		{main + mirrored, body("<image href=\"shirt.png\"/>" + cloth), "<image> is not drawn", "body-front.svg"},
		{main + mirrored, body("<use href=\"#a\"/>" + cloth), "<use> is not drawn", "body-front.svg"},
		{main + mirrored, body("<path stroke=\"#112233\" stroke-dasharray=\"4 2\" d=\"M0,0 H100 V200 H0 Z\"/>"), "stroke-dasharray", "body-front.svg"},
		{main + mirrored, body("<path fill-rule=\"evenodd\" d=\"M0,0 H100 V200 H0 Z\"/>"), "fill-rule evenodd", "body-front.svg"},
		{main + mirrored, body("<path style=\"fill: navy\" d=\"M0,0 H100 V200 H0 Z\"/>"), "the fill 'navy' can't be read; write it as #RRGGBB", "body-front.svg"},
		{main + mirrored, body("<path fill=\"#11223380\" d=\"M0,0 H100 V200 H0 Z\"/>"), "the fill '#11223380' can't be read", "body-front.svg"},
		{main + mirrored, body(nested), "nests elements more than 128 deep", "body-front.svg"},
		{main + mirrored, body("<g data-color=\"lapell\">" + cloth + "</g>"), "body-front.svg: <g> on line 1: the garment has no colour 'lapell'; it has main", "body-front.svg"},
		{main + mirrored, body("<linearGradient id=\"g\"><stop offset=\"0\" stop-color=\"#000000\"/><stop offset=\"1\" stop-color=\"#FFFFFF\"/></linearGradient><path fill=\"url(#g)\" d=\"M0,0 H100 V200 H0 Z\"/>"),
		 "a gradient", "body-front.svg"},
		{main + mirrored, body("<path fill=\"#112233\" fill-opacity=\"0.5\" d=\"M0,0 H100 V200 H0 Z\"/>"), "a paint that isn't opaque", "body-front.svg"},
		{main + mirrored, body("<path data-lod=\"close\" d=\"M0,0 H100 V200 H0 Z\"/>"), "data-lod=\"close\"", "body-front.svg"},
		{main + mirrored, body("<path d=\"M0,0 H100 V200 H0 Z\""), "not well-formed XML", "body-front.svg"},
		{main + mirrored, body("<path d=\"M0,0 H230 V200 H0 Z\"/>"), "outside", "body-front.svg"},
		{main + mirrored, body(busy), "points, more than 4000", "body-front.svg"},
		{main + mirrored, body("<path stroke=\"#000000\" stroke-width=\"50\" d=\"M0,0 H100 V200 H0 Z\"/>"), "a stroke 50", "body-front.svg"},
		{main + "<color name=\"trim\" value=\"#112233\" shade=\"0.5\"/>" + mirrored, good.drawings, "has a 'shade' of main or a 'value' of its own, one of the two"},
		{main + "<color name=\"trim\"/>" + mirrored, good.drawings, "has a 'shade' of main or a 'value' of its own, one of the two"},
		{"<color name=\"main\" value=\"#112233\"/>" + mirrored, good.drawings, "is the colour of what the garment is made of, so it has no 'value' and no 'shade'"},
		{"<color name=\"main\" shade=\"0.5\"/>" + mirrored, good.drawings, "is the colour of what the garment is made of, so it has no 'value' and no 'shade'"},
		{main + "<color name=\"trim\" shade=\"2.5\"/>" + mirrored, good.drawings, "'shade' is above 0 and at most 2"},
		{main + "<slot name=\"tail\"/>" + mirrored, good.drawings, "there is no slot 'tail'"},
		{main + "<slot name=\"body\"/><slot name=\"body\"/>" + mirrored, good.drawings, "is written twice"},
		{main + "<slot name=\"legs\"/>" + mirrored, good.drawings, "has no drawing, no 'mirror', and is not 'bare'"},
		{main + "<slot name=\"body\" loose=\"0.4\"/>" + mirrored, good.drawings, "from 0 to 0.3"},
		{main + "<slot name=\"head\" loose=\"0.01 0.02\"/>" + mirrored, with({{"head-front.svg", kHeadSize, cloth}, {"head-back.svg", kHeadSize, cloth}}), "'loose' is one number from"},
		{main + "<slot name=\"right-arm\" mirror=\"left-leg\"/><slot name=\"left-arm\"/>", without("left-arm-front.svg"), "'mirror' is the other side's slot"},
		{main + "<slot name=\"right-leg\" mirror=\"left-leg\"/>" + mirrored, good.drawings, "mirrors left-leg, which has no drawing"},
		{main + "<slot name=\"left-arm\" mirror=\"right-arm\"/>", with({{"right-arm-front.svg", kArmSize, cloth}, {"right-arm-back.svg", kArmSize, cloth}}),
		 "mirrors right-arm and has a drawing of its own"},
		{main + "<slot name=\"body\" back=\"plain\"/>" + mirrored, good.drawings, "a plain back is for"},
		{main + "<slot name=\"body\" back=\"seams\"/>" + mirrored, good.drawings, "'back' is plain"},
		{main + "<slot name=\"body\" sides=\"front\"/>" + mirrored, good.drawings, "'sides' says only its front is drawn"},
		{main + "<slot name=\"left-arm\" bare=\"true\"/>" + mirrored, good.drawings, "is 'bare' and drawn"},
		{main + "<slot name=\"body\" loose=\"0.014\"/><slot name=\"legs\" loose=\"0.02\"/>" + mirrored,
		 with({{"legs-front.svg", kLegsSize, "<path d=\"M0,20 H100 V200 H0 Z\"/>"}, {"legs-back.svg", kLegsSize, "<path d=\"M0,20 H100 V200 H0 Z\"/>"}}),
		 "<slot name=\"legs\"> starts at 0.02 and <slot name=\"body\"> ends at 0.014"},
		{main, good.drawings, "left-arm is drawn and right-arm isn't", "Vest.xml", Severity::Warning},
		{main + mirrored, without("body-back.svg"), "there is a body-front.svg and no body-back.svg", "Vest.xml", Severity::Warning},
		{main + mirrored, with({{"legs-front.svg", kLegsSize, cloth}, {"legs-back.svg", kLegsSize, cloth}}),
		 "legs-front.svg has cloth at its top, and body-front.svg has none at its bottom", "Vest.xml", Severity::Warning},
		{main + mirrored, with({{"legs-front.svg", kLegsSize, cloth}, {"legs-back.svg", kLegsSize, cloth}, {"body-front.svg", kBodySize, "<path d=\"M0,0 H200 V260 H0 Z\"/>"}}),
		 "legs-back.svg has cloth at its top, and body-back.svg has none at its bottom", "Vest.xml", Severity::Warning},
		{main + mirrored, with({{"legs-front.svg", kLegsSize, cloth}, {"legs-back.svg", kLegsSize, "<path d=\"M0,20 H100 V200 H0 Z\"/>"}}), "legs-back.svg starts at y 20", "Vest.xml", Severity::Warning},
	};
	for (const Fault& fault : faults) {
		const auto loaded = load(fault.children, fault.drawings);
		EXPECT_EQ(loaded == nullptr, fault.severity == Severity::Error) << fault.message;
		size_t said = 0;
		std::string all;
		for (const ValidationIssue& issue : report.issues) {
			all += issue.message + "\n";
			if (issue.message.find(fault.message) != std::string::npos) {
				++said;
				EXPECT_EQ(issue.severity, fault.severity) << issue.message;
				EXPECT_NE(issue.context.find(fault.file), std::string::npos) << issue.context;
			}
		}
		EXPECT_EQ(said, 1U) << fault.message << "\n" << all;
	}
	// A drawing that can't be read says nothing of where its cloth is, and a plain back has no file to name.
	const auto waistWarnings = [&](const std::string& children, std::vector<TestDrawing> drawings) {
		(void)load(children, std::move(drawings));
		std::string all;
		for (const ValidationIssue& issue : report.issues) {
			if (issue.message.find("start it at 0") != std::string::npos || issue.message.find("at the waist shows") != std::string::npos) {
				all += issue.message + "\n";
			}
		}
		return all;
	};
	const std::string whole = "<path d=\"M0,0 H200 V260 H0 Z\"/>";
	const std::string low = "<path d=\"M0,20 H100 V200 H0 Z\"/>";
	EXPECT_EQ(waistWarnings(main + mirrored, with({{"legs-front.svg", kLegsSize, ""}, {"legs-back.svg", kLegsSize, cloth}, {"body-back.svg", kBodySize, whole}})), "");
	EXPECT_EQ(waistWarnings(main + mirrored, with({{"legs-front.svg", kLegsSize, cloth}, {"legs-back.svg", kLegsSize, cloth}, {"body-front.svg", kBodySize, ""}, {"body-back.svg", kBodySize, whole}})), "");
	const std::string plain = waistWarnings(
		main + "<slot name=\"legs\" back=\"plain\"/>" + mirrored, with({{"legs-front.svg", kLegsSize, low}, {"body-front.svg", kBodySize, whole}, {"body-back.svg", kBodySize, whole}})
	);
	EXPECT_EQ(plain.find("legs-front.svg starts at y 20"), 0U) << plain;
	EXPECT_EQ(plain.find("legs-", 1), std::string::npos) << "said once: " << plain;

	// Each warning goes when the garment says it is meant.
	EXPECT_NE(load(main + "<slot name=\"right-arm\" bare=\"true\"/><slot name=\"body\" sides=\"front\"/>", without("body-back.svg")), nullptr);
	EXPECT_TRUE(report.issues.empty()) << report.issues.front().message;
}

// Through the registry a slot garment is cut for its figure's levels, and its drawings are no orphans.
TEST_F(FigureLoaderTest, TheRegistryCutsAGarmentsDrawings) {
	AssetRegistry& registry = AssetRegistry::Get();
	registry.clear();
	const std::vector<TestGarment> garments = testGarments();
	for (const TestGarment& garment : garments) {
		writeTestGarment(temporary.path() / "garments", garment);
	}
	copyMaterials();
	registry.loadDefinitionsFromFolder(temporary.path().string(), AssetChecks::Authoring);
	for (const TestGarment& garment : garments) {
		const AssetDefinition* def = registry.getDefinition(garment.name);
		ASSERT_TRUE(def != nullptr && def->garment != nullptr) << garment.name;
		for (const GarmentSlotDef& slot : def->garment->slots) {
			EXPECT_EQ(slot.cuts.size(), 5U) << garment.name;
		}
	}
	for (const ValidationIssue& issue : registry.getValidationReport().issues) {
		EXPECT_EQ(issue.message.find("orphan"), std::string::npos) << issue.context;
		EXPECT_EQ(std::ranges::find(garments, issue.defName, &TestGarment::name), garments.end()) << issue.message;
	}
	registry.clear();

	// The body's marks are laid on six keys of the torso.
	std::unordered_map<std::string, AssetDefinition> definitions;
	auto											 figure = std::make_shared<FigureDef>(*load());
	std::ranges::find(figure->body.parts, figure->skeleton.spineBone, &BodyPartDef::bone)->keys.pop_back();
	figure->outfits.clear();
	figure->wardrobe = {};
	definitions["Human"].defName = "Human";
	definitions["Human"].figure = figure;
	definitions["SlotDress"].defName = "SlotDress";
	const auto alone = [&](const char* name) { return loadTestGarment(temporary.path() / "alone", *std::ranges::find(garments, name, &TestGarment::name), report); };
	definitions["SlotDress"].garment = alone("SlotDress");
	definitions["Linen"] = material("Linen", "cloth", ItemProperties::Color{.name = "Cream", .value = {}});
	report = {};
	checkFigureReferences(definitions, report);
	const auto said = [&](const char* message) {
		return std::ranges::count_if(report.issues, [&](const ValidationIssue& issue) { return issue.message.find(message) != std::string::npos; });
	};
	EXPECT_EQ(said("laid on 6 keys of the torso, and Human's has 5"), 1);
	EXPECT_EQ(report.issues.size(), 1U);
	cutGarments(definitions, report);
	EXPECT_TRUE(definitions["SlotDress"].garment->slots.front().cuts.empty());
}

// A figure's wardrobe (section 4.8): what a new one starts in, by weight, and what its garments may be made of.
TEST_F(FigureLoaderTest, AWardrobesStartsAndMaterialsAreChecked) {
	const std::shared_ptr<const FigureDef> figure = load();
	ASSERT_NE(figure, nullptr);
	ASSERT_EQ(figure->wardrobe.starts.size(), 4U);
	EXPECT_EQ(figure->wardrobe.starts[0].outfit, "Settler");
	EXPECT_FLOAT_EQ(figure->wardrobe.starts[0].weight, 5.0F);
	ASSERT_FALSE(figure->wardrobe.materials.empty());
	EXPECT_EQ(figure->wardrobe.materials[0].garment, "Shirt");
	EXPECT_EQ(figure->wardrobe.materials[0].values.size(), 8U);

	edit("Human.xml", "<start outfit=\"Coat\" weight=\"2\"/>", "<start outfit=\"Cape\" weight=\"2\"/>");
	expectProblem("<start outfit=\"Cape\"> is none of the figure's outfits");
	edit("Human.xml", "<start outfit=\"Cape\" weight=\"2\"/>", "<start outfit=\"Coat\" weight=\"0\"/>");
	report = {};
	expectProblem("'weight' is above 0");

	edit("Human.xml", "<start outfit=\"Coat\" weight=\"0\"/>", "<start outfit=\"Coat\" weight=\"2\"/>");
	edit("Human.xml", "<materials garment=\"LongCoat\" values=\"BrownWool CharcoalWool MossWool\"/>", "<materials garment=\"LongCoat\" values=\"\"/>");
	report = {};
	expectProblem("<materials garment=\"LongCoat\"> has 'values', one item or more");
	edit("Human.xml", "<materials garment=\"LongCoat\" values=\"\"/>", "<materials garment=\"Shirt\" values=\"BrownWool\"/>");
	report = {};
	expectProblem("<materials garment=\"Shirt\"> is there twice");
	edit("Human.xml", "<materials garment=\"Shirt\" values=\"BrownWool\"/>", "<materials garment=\"LongCoat\" values=\"BrownWool\"/>");
	edit("Human.xml", "</wardrobe>", "</wardrobe><wardrobe/>");
	report = {};
	expectProblem("<figure> has one <wardrobe> at most");
	edit("Human.xml", "</wardrobe><wardrobe/>", "</wardrobe>");
	edit("Human.xml", "<wear garment=\"PaddedJacket\"/>", "<wear garment=\"PaddedJacket\"/><wear garment=\"PaddedJacket\"/>");
	report = {};
	expectProblem("wears PaddedJacket twice");
	edit("Human.xml", "<wear garment=\"PaddedJacket\"/><wear garment=\"PaddedJacket\"/>", "<wear garment=\"PaddedJacket\" material=\"\"/>");
	report = {};
	expectProblem("has an empty 'material'; leave it out for the usual one");
	edit("Human.xml", "<wear garment=\"PaddedJacket\" material=\"\"/>", "<wear garment=\"PaddedJacket\"/>");
}

// What a garment is made of: its group has a material in it, an item with a colour, and what an outfit or the wardrobe
// names is one.
TEST_F(FigureLoaderTest, WhatAGarmentIsMadeOfIsCheckedAcrossDefs) {
	std::unordered_map<std::string, AssetDefinition> definitions;
	const auto										 says = [&] {
		std::string all;
		report = {};
		checkFigureReferences(definitions, report);
		for (const ValidationIssue& issue : report.issues) {
			all += std::string(issue.severity == Severity::Error ? "error " : "warning ") + issue.defName + ": " + issue.message + "\n";
		}
		return all;
	};
	const auto cut = [&](const char* name, const std::string& group) {
		definitions[name].defName = name;
		definitions[name].garment = garment(
			"<garment fits=\"Human\" wornIn=\"Tops\" materialGroup=\"" + group +
				"\"><color name=\"main\"/><piece bone=\"torso\" from=\"0\" to=\"1\" standOff=\"0.01\"/></garment>",
			report
		);
	};
	auto figure = std::make_shared<FigureDef>(*load());
	figure->outfits = {{.name = "Vests", .wears = {{.garment = "Vest", .material = "Linen"}}}};
	figure->wardrobe = {.starts = {}, .materials = {{.garment = "Vest", .values = {"Linen", "Wool"}}}};
	definitions["Human"].defName = "Human";
	definitions["Human"].figure = figure;
	cut("Vest", "cloth");
	EXPECT_NE(says().find("error Vest: its 'materialGroup' is cloth, and nothing in that group is a material"), std::string::npos) << says();

	definitions["Linen"] = material("Linen", "cloth", ItemProperties::Color{.name = "Cream", .value = {}});
	definitions["Wool"] = material("Wool", "cloth", ItemProperties::Color{.name = "Moss", .value = {}});
	definitions["Ore"] = material("Ore", "stone", std::nullopt); // no garment is made of its group
	EXPECT_EQ(says(), "");

	definitions["Wool"] = material("Wool", "cloth", ItemProperties::Color{.name = "Cream", .value = {}});
	EXPECT_EQ(says(), "warning Wool: its colour is named Cream, and so is Linen's, so an outfit that asks for Cream takes either\n");
	definitions["Wool"] = material("Wool", "cloth", std::nullopt);
	const std::string notWool = "error Human: <materials garment=\"Vest\">: it is made of a material of the group cloth, and 'Wool' is none\n";
	EXPECT_EQ(
		says(), "warning Wool: it is in the group cloth, which Vest is made of, but its <item> has no <color name=\"...\">, so no garment is made of it\n" + notWool
	);
	definitions["Wool"].itemProperties.reset();
	EXPECT_EQ(says(), notWool) << "what is no item is in the group for its placement";
	const auto linen = definitions.extract("Linen");
	EXPECT_EQ(says().find("error Vest: its 'materialGroup' is cloth"), 0U) << "the garment's fault, not that of all in the group: " << says();
	EXPECT_EQ(says().find("Wool:"), std::string::npos);
	definitions["Linen"] = linen.mapped();

	figure->outfits[0].wears[0].material = "Wool";
	figure->wardrobe.materials = {{.garment = "Cape", .values = {"Linen"}}};
	EXPECT_EQ(
		says(), "error Human: <outfit name=\"Vests\">: Vest is made of a material of the group cloth, and 'Wool' is none\n"
				"error Human: <materials garment=\"Cape\">: it is no garment def\n"
	);

	definitions["Cow"].defName = "Cow";
	const auto cow = std::make_shared<FigureDef>(*figure);
	cow->outfits.clear();
	cow->wardrobe = {.starts = {}, .materials = {{.garment = "Vest", .values = {"Linen"}}}};
	definitions["Cow"].figure = cow;
	EXPECT_EQ(says().find("error Cow: <materials garment=\"Vest\">: it fits Human, not this figure\n"), 0U) << says();
}

TEST_F(FigureLoaderTest, GarmentsAndOutfitsResolveAcrossDefs) {
	std::unordered_map<std::string, AssetDefinition> definitions;
	definitions["Human"].defName = "Human";
	definitions["Human"].baseFolder = folder;
	definitions["Human"].figure = load();
	ASSERT_NE(definitions["Human"].figure, nullptr);
	const char* piece = "<color name=\"main\"/><piece bone=\"wing\" from=\"0\" to=\"1\" standOff=\"0.01\"/></garment>";
	definitions["Shirt"].defName = "Shirt";
	definitions["Shirt"].baseFolder = "garments/Shirt";
	definitions["Shirt"].garment = garment(std::string("<garment fits=\"Human\" wornIn=\"Tops\" materialGroup=\"cloth\">") + piece, report);
	definitions["Trousers"].defName = "Trousers";
	definitions["Trousers"].baseFolder = "garments/Trousers";
	definitions["Trousers"].garment = garment(std::string("<garment fits=\"Cow\" wornIn=\"Tops Bottoms\" materialGroup=\"cloth\">") + piece, report);
	// One pack an outfit, whichever of its garments it is in, and as many hangs as it likes.
	const std::string hang = "<garment fits=\"Human\" wornIn=\"Outerwear\" materialGroup=\"cloth\"><color name=\"main\"/><hang from=\"hips\" hem=\"1.3\" standOff=\"0.03\"/></garment>";
	const std::string pack = "<garment fits=\"Human\" onBack=\"true\" materialGroup=\"cloth\"><color name=\"main\"/><color name=\"trim\" value=\"#112233\"/>"
							 "<pack bone=\"torso\" from=\"0.4\" to=\"0.9\" halfWidth=\"0.15\" halfDepth=\"0.08\" squareness=\"3\" capTone=\"1.2\"/></garment>";
	for (const char* name : {"Boots", "LongCoat"}) {
		definitions[name].defName = name;
		definitions[name].garment = garment(hang, report);
	}
	for (const char* name : {"Breastplate", "Helmet"}) {
		definitions[name].defName = name;
		definitions[name].garment = garment(pack, report);
	}
	ASSERT_TRUE(report.issues.empty());

	checkFigureReferences(definitions, report);
	std::string all;
	for (const ValidationIssue& issue : report.issues) {
		all += issue.defName + ": " + issue.message + "\n";
		EXPECT_TRUE(issue.field != "outfit" || issue.context == (folder / "Human.xml").string()) << issue.context;
		if (issue.defName == "Shirt" || issue.defName == "Trousers") {
			EXPECT_NE(issue.context.find(issue.defName + ".xml"), std::string::npos) << issue.message;
		}
	}
	EXPECT_NE(all.find("Human: <outfit name=\"Settler\">: Shirt and Trousers clash: both fill Tops"), std::string::npos) << all;
	EXPECT_NE(all.find("Human: <outfit name=\"Guard\">: Breastplate and Helmet clash: both fill the back"), std::string::npos) << all;
	EXPECT_EQ(all.find("Boots and Helmet clash"), std::string::npos) << all;
	EXPECT_NE(all.find("Shirt: <piece bone=\"wing\">: Human's skeleton has no such bone"), std::string::npos) << all;
	EXPECT_NE(all.find("Trousers: it fits 'Cow', which is no figure def"), std::string::npos) << all;
	EXPECT_NE(all.find("Human: <outfit name=\"Settler\">: Trousers fits Cow, not this figure"), std::string::npos) << all;
	EXPECT_NE(all.find("Human: <outfit name=\"Settler\">: 'Shoes' is no garment def"), std::string::npos) << all;
	EXPECT_NE(all.find("Human: <outfit name=\"Guard\">: its garments have more than one <pack>"), std::string::npos) << all;
	for (const char* outfit : {"Coat", "Jacket"}) {
		EXPECT_EQ(all.find("Human: <outfit name=\"" + std::string(outfit) + "\">: its garments have more than one"), std::string::npos) << all;
	}
}

// Through the registry the shipped Human is a figure def with its figure and no template, and a <figure> on a def of
// another type is refused.
TEST_F(FigureLoaderTest, OnlyAFigureDefCarriesAFigure) {
	std::filesystem::copy(test_support::repoRoot() / "assets" / "world" / "garments", temporary.path() / "garments", std::filesystem::copy_options::recursive);
	copyMaterials();
	AssetRegistry& registry = AssetRegistry::Get();
	registry.clear();
	ASSERT_TRUE(loadShippedViewConfig());
	registry.loadDefinitionsFromFolder(temporary.path().string(), AssetChecks::Authoring);
	EXPECT_TRUE(loadedClean(registry));
	const AssetDefinition* human = registry.getDefinition("Human");
	ASSERT_NE(human, nullptr);
	EXPECT_EQ(human->assetType, AssetType::Figure);
	EXPECT_NE(human->figure, nullptr);
	EXPECT_EQ(registry.getDefinition("Human_down"), nullptr) << "no facing defs";

	edit("Human.xml", "<assetType>figure</assetType>", "<assetType>procedural</assetType>");
	registry.clear();
	registry.loadDefinitionsFromFolder(temporary.path().string(), AssetChecks::Authoring);
	human = registry.getDefinition("Human");
	ASSERT_NE(human, nullptr);
	EXPECT_EQ(human->figure, nullptr);
	bool refused = false;
	for (const ValidationIssue& issue : registry.getValidationReport().issues) {
		refused = refused || (issue.defName == "Human" && issue.message.find("<figure> is for a figure def") != std::string::npos);
	}
	EXPECT_TRUE(refused);
	registry.clear();
}

TEST_F(FigureLoaderTest, AFallsKeysAndTheBeardsSharesAreChecked) {
	edit("hair.xml", "<key at=\"0.5\" width=\"0.125\" depth=\"0.05\"/>", "<key at=\"1.5\" width=\"0.125\" depth=\"0.05\"/>");
	expectProblem("a <fall> has two or more <key>s of ascending 'at', the first at 0 and the last at 1");
	report = {};
	edit("hair.xml", "<key at=\"1.5\" width=\"0.125\" depth=\"0.05\"/>", "<key at=\"0.5\" width=\"0.125\" depth=\"0.05\"/>");
	edit("hair.xml", "<beards chance=\"0.45\"", "<beards chance=\"1.45\"");
	expectProblem("<beards>: 'chance' and 'fullShare' are shares, 0 to 1");
	report = {};
	edit("hair.xml", "<beards chance=\"1.45\"", "<beards chance=\"0.45\"");
	edit("hair.xml", "<style name=\"Crop\"", "<style weight=\"-1\" name=\"Crop\"");
	expectProblem("'weight' is 0 or more");
	report = {};
	edit("hair.xml", "<style weight=\"-1\" name=\"Crop\"", "<style name=\"Crop\"");
	edit("hair.xml", "<mass bearing=\"0\" elevation=\"-38\"", "<mass blend=\"true\" bearing=\"0\" elevation=\"-38\"");
	expectProblem("a beard's <mass> takes no 'blend'");
	report = {};
	edit(
		"hair.xml", "<mass blend=\"true\" bearing=\"0\" elevation=\"-38\"", "<mass eyeLevelRadii=\"1 1 1\" bearing=\"0\" elevation=\"-38\""
	);
	expectProblem("a beard's <mass> takes no 'eyeLevelRadii'");
}

TEST_F(FigureLoaderTest, AHairFileWhoseStylesAllWeighNothingIsRefused) {
	std::stringstream text;
	text << std::ifstream(folder / "hair.xml", std::ios::binary).rdbuf();
	std::string body = text.str();
	for (size_t at = body.find("<style name="); at != std::string::npos; at = body.find("<style name=", at + 1)) {
		body.replace(at, 6, "<style weight=\"0\"");
	}
	std::ofstream(folder / "hair.xml", std::ios::binary) << body;
	expectProblem("<Hair> has a <style> whose 'weight' is above 0, or nobody could be rolled one");
}

// A size of zero would divide by nothing in the body or the head, so each is a problem at load.
TEST_F(FigureLoaderTest, ProportionsAndAHairMasssSizesAreAboveZero) {
	edit("body.xml", "trunkDepth=\"1.06\"", "trunkDepth=\"0\"");
	expectProblem("<proportions>: 'trunkDepth' is above 0");
	report = {};
	edit("body.xml", "trunkDepth=\"0\"", "trunkDepth=\"1.06\"");
	edit("hair.xml", "radii=\"0.058 0.058 0.058\"", "radii=\"0.058 0 0.058\"");
	expectProblem("a <mass>'s three radii are above 0");
	report = {};
	edit("hair.xml", "radii=\"0.058 0 0.058\"", "radii=\"0.058 0.058 0.058\"");
	edit("hair.xml", "reach=\"1.1\"", "reach=\"0\"");
	expectProblem("a <mass>'s 'reach' is above 0");
}

// A key written by 'at' among the spine's keys is ordered against them where the body puts them: the spine's 0.38
// key is 0.47 of the way up the part on the base body's spine (0.44 were the spine a metre), so a key at 0.45 comes
// before it and not after it.
TEST_F(FigureLoaderTest, ASpineKeysOrderIsWhereTheBodyPutsIt) {
	const std::string between = "<key at=\"0.45\" width=\"waist\" depth=\"0.09\" lod=\"24\"/>";
	edit("body.xml", "<key spine=\"0.38\"", between + "<key spine=\"0.38\"");
	EXPECT_NE(load(), nullptr);
	EXPECT_TRUE(report.issues.empty());
	edit("body.xml", between, "");
	edit("body.xml", "<key spine=\"0.68\"", between + "<key spine=\"0.68\"");
	expectProblem("its keys run from 0 to 1 in ascending order");
}

TEST_F(FigureLoaderTest, ALyingClipNeedsTheBodysBackDepth) {
	edit("body.xml", "<depth name=\"backDepth\"", "<depth name=\"spineDepth\"");
	expectProblem("the body names a value 'backDepth'");
}

// A figure carries in both of its holding clips or in neither (section 4.11).
TEST_F(FigureLoaderTest, CarryAndHoldComeTogetherWithHandsHolding) {
	edit("clips.xml", "<clip name=\"hold\" period=\"4\" hands=\"holding\">", "<clip name=\"hold\" period=\"4\">");
	expectProblem("the clip 'hold' has hands=\"holding\"");
	edit("clips.xml", "<clip name=\"hold\" period=\"4\">", "<clip name=\"holdNot\" period=\"4\">");
	expectProblem("the clips 'carry' and 'hold' come together");
}

// The shipped postures and the table that says who holds which (section 4.10), and what a posture may not be.
TEST_F(FigureLoaderTest, PosturesAndTheirTableAreChecked) {
	const std::shared_ptr<const FigureDef> figure = load();
	ASSERT_NE(figure, nullptr);
	for (const char* posture : {"content", "tired", "upset", "hurt", "joyful"}) {
		ASSERT_NE(figure->posture(posture), nullptr) << posture;
		EXPECT_NE(figure->face.expression(figure->posture(posture)->expression), nullptr) << posture;
	}
	ASSERT_EQ(figure->postureRules.size(), 7U);
	EXPECT_EQ(figure->postureRules[0].asleep, std::optional<bool>(true));
	EXPECT_TRUE(figure->postureRules[0].posture.empty()) << "none is no posture";
	EXPECT_EQ(figure->postureRules[1].episode, std::optional<bool>(true));
	EXPECT_EQ(figure->postureRules[1].posture, "upset");
	EXPECT_EQ(figure->postureRules[3].feeling, "delighted");
	EXPECT_FLOAT_EQ(figure->postureRules[3].withinGameMinutes, 30.0F);
	EXPECT_EQ(figure->postureRules[4].band, "Very low");
	EXPECT_FALSE(figure->postureRules[4].asleep.has_value());
	EXPECT_EQ(figure->face.expression("hurt")->eye, EyeShape::Shut);
	EXPECT_EQ(figure->face.expression("hurt")->mouth, MouthShape::Grimace);

	// A row's band is checked against the mood bands once those are loaded (loadWorkConfig).
	MoodConfig mood;
	ASSERT_TRUE(mood.loadFromFile(folder, "mood.xml"));
	EXPECT_TRUE(postureBandProblems("Human", *figure, mood).empty());
	edit("Human.xml", "<when band=\"Very low\" posture=\"tired\"/>", "<when band=\"Verylow\" posture=\"tired\"/>");
	const std::shared_ptr<const FigureDef> misspelt = load();
	ASSERT_NE(misspelt, nullptr);
	const std::vector<std::string> bandProblems = postureBandProblems("Human", *misspelt, mood);
	ASSERT_EQ(bandProblems.size(), 1U);
	EXPECT_EQ(bandProblems[0], "[Human] <postures>: <when band=\"Verylow\"> names no mood band (Content, Low, Very low, Collapsing), so it never matches");
	edit("Human.xml", "band=\"Verylow\"", "band=\"Very low\"");

	edit("Human.xml", "<when band=\"Collapsing\" posture=\"hurt\"/>", "<when band=\"Collapsing\" posture=\"limp\"/>");
	expectProblem("<when posture=\"limp\"> is none, or a <posture> of the figure's clips");
	edit("Human.xml", "posture=\"limp\"", "posture=\"hurt\"");
	report = {};
	edit("clips.xml", "<posture name=\"tired\" expression=\"tired\"", "<posture name=\"tired\" expression=\"weary\"");
	expectProblem("'weary' is no expression of the face");
	edit("clips.xml", "expression=\"weary\"", "expression=\"tired\"");
	report = {};
	edit("clips.xml", "<drive channel=\"headRoll\" offset=\"14\"/>", "<drive channel=\"headRoll\" offset=\"14\" fn=\"sine\" amp=\"4\"/>");
	expectProblem("a posture is a held stance, so its drives have no 'fn'");
	edit("clips.xml", "<drive channel=\"headRoll\" offset=\"14\" fn=\"sine\" amp=\"4\"/>", "<drive channel=\"headRoll\" offset=\"14\"/>");
	report = {};
	edit("clips.xml", "<drive channel=\"headRoll\" offset=\"14\"/>", "<drive channel=\"rootHeight\" offset=\"0.2\"/>");
	expectProblem("a posture leaves the root to the clip it is laid over");
	edit("clips.xml", "<drive channel=\"rootHeight\" offset=\"0.2\"/>", "<drive channel=\"sway\" offset=\"9\"/>");
	expectProblem("a posture has no sway");
	edit("clips.xml", "<drive channel=\"sway\" offset=\"9\"/>", "<drive channel=\"headRoll\" offset=\"14\"/>");
	report = {};
	edit("clips.xml", "<drive channel=\"leg.out\" offset=\"0\"/>", "<drive channel=\"leg.out\" side=\"alternate\" offset=\"0\"/>");
	expectProblem("a posture's drive is for the left, the right, or both, not alternate");
	edit("clips.xml", " side=\"alternate\" offset=\"0\"", " offset=\"0\"");
	report = {};
	edit("clips.xml", "<drive channel=\"headRoll\" offset=\"14\"/>", "<drive channel=\"headRoll\" offset=\"14\" amp=\"4\"/>");
	expectProblem("a posture is a held stance, so its drives have no 'amp'");
	EXPECT_EQ(report.issues.size(), 1U) << "and not the clip's own complaint that amp wants an fn";
	edit("clips.xml", "<drive channel=\"headRoll\" offset=\"14\" amp=\"4\"/>", "<drive channel=\"headRoll\" offset=\"14\"/>");
	report = {};
	for (const char* taken : {"none", "mood"}) {
		edit("clips.xml", "<posture name=\"joyful\"", std::string("<posture name=\"") + taken + "\"");
		expectProblem("none and mood are not names a posture can have");
		edit("clips.xml", std::string("<posture name=\"") + taken + "\"", "<posture name=\"joyful\"");
		report = {};
	}
	// A posture's walk is a clip that covers ground, on its feet with its hands free.
	for (const char* wrong : {"amble", "work", "carry"}) {
		edit("clips.xml", "walk=\"trudge\"", std::string("walk=\"") + wrong + "\"");
		expectProblem("'walk' is a clip with a stride, on its feet and its hands free (" + std::string(wrong) + ")");
		edit("clips.xml", std::string("walk=\"") + wrong + "\"", "walk=\"trudge\"");
		report = {};
	}
	// A row no colonist can reach: the same row again, a row after one with no condition, and a narrower row
	// after a wider one.
	edit("Human.xml", "<when band=\"Low\" posture=\"tired\"/>", "<when band=\"Low\" posture=\"tired\"/><when band=\"Low\" posture=\"hurt\"/>");
	expectProblem("<when band=\"Low\" posture=\"hurt\"> is never reached: a <when> before it matches whenever it would");
	EXPECT_EQ(report.issues.size(), 1U);
	edit("Human.xml", "<when band=\"Low\" posture=\"hurt\"/>", "");
	report = {};
	edit("Human.xml", "<when band=\"Low\" posture=\"tired\"/>", "<when posture=\"tired\"/>");
	expectProblem("<when band=\"Content\" posture=\"content\"> is never reached");
	EXPECT_EQ(report.issues.size(), 1U);
	edit("Human.xml", "<when posture=\"tired\"/>", "<when band=\"Low\" posture=\"tired\"/>");
	report = {};
	edit("Human.xml", "<when band=\"Low\" posture=\"tired\"/>", "<when band=\"Low\" posture=\"tired\"/><when band=\"Collapsing\" episode=\"true\" posture=\"upset\"/>");
	expectProblem("<when band=\"Collapsing\" episode=\"true\" posture=\"upset\"> is never reached");
	edit("Human.xml", "<when band=\"Collapsing\" episode=\"true\" posture=\"upset\"/>", "");
	report = {};
	// A feeling and how long it counts for go together, and a row for less of one is under a row for more of it.
	const std::string delighted = "<when feeling=\"delighted\" withinGameMinutes=\"30\" posture=\"joyful\"/>";
	for (const char* wrong : {"<when feeling=\"delighted\" posture=\"joyful\"/>", "<when withinGameMinutes=\"10\" posture=\"joyful\"/>"}) {
		edit("Human.xml", delighted, wrong);
		expectProblem("has a 'feeling' and a 'withinGameMinutes' above 0, or neither");
		edit("Human.xml", wrong, delighted);
	}
	const std::string shorter = "<when feeling=\"delighted\" withinGameMinutes=\"5\" posture=\"content\"/>";
	edit("Human.xml", delighted, delighted + shorter);
	expectProblem("<when feeling=\"delighted\" withinGameMinutes=\"5\" posture=\"content\"> is never reached");
	edit("Human.xml", shorter, "");
	report = {};

	// A row with no posture is one problem.
	edit("Human.xml", "<when band=\"Low\" posture=\"tired\"/>", "<when band=\"Low\"/>");
	expectProblem("<when band=\"Low\"> has a 'posture': none, or a <posture> of the figure's clips");
	EXPECT_EQ(report.issues.size(), 1U);
	edit("Human.xml", "<when band=\"Low\"/>", "<when band=\"Low\" posture=\"tired\"/>");
	report = {};
	edit("face.xml", "eye=\"lidded\"", "eye=\"winking\"");
	expectProblem("'eye' is open, closed, happy, lidded, angry, or shut (winking)");
}
