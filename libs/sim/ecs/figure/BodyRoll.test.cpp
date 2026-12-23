// A colonist's rolled body (skeleton-figures.md, section 4.3): one seed is one person, and every number is inside the
// range the shipped human's body.xml gives it.

#include "BodyRoll.h"

#include "ecs/figure/WornRoll.h"

#include <assets/AssetRegistry.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <filesystem>

#include <memory>
#include <random>
#include <set>

namespace ecs {

	namespace {

		class BodyRollTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				const std::filesystem::path world = test_support::repoRoot() / "assets" / "world";
				std::filesystem::copy(world / "creatures" / "Human", temporary.path() / "Human");
				std::filesystem::copy(world / "garments", temporary.path() / "garments", std::filesystem::copy_options::recursive);
				std::filesystem::copy(world / "materials", temporary.path() / "materials", std::filesystem::copy_options::recursive);
				assets::AssetRegistry& registry = assets::AssetRegistry::Get();
				registry.clear();
				registry.loadDefinitionsFromFolder(temporary.path().string(), assets::AssetChecks::Authoring);
				const assets::AssetDefinition* human = registry.getDefinition("Human");
				ASSERT_TRUE(human != nullptr && human->figure != nullptr);
				figure = human->figure;
			}
			void TearDown() override { assets::AssetRegistry::Get().clear(); }

			test_support::TempFolder				 temporary{"body-roll"};
			std::shared_ptr<const assets::FigureDef> figure;
		};

	} // namespace

	TEST_F(BodyRollTest, OneSeedIsOnePersonAndSeedsDiffer) {
		std::mt19937 first(7);
		std::mt19937 again(7);
		std::mt19937 other(8);
		const Body	 body = rollBody(*figure, first);
		EXPECT_EQ(body, rollBody(*figure, again));
		EXPECT_NE(body, rollBody(*figure, other));
		// Ten draws, this seed's palette draws not being rejected ones.
		std::mt19937 counted(7);
		counted.discard(10);
		EXPECT_EQ(first(), counted());
	}

	TEST_F(BodyRollTest, EveryDrawIsInsideItsRange) {
		const assets::BodyDef& rules = figure->body;
		std::set<uint8_t>	   skins;
		std::set<uint8_t>	   hairColors;
		for (uint32_t seed = 0; seed < 2000; ++seed) {
			std::mt19937 rng(seed);
			const Body	 body = rollBody(*figure, rng);
			for (const BodyField& field : kBodyFields) {
				const assets::BodyRange& range = rules.ranges.*field.range;
				const float				 low = range.from + range.girth * body.girth + range.muscle * body.muscle;
				EXPECT_GE(body.*field.value, low) << field.id << " seed " << seed;
				EXPECT_LE(body.*field.value, low + (range.to - range.from)) << field.id << " seed " << seed;
			}
			ASSERT_LT(body.skin, rules.skins.size());
			ASSERT_LT(body.hairColor, rules.hairColors.size());
			skins.insert(body.skin);
			hairColors.insert(body.hairColor);
			// The body's roll leaves the hair to rollHair: the base body's style and no beard.
			EXPECT_EQ(bodyParameters(body, *figure).hairStyle, rules.base.hairStyle);
			EXPECT_EQ(body.beard, assets::Beard::None);
		}
		EXPECT_EQ(skins.size(), rules.skins.size());
		EXPECT_EQ(hairColors.size(), rules.hairColors.size());
	}

	// Section 4.3: the style by the styles' weights, a beard on 45% of those whose style allows one, half of them full.
	TEST_F(BodyRollTest, HairIsRolledByItsWeightsAndItsBeardShares) {
		const assets::HairDef& hair = figure->hair;
		std::vector<int>	   styles(hair.styles.size(), 0);
		int					   allowed = 0;
		int					   bearded = 0;
		int					   full = 0;
		const int			   people = 8000;
		for (uint32_t seed = 0; seed < static_cast<uint32_t>(people); ++seed) {
			std::mt19937 rng(seed);
			Body		 body = rollBody(*figure, rng);
			const Body	 before = body;
			std::mt19937 counted = rng;
			rollHair(*figure, body, rng);
			counted.discard(3);
			ASSERT_EQ(rng(), counted()) << "three draws whatever comes up";
			const auto rolled = std::ranges::find(hair.styles, body.hairStyle, &assets::HairStyleDef::name);
			ASSERT_NE(rolled, hair.styles.end()) << body.hairStyle;
			Body unrolled = body;
			unrolled.hairStyle = before.hairStyle;
			unrolled.beard = before.beard;
			ASSERT_EQ(unrolled, before) << "the hair's roll changes nothing else of him";
			++styles[static_cast<size_t>(rolled - hair.styles.begin())];
			if (!rolled->beard) {
				ASSERT_EQ(body.beard, assets::Beard::None) << rolled->name;
				continue;
			}
			++allowed;
			bearded += body.beard != assets::Beard::None ? 1 : 0;
			full += body.beard == assets::Beard::Full ? 1 : 0;
		}
		float total = 0.0F;
		for (const assets::HairStyleDef& style : hair.styles) {
			total += style.weight;
		}
		for (size_t style = 0; style < styles.size(); ++style) {
			EXPECT_NEAR(static_cast<float>(styles[style]) / static_cast<float>(people), hair.styles[style].weight / total, 0.02F) << hair.styles[style].name;
		}
		EXPECT_NEAR(static_cast<float>(bearded) / static_cast<float>(allowed), hair.beards.chance, 0.03F);
		EXPECT_NEAR(static_cast<float>(full) / static_cast<float>(bearded), hair.beards.fullShare, 0.04F);
	}

	TEST_F(BodyRollTest, AStyleThatWeighsNothingIsNeverRolled) {
		assets::FigureDef edited = *figure;
		for (assets::HairStyleDef& style : edited.hair.styles) {
			style.weight = style.name == "Crop" || style.name == "Long" ? 1.0F : 0.0F;
		}
		for (uint32_t seed = 0; seed < 500; ++seed) {
			std::mt19937 rng(seed);
			Body		 body = rollBody(edited, rng);
			rollHair(edited, body, rng);
			ASSERT_TRUE(body.hairStyle == "Crop" || body.hairStyle == "Long") << body.hairStyle;
		}
	}

	// A seed's colonist is who he was before hair was rolled: the hair's draws come after the body's and the clothes'.
	TEST_F(BodyRollTest, RollingHairLastLeavesTheBodyAndClothesOfASeedAsTheyWere) {
		for (uint32_t seed = 0; seed < 200; ++seed) {
			std::mt19937 withHair(seed);
			std::mt19937 without(seed);
			Body		 body = rollBody(*figure, withHair);
			const WornLooks worn = rollWorn(*figure, assets::AssetRegistry::Get(), withHair);
			rollHair(*figure, body, withHair);
			const Body bare = rollBody(*figure, without);
			EXPECT_EQ(rollWorn(*figure, assets::AssetRegistry::Get(), without), worn);
			body.hairStyle = bare.hairStyle;
			body.beard = bare.beard;
			EXPECT_EQ(body, bare);
		}
	}

	TEST_F(BodyRollTest, ABodysParametersAreItsNumbersAndItsPalettesColours) {
		const Body					 body{.height = 1.8F, .legs = 0.5F, .shoulders = 0.2F, .hips = 0.16F, .girth = 0.4F, .muscle = 0.6F,
										  .chest = 0.2F, .head = 1.0F, .skin = 3, .hairColor = 200, .hairStyle = "Crest", .beard = assets::Beard::None};
		const assets::BodyParameters person = bodyParameters(body, *figure);
		EXPECT_FLOAT_EQ(person.height, 1.8F);
		EXPECT_FLOAT_EQ(person.muscle, 0.6F);
		EXPECT_EQ(person.skin.toVec4(), figure->body.skins[3].toVec4());
		EXPECT_EQ(person.hairColor.toVec4(), figure->body.hairColors.back().toVec4()) << "an index past the palette takes its last colour";
		EXPECT_EQ(person.hairStyle, "Crest");
	}

	// A body holds its style's name, so the styles can be put in another order, or added to, under a living colonist.
	TEST_F(BodyRollTest, AStyleIsHeldByNameWhateverOrderTheFileHasThemIn) {
		assets::FigureDef reordered = *figure;
		std::ranges::reverse(reordered.hair.styles);
		for (uint32_t seed = 0; seed < 50; ++seed) {
			std::mt19937 rng(seed);
			Body		 body = rollBody(*figure, rng);
			rollHair(*figure, body, rng);
			EXPECT_EQ(bodyParameters(body, reordered).hairStyle, bodyParameters(body, *figure).hairStyle);
		}
	}

} // namespace ecs
