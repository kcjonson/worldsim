// The figure preview's model (skeleton-figures.md, section 8, stage 8): what there is to pick comes from the data, and
// picks become the key and the item the game would draw.

#include "FigureStage.h"

#include <assets/AssetRegistry.h>
#include <assets/TurnQuanta.h>
#include <assets/ViewConfig.h>
#include <ecs/figure/BodyRoll.h>
#include <ecs/figure/WornRoll.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <numbers>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace {

	constexpr float kPi = std::numbers::pi_v<float>;

	class FigureStageTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			const std::filesystem::path repo = test_support::repoRoot() / "assets";
			std::filesystem::copy(repo / "world" / "creatures" / "Human", temporary.path() / "Human");
			std::filesystem::copy(repo / "world" / "garments", temporary.path() / "garments", std::filesystem::copy_options::recursive);
			std::filesystem::copy(repo / "world" / "materials", temporary.path() / "materials", std::filesystem::copy_options::recursive);
			ASSERT_TRUE(assets::GameViewConfig::Get().loadFromFile(repo / "config", assets::kViewConfigFile));
			assets::AssetRegistry::Get().setSharedScriptsPath(repo / "shared" / "scripts");
			load();
		}
		void TearDown() override { assets::AssetRegistry::Get().clear(); }

		void load() {
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			registry.clear();
			registry.loadDefinitionsFromFolder(temporary.path().string(), assets::AssetChecks::Authoring);
			human = registry.getDefinition("Human");
			ASSERT_TRUE(human != nullptr && human->figure != nullptr);
		}

		void bring(const char* folder, const char* name) {
			std::filesystem::copy(test_support::repoRoot() / "assets" / "world" / folder / name, temporary.path() / name);
		}

		void addBefore(const char* file, const std::string& mark, const std::string& added) { replace(file, mark, added + mark); }

		void replace(const char* file, const std::string& mark, const std::string& with) {
			const std::filesystem::path path = temporary.path() / file;
			std::string					text;
			{
				std::ifstream in(path, std::ios::binary);
				text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
			}
			const size_t at = text.find(mark);
			ASSERT_NE(at, std::string::npos) << mark;
			text.replace(at, mark.size(), with);
			std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
		}

		[[nodiscard]] worldview::FigureStaging staged(
			const std::string& clip, float turn = 0.0F, assets::Viewpoint viewpoint = assets::Viewpoint::Game
		) const {
			worldview::FigurePicks picks = worldview::openingPicks(*human->figure);
			picks.clip = clip;
			picks.turnRadians = turn;
			picks.viewpoint = viewpoint;
			picks.posture = "tired";
			return worldview::stageFigure(*human->figure, picks, 0.0F);
		}

		[[nodiscard]] worldview::StagedFigure built(const worldview::FigureStaging& staging) const {
			worldview::FigureStager stager;
			return stager.build(staging, worldview::personLook(*human, nullptr, nullptr));
		}

		test_support::TempFolder	   temporary{"figure-stage"};
		const assets::AssetDefinition* human = nullptr;
	};

	bool offers(const std::vector<worldview::FigureOption>& options, const std::string& value) {
		return std::ranges::find(options, value, &worldview::FigureOption::value) != options.end();
	}

	TEST_F(FigureStageTest, WhatADataFileAddsIsThereToPickAfterAReload) {
		addBefore("Human/clips.xml", "<clip name=\"stand\"", "<clip name=\"wave\" period=\"1\"/>\n");
		addBefore("Human/clips.xml", "<posture name=\"content\"", "<posture name=\"smug\" expression=\"content\"/>\n");
		addBefore("Human/Human.xml", "<outfit name=\"Settler\"", "<outfit name=\"Bare\"/>\n");
		addBefore("Human/hair.xml", "<style name=\"Bald\"", "<style name=\"Shaved\" label=\"A shaved head\" ears=\"true\"/>\n");
		EXPECT_FALSE(offers(worldview::clipOptions(*human->figure), "wave"));
		load();
		const assets::FigureDef& figure = *human->figure;
		EXPECT_TRUE(offers(worldview::clipOptions(figure), "wave"));
		EXPECT_TRUE(offers(worldview::postureOptions(figure), "smug"));
		EXPECT_TRUE(offers(worldview::outfitOptions(figure), "Bare"));
		const std::vector<worldview::FigureOption> hair = worldview::hairOptions(figure);
		EXPECT_NE(std::ranges::find(hair, worldview::FigureOption{"Shaved", "A shaved head"}), hair.end());
	}

	TEST_F(FigureStageTest, PicksTheDataNoLongerHasGoBackToTheDefsOwn) {
		const assets::FigureDef&	 figure = *human->figure;
		const worldview::FigurePicks opening = worldview::openingPicks(figure);
		EXPECT_EQ(worldview::settledPicks(figure, opening), opening);

		worldview::FigurePicks picks = opening;
		picks.clip = "gone";
		picks.posture = "gone";
		picks.outfit = "gone";
		picks.body.hairStyle = "gone";
		picks.body.height = 9.0F;
		picks.body.girth = -1.0F;
		picks.level = uint8_t{200};
		const worldview::FigurePicks settled = worldview::settledPicks(figure, picks);
		EXPECT_EQ(settled.clip, opening.clip);
		EXPECT_EQ(settled.posture, opening.posture);
		EXPECT_EQ(settled.outfit, opening.outfit);
		EXPECT_EQ(settled.body.hairStyle, opening.body.hairStyle);
		EXPECT_FALSE(settled.level.has_value());
		EXPECT_EQ(settled.body.height, figure.body.ranges.height.to);
		EXPECT_EQ(settled.body.girth, figure.body.ranges.girth.from);
	}

	// A number the def rolls one value of has nothing to slide, and one that a term of the girth moves has, though its own
	// ends are one: over the girths the def rolls and no others.
	TEST_F(FigureStageTest, ANumberVariesOnlyWhenARollOfItDoes) {
		replace("Human/body.xml", "<legs      from=\"0.492\" to=\"0.542\"/>", "<legs from=\"0.515\" to=\"0.515\"/>");
		replace("Human/body.xml", "<hips      from=\"0.142\" to=\"0.192\" girth=\"0.022\"/>", "<hips from=\"0.16\" to=\"0.16\" girth=\"0.02\"/>");
		replace("Human/body.xml", "<girth     from=\"0\"     to=\"1\" power=\"1.25\"/>", "<girth from=\"0.25\" to=\"0.5\"/>");
		load();
		const auto limits = [&](const char* id) {
			return worldview::bodyLimits(*human->figure, *std::ranges::find(ecs::kBodyFields, id, &ecs::BodyField::id));
		};
		EXPECT_FALSE(limits("legs").varies());
		EXPECT_EQ(worldview::settledPicks(*human->figure, worldview::openingPicks(*human->figure)).body.legs, 0.515F);
		EXPECT_TRUE(limits("height").varies());
		EXPECT_TRUE(limits("hips").varies());
		EXPECT_FLOAT_EQ(limits("hips").least, 0.165F);
		EXPECT_FLOAT_EQ(limits("hips").most, 0.17F);
		EXPECT_FLOAT_EQ(worldview::largestBody(*human->figure).hips, 0.17F);
	}

	TEST(FigureCountsTest, TheMostOfAClipIsSaidOnlyOnceEveryStepIsBuilt) {
		std::vector<std::optional<worldview::StagedFigure>> steps(3);
		steps[0] = worldview::StagedFigure{.vertices = 90, .triangles = 30};
		steps[1] = worldview::StagedFigure{.vertices = 60, .triangles = 40};
		EXPECT_FALSE(worldview::figureCounts(steps, 1).wholeClip);
		EXPECT_EQ(worldview::figureCounts(steps, 1).vertices, 60U) << "the shown step's own";

		steps[2] = worldview::StagedFigure{.vertices = 10, .triangles = 5};
		const worldview::FigureCounts whole = worldview::figureCounts(steps, 2);
		EXPECT_TRUE(whole.wholeClip);
		EXPECT_EQ(whole.vertices, 90U);
		EXPECT_EQ(whole.triangles, 40U);

		steps[1] = worldview::StagedFigure{.error = "too many"};
		EXPECT_EQ(worldview::figureCounts(steps, 2).error, "too many");
		EXPECT_EQ(worldview::figureCounts(steps, 2).vertices, 0U);
	}

	// The preview opens on the body the still picture and an unrolled colonist have.
	TEST_F(FigureStageTest, TheOpeningBodyIsTheDefsBaseBody) {
		const assets::FigureDef&	 figure = *human->figure;
		const assets::BodyParameters opened = ecs::bodyParameters(worldview::openingPicks(figure).body, figure);
		const assets::BodyParameters& base = figure.body.base;
		EXPECT_EQ(opened.height, base.height);
		EXPECT_EQ(opened.head, base.head);
		EXPECT_EQ(opened.skin.r, base.skin.r);
		EXPECT_EQ(opened.hairColor.r, base.hairColor.r);
		EXPECT_EQ(opened.hairStyle, base.hairStyle);
	}

	TEST_F(FigureStageTest, AKeyChangesWithWhatIsPickedAndOnlyThen) {
		EXPECT_EQ(staged("stand").key, staged("stand").key);
		EXPECT_NE(staged("stand").key, staged("walk").key);
		EXPECT_NE(staged("stand").key, staged("stand", 0.0F, assets::Viewpoint::Front).key);
		EXPECT_NE(staged("stand").key, staged("stand", kPi / 2.0F).key);
		// A turn smaller than a step of the figure's own is no new mesh.
		EXPECT_EQ(staged("stand").key, staged("stand", 0.01F).key);
		EXPECT_NE(staged("stand").key.posture, nullptr);
		EXPECT_EQ(staged("sleep").key.posture, nullptr) << "a sleeper takes no posture";
	}

	TEST_F(FigureStageTest, AClipWithNothingInTheDataToUseIsShownWithoutIt) {
		for (const char* clip : {"sit", "workAtSurface", "carry", "hold", "sleep", "stand"}) {
			const worldview::FigureStaging staging = staged(clip);
			EXPECT_FALSE(staging.item.has_value()) << clip;
			const worldview::StagedFigure drawn = built(staging);
			EXPECT_TRUE(drawn.error.empty()) << clip << ": " << drawn.error;
			EXPECT_EQ(drawn.pieces.size(), 1U) << clip;
		}
	}

	TEST_F(FigureStageTest, ASitterIsCutAmongTheStripsOfTheSeatTheDataHas) {
		bring("furniture", "Chair");
		load();
		for (const float turn : {0.0F, kPi / 2.0F, kPi, 2.5F}) {
			const worldview::FigureStaging staging = staged("sit", turn);
			ASSERT_TRUE(staging.item.has_value());
			EXPECT_EQ(staging.item->def->defName, "Chair");
			// The chair faces the way he does, and he is where its use pose puts him.
			EXPECT_NEAR(std::cos(worldview::figureTurn(staging.key) - assets::turnRadiansFromQuanta(staging.itemTurnQuanta)), 1.0F, 1e-4F);
			EXPECT_NEAR(glm::length(staging.itemFromFigure), glm::length(*staging.item->def->usePose->point), 1e-4F);
			EXPECT_GT(staging.key.restTopMillimeters, 0);
			const worldview::StagedFigure drawn = built(staging);
			EXPECT_TRUE(drawn.error.empty()) << drawn.error;
			EXPECT_GT(drawn.slices, 0U);
		}
	}

	TEST_F(FigureStageTest, AWorkersHandsRestOnTheBenchBeforeHim) {
		bring("stations", "Workbench");
		load();
		const worldview::FigureStaging staging = staged("workAtSurface");
		ASSERT_TRUE(staging.item.has_value());
		// Facing the viewer, the bench is between them and nearer.
		EXPECT_GT(staging.itemFromFigure.y, 0.3F);
		EXPECT_NEAR(staging.itemFromFigure.x, 0.0F, 1e-3F);
		EXPECT_EQ(staging.key.handSurfaceMillimeters, worldview::keyMillimeters(staging.item->def->usePose->hands->topMeters));
		EXPECT_GT(staging.key.handForwardMillimeters, 0);
	}

	TEST_F(FigureStageTest, ACarrierHoldsThePackagedFurnitureBetweenHisTwoRuns) {
		bring("furniture", "Chair");
		bring("ui", "PackagingCrate");
		load();
		const worldview::FigureStaging staging = staged("carry");
		ASSERT_TRUE(staging.item.has_value());
		EXPECT_GT(staging.key.carriedHalfWidthMillimeters, 0);
		EXPECT_GT(built(staging).pieces.size(), 2U);
	}

	// No item can be drawn from the front, so he holds the pose it gives him and stands alone in the picture.
	TEST_F(FigureStageTest, SeenFromTheFrontHeHoldsAnItemsPoseWithoutTheItem) {
		bring("furniture", "Chair");
		bring("stations", "Workbench");
		bring("ui", "PackagingCrate");
		load();
		for (const char* clip : {"sit", "workAtSurface", "carry", "hold"}) {
			const worldview::FigureStaging inGame = staged(clip);
			const worldview::FigureStaging front = staged(clip, 0.0F, assets::Viewpoint::Front);
			ASSERT_TRUE(front.item.has_value()) << clip;
			EXPECT_TRUE(inGame.drawsItem()) << clip;
			EXPECT_FALSE(front.drawsItem()) << clip;
			EXPECT_EQ(front.key.restTopMillimeters, inGame.key.restTopMillimeters) << clip;
			EXPECT_EQ(front.key.handSurfaceMillimeters, inGame.key.handSurfaceMillimeters) << clip;
			const worldview::StagedFigure drawn = built(front);
			EXPECT_TRUE(drawn.error.empty()) << clip << ": " << drawn.error;
			EXPECT_EQ(drawn.pieces.size(), 1U) << clip;
			EXPECT_EQ(drawn.orderLoops, 0) << clip;
			EXPECT_NEAR(drawn.high.y, 0.0F, 0.06F) << clip << ": his feet are on the ground";
		}
	}

	// One box for every body and turn is what keeps him from changing size as the sliders move.
	TEST_F(FigureStageTest, TheStageHoldsTheSmallestAndLargestBodyAtEveryTurn) {
		using enum assets::Viewpoint;
		for (const auto& [clip, posture, viewpoint] :
			 {std::tuple{"stand", "", Game},
			  std::tuple{"stand", "joyful", Game},
			  std::tuple{"walk", "", Game},
			  std::tuple{"sleep", "", Game},
			  std::tuple{"stand", "joyful", Front},
			  std::tuple{"walk", "", Front},
			  std::tuple{"sleep", "", Front}}) {
			const worldview::StageBox box = worldview::stageBox(*human, clip, posture, viewpoint);
			ecs::Body				  smallest = worldview::largestBody(*human->figure);
			for (const ecs::BodyField& field : ecs::kBodyFields) {
				smallest.*field.value = worldview::bodyLimits(*human->figure, field).least;
			}
			const assets::FigureLook look = worldview::personLook(*human, &smallest, nullptr);
			worldview::FigureStager	 stager;
			for (int turn = 0; turn < 16; ++turn) {
				worldview::FigurePicks picks = worldview::openingPicks(*human->figure);
				picks.clip = clip;
				picks.posture = posture;
				picks.viewpoint = viewpoint;
				picks.turnRadians = kPi * static_cast<float>(turn) / 8.0F;
				const worldview::StagedFigure drawn = stager.build(worldview::stageFigure(*human->figure, picks, 0.0F), look);
				EXPECT_GE(drawn.low.x, box.low.x) << clip << turn;
				EXPECT_GE(drawn.low.y, box.low.y) << clip << turn;
				EXPECT_LE(drawn.high.x, box.high.x) << clip << turn;
				EXPECT_LE(drawn.high.y, box.high.y) << clip << turn;
			}
		}
	}

	TEST_F(FigureStageTest, AGarmentIsShownOverTheUnderclothesOnTheFigureItFits) {
		using enum assets::Viewpoint;
		EXPECT_EQ(worldview::shownFigure("Human"), human);
		EXPECT_EQ(worldview::shownFigure("LongCoat"), human);
		EXPECT_EQ(worldview::shownFigure("gone"), nullptr);

		worldview::FigurePicks picks = worldview::openingPicks(*human->figure);
		picks.body = worldview::largestBody(*human->figure);
		EXPECT_EQ(worldview::shownLook("Human", picks).garments.size(), human->figure->outfits.front().wears.size());

		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const auto					 under = registry.getDefinition("Underclothes")->garment;
		worldview::FigureStager		 stager;
		for (const auto viewpoint : {Front, Game}) {
			picks.viewpoint = viewpoint;
			const worldview::StageBox box = worldview::stageBox(*human, picks.clip, picks.posture, viewpoint);
			for (const std::string& name : registry.getDefinitionNames()) {
				if (registry.getDefinition(name)->garment == nullptr) {
					continue; // Human, and the cloths
				}
				const assets::FigureLook look = worldview::shownLook(name, picks);
				ASSERT_EQ(look.garments.size(), name == "Underclothes" ? 1U : 2U) << name;
				EXPECT_EQ(look.garments.front(), under) << name;
				EXPECT_EQ(look.garments.back(), registry.getDefinition(name)->garment) << name;
				for (int turn = 0; turn < 8; ++turn) {
					picks.turnRadians = kPi * static_cast<float>(turn) / 4.0F;
					const worldview::StagedFigure drawn = stager.build(worldview::stageFigure(*human->figure, picks, 0.0F), look);
					const bool inside = drawn.low.x >= box.low.x && drawn.low.y >= box.low.y && drawn.high.x <= box.high.x &&
										drawn.high.y <= box.high.y;
					EXPECT_TRUE(inside) << name << " at turn " << turn;
				}
			}
		}
		std::filesystem::remove_all(temporary.path() / "Human");
		assets::AssetRegistry::Get().clear();
		assets::AssetRegistry::Get().loadDefinitionsFromFolder(temporary.path().string(), assets::AssetChecks::Authoring);
		EXPECT_EQ(worldview::shownFigure("LongCoat"), nullptr);
	}

	// The Equipped tab's box: from the front, facing the viewer, whoever he is and whatever he wears.
	TEST_F(FigureStageTest, TheStageHoldsEveryOutfitAndHairStyleOnTheLargestBody) {
		const assets::FigureDef&	   figure = *human->figure;
		const worldview::StageBox	   box = worldview::stageBox(*human, "stand", "", assets::Viewpoint::Front, 1);
		const worldview::FigureStaging staging = worldview::stageFigure(figure, worldview::openingPicks(figure), 0.0F);
		worldview::FigureStager		   stager;
		for (const assets::OutfitDef& outfit : figure.outfits) {
			const ecs::WornLooks worn = ecs::wornOutfit(outfit, assets::AssetRegistry::Get());
			for (const assets::HairStyleDef& style : figure.hair.styles) {
				ecs::Body body = worldview::largestBody(figure);
				body.hairStyle = style.name;
				const worldview::StagedFigure drawn = stager.build(staging, worldview::personLook(*human, &body, &worn));
				EXPECT_TRUE(drawn.low.x >= box.low.x && drawn.low.y >= box.low.y && drawn.high.x <= box.high.x && drawn.high.y <= box.high.y)
					<< outfit.name << ", " << style.name;
			}
		}
	}

} // namespace
