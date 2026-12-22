// A colonist's rolled body (skeleton-figures.md, section 4.3): one seed is one person, and every number is inside the
// range the shipped human's body.xml gives it.

#include "BodyRoll.h"

#include <assets/AssetRegistry.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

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
		// Ten draws whatever came out, so what is rolled after a body does not depend on the body.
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
			// Styles and beards are not rolled yet: everyone has the base body's hair and no beard.
			EXPECT_EQ(bodyParameters(body, *figure).hairStyle, rules.base.hairStyle);
			EXPECT_EQ(body.beard, assets::Beard::None);
		}
		EXPECT_EQ(skins.size(), rules.skins.size());
		EXPECT_EQ(hairColors.size(), rules.hairColors.size());
	}

	TEST_F(BodyRollTest, ABodysParametersAreItsNumbersAndItsPalettesColours) {
		const Body					 body{.height = 1.8F, .legs = 0.5F, .shoulders = 0.2F, .hips = 0.16F, .girth = 0.4F, .muscle = 0.6F,
										  .chest = 0.2F, .head = 1.0F, .skin = 3, .hairColor = 200, .hairStyle = 0, .beard = assets::Beard::None};
		const assets::BodyParameters person = bodyParameters(body, *figure);
		EXPECT_FLOAT_EQ(person.height, 1.8F);
		EXPECT_FLOAT_EQ(person.muscle, 0.6F);
		EXPECT_EQ(person.skin.toVec4(), figure->body.skins[3].toVec4());
		EXPECT_EQ(person.hairColor.toVec4(), figure->body.hairColors.back().toVec4()) << "an index past the palette takes its last colour";
	}

} // namespace ecs
