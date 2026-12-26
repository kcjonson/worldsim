// Which garments can be worn together and which lies over which (skeleton-figures.md, sections 4.7 and 4.8), and what
// an outfit puts on a figure beyond one layer a bone (section 5.5): the hang, the cap, the pack, and the shell, on the
// lean, heavy, and brawny ends of the body, and every shipped outfit as one mesh at every detail level.

#include "assets/figure/FigureGarments.h"

#include "assets/DetailLevels.h"
#include "assets/figure/Figure.test.h"
#include "assets/figure/GarmentDrawings.test.h"
#include "assets/figure/FigureMesh.h"
#include "assets/figure/FigureRings.h"

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

using namespace assets;

namespace {

	constexpr float kFinest = 96.0F;
	constexpr std::array<const char*, 6> kOutfits = {"Underclothes", "Settler", "Coat", "Jacket", "Guard", "Traveller"};

	struct Build {
		const char* name;
		float		girth;
		float		muscle;
	};
	constexpr std::array<Build, 4> kBuilds = {{{"lean", 0.0F, 0.0F}, {"heavy", 1.0F, 0.0F}, {"brawny", 0.0F, 1.0F}, {"heavy and brawny", 1.0F, 1.0F}}};

	class FigureGarmentsTest : public ::testing::Test {
	  protected:
		static void SetUpTestSuite() { human = new HumanFigure(loadHumanFigure()); }
		static void TearDownTestSuite() {
			delete human;
			human = nullptr;
		}
		void SetUp() override { ASSERT_NE(human->figure, nullptr); }

		/// A figure posed and dressed, and what its outfit adds to it.
		struct Dressed {
			FigurePose					pose;
			std::vector<FigurePartSpan> spans;
			std::vector<DressedPart>	bones;
			FigureGarments				garments;
		};

		[[nodiscard]] static Dressed
		dress(const FigureBody& body, const std::vector<FigureWorn>& outfit, const char* clipName, float phase, float density = kFinest) {
			const FigureDef& figure = *human->figure;
			const ClipDef&	 clip = *figure.clip(clipName);
			Dressed			 dressed;
			dressed.pose = poseFigure(figure, body, clip, evaluateClip(figure, clip, phase, body.girth), {}, 0.0F);
			dressed.spans = figurePartSpans(figure.skeleton, dressed.pose);
			dressed.bones = dressFigure(figure, body, outfit, density, clip);
			dressed.garments = wearGarments({
				.figure = figure,
				.body = body,
				.outfit = outfit,
				.dressed = dressed.bones,
				.pose = dressed.pose,
				.spans = dressed.spans,
				.pixelsPerMeter = density,
				.clip = clip,
			});
			return dressed;
		}

		/// The named garments put on one after another, each in its own colours.
		[[nodiscard]] static std::vector<FigureWorn> wearing(const std::vector<std::string>& names) {
			std::vector<FigureWorn> worn;
			for (const std::string& name : names) {
				putOn(worn, human->worn(name));
			}
			return worn;
		}

		[[nodiscard]] static std::vector<std::string> namesOf(const std::vector<FigureWorn>& outfit) {
			std::vector<std::string> names;
			for (const FigureWorn& worn : outfit) {
				names.push_back(std::ranges::find(human->garments, worn.garment, [](const auto& entry) { return entry.second.get(); })->first);
			}
			return names;
		}

		[[nodiscard]] static FigureMeshArgs argsOf(const FigureBody& body, const std::vector<FigureWorn>& outfit, const char* clip, float phase, float turnDegrees, float density) {
			return {
				.figure = *human->figure,
				.body = body,
				.outfit = outfit,
				.clip = *human->figure->clip(clip),
				.phase = phase,
				.turnRadians = turnDegrees * std::numbers::pi_v<float> / 180.0F,
				.pins = {.handSurface = 0.9F},
				.level = detailLevelFor(human->figure->detailLevels, density),
				.view = human->view,
			};
		}
		[[nodiscard]] static FigureMesh mesh(const FigureBody& body, const std::vector<FigureWorn>& outfit, const char* clip, float phase, float turnDegrees, float density) {
			return buildFigureMesh(argsOf(body, outfit, clip, phase, turnDegrees, density));
		}

		[[nodiscard]] static bool hasColor(const FigureMesh& built, cedar::Color color) {
			return std::ranges::any_of(built.mesh.colors, [&](const cedar::Color& vertex) {
				return std::abs(vertex.r - color.r) < 1.0e-4F && std::abs(vertex.g - color.g) < 1.0e-4F && std::abs(vertex.b - color.b) < 1.0e-4F;
			});
		}

		static HumanFigure* human;
	};

	HumanFigure* FigureGarmentsTest::human = nullptr;

	float reachOf(const LoftSection& section) {
		return std::max(section.width, section.depth);
	}

	GarmentDef garmentIn(std::vector<ClothingSlot> wornIn, bool onBack = false) {
		GarmentDef garment;
		garment.wornIn = std::move(wornIn);
		garment.onBack = onBack;
		return garment;
	}

} // namespace

// A drawn hem is a place on the body, not a length: at the ankle, or the same share of the way down any shin.
TEST_F(FigureGarmentsTest, ADrawnHemIsAtThePlaceOnTheLegItIsDrawnAt) {
	HumanFigure				 drawn = *human;
	test_support::TempFolder folder{"figure-garments-hem"};
	addTestGarments(drawn, folder.path());
	const size_t legs = 0;
	ASSERT_EQ(human->figure->skeleton.limbs[legs].mount, human->figure->skeleton.rootJoint);
	for (const float shins : {0.7F, 1.0F, 1.3F}) {
		FigureBody body = human->body;
		body.boneLengths[SkeletonDef::limbBone(legs, 1)] *= shins;
		for (const auto& [name, down] : {std::pair{"SlotDress", 1.0F}, std::pair{"OpenCoat", 0.6F}}) {
			const std::vector<FigureWorn> worn = {drawn.worn(name)};
			const Dressed				  dressed = dress(body, worn, "walk", 0.1F);
			ASSERT_EQ(dressed.garments.hangs.size(), 1U);
			glm::vec3 hem{0.0F};
			for (const size_t side : {kLeftSide, kRightSide}) {
				hem += glm::mix(dressed.pose.joints[limbJoint(legs, side, 1)], dressed.pose.joints[limbJoint(legs, side, 2)], down) / 2.0F;
			}
			EXPECT_LT(glm::distance(dressed.garments.hangs.front().end, hem), 1.0e-3F) << name << " on shins of " << shins;
		}
	}
}

// Of two hanging garments the outer holds the inner, down to whichever hem is higher.
TEST_F(FigureGarmentsTest, AnOuterHangHoldsTheOneUnderIt) {
	HumanFigure				 drawn = *human;
	test_support::TempFolder folder{"figure-garments-hangs"};
	addTestGarments(drawn, folder.path());
	const float exponent = std::ranges::find(human->figure->body.parts, std::string("torso"), &BodyPartDef::bone)->exponent;
	for (const char* outer : {"OpenCoat", "LongCoat"}) {
		const std::vector<FigureWorn> worn = {
			drawn.worn("SlotDress"), drawn.worn(outer)
		};
		for (const Build& build : kBuilds) {
			for (const char* clip : {"walk", "work", "sit", "sleep"}) {
				for (const float phase : {0.0F, 0.25F, 0.6F}) {
					const Dressed dressed = dress(human->built(build.girth, build.muscle), worn, clip, phase);
					ASSERT_EQ(dressed.garments.hangs.size(), 2U);
					const FigureHang& over = dressed.garments.hangs[1];
					const LoftSpec	  under = loftOf(dressed.garments.hangs[0], dressed.pose, exponent);
					const LoftSpec	  holder = loftOf(over, dressed.pose, exponent);
					float			  most = 0.0F;
					for (int step = 0; step < 16 * 13; ++step) {
						const float		bearing = static_cast<float>(step % 16) * 22.5F;
						const glm::vec3 point = surfaceAt(under, {}, static_cast<float>(step / 16) / 12.0F, bearing, 0.0F).point;
						const glm::vec3 offset = point - holder.start;
						const float		at = glm::dot(offset, holder.along) / holder.length;
						// The underside of a lap is out of sight.
						if (at > 1.0F || (over.fallsTo.has_value() && (point.z < *over.fallsTo || (bearing > 90.0F && bearing < 270.0F)))) {
							continue;
						}
						const LoftSection section = sectionAt(holder.keys, std::max(at, 0.0F));
						most = std::max(most, std::pow(std::abs(glm::dot(offset, holder.across)) / section.width, exponent) +
												  std::pow(std::abs(glm::dot(offset, holder.front) - section.forward) / section.depth, exponent));
					}
					EXPECT_LE(most, 1.0F) << outer << ", " << build.name << ", " << clip << " at " << phase;
				}
			}
		}
	}
}

TEST_F(FigureGarmentsTest, TwoGarmentsClashOnlyWhenTheyShareASlotOrTheBack) {
	const auto shipped = [](const char* first, const char* second) { return clashingPlace(*human->garments.at(first), *human->garments.at(second)); };
	EXPECT_EQ(shipped("LongCoat", "PaddedJacket"), "Outerwear") << "nobody wears two coats";
	EXPECT_EQ(shipped("Shoes", "Boots"), "Footwear");
	EXPECT_EQ(shipped("Shirt", "Shirt"), "Tops");
	EXPECT_EQ(shipped("Backpack", "Backpack"), "the back");
	EXPECT_EQ(shipped("PaddedJacket", "Breastplate"), std::nullopt) << "a jacket goes over a breastplate";
	EXPECT_EQ(shipped("Boots", "Trousers"), std::nullopt) << "boots reach up the shin and are footwear alone";
	EXPECT_EQ(shipped("LongCoat", "Backpack"), std::nullopt);

	const GarmentDef dress = garmentIn({ClothingSlot::Tops, ClothingSlot::Bottoms});
	EXPECT_EQ(clashingPlace(dress, *human->garments.at("Shirt")), "Tops");
	EXPECT_EQ(clashingPlace(dress, *human->garments.at("Trousers")), "Bottoms");

	// The back is taken up beside whatever slot the rest of the garment is in.
	const GarmentDef cape = garmentIn({ClothingSlot::Neck}, true);
	EXPECT_EQ(clashingPlace(cape, *human->garments.at("Backpack")), "the back");
	EXPECT_EQ(clashingPlace(garmentIn({ClothingSlot::Neck}), *human->garments.at("Backpack")), std::nullopt);
}

TEST_F(FigureGarmentsTest, TheFirstSlotAGarmentIsWornInDecidesWhatItLiesOver) {
	// The order in docs/design/game-systems/colonists/clothing/slots.md, the back outside it all.
	std::vector<GarmentDef> innermostFirst;
	for (const ClothingSlot slot : {
			 ClothingSlot::Underwear, ClothingSlot::Tops, ClothingSlot::Bottoms, ClothingSlot::Footwear, ClothingSlot::Midlayer, ClothingSlot::Belt,
			 ClothingSlot::Outerwear, ClothingSlot::Hands, ClothingSlot::Neck, ClothingSlot::Face, ClothingSlot::Eyes, ClothingSlot::Head
		 }) {
		innermostFirst.push_back(garmentIn({slot}));
	}
	innermostFirst.push_back(garmentIn({}, true));
	ASSERT_EQ(innermostFirst.size(), kClothingSlotNames.size() + 1);
	for (size_t outer = 0; outer < innermostFirst.size(); ++outer) {
		for (size_t inner = 0; inner < innermostFirst.size(); ++inner) {
			EXPECT_EQ(wornInside(innermostFirst[inner], innermostFirst[outer]), inner < outer) << inner << " in " << outer;
		}
	}

	// A suit with its own boots goes over a sweater, and pyjamas with feet under one.
	const GarmentDef sweater = garmentIn({ClothingSlot::Midlayer});
	EXPECT_TRUE(wornInside(sweater, garmentIn({ClothingSlot::Outerwear, ClothingSlot::Footwear})));
	EXPECT_TRUE(wornInside(garmentIn({ClothingSlot::Tops, ClothingSlot::Bottoms, ClothingSlot::Footwear}), sweater));
}

TEST_F(FigureGarmentsTest, PuttingAGarmentOnTakesOffWhatItClashesWith) {
	const auto put = [](std::vector<FigureWorn>& worn, const char* name) {
		return namesOf(putOn(worn, human->worn(name)));
	};
	using Names = std::vector<std::string>;
	std::vector<FigureWorn> worn = human->wearing("Coat");
	EXPECT_EQ(put(worn, "Breastplate"), Names{});
	EXPECT_EQ(put(worn, "PaddedJacket"), Names{"LongCoat"});
	EXPECT_EQ(namesOf(worn), (Names{"Shirt", "Trousers", "Boots", "Breastplate", "PaddedJacket"})) << "the jacket goes over the breastplate";

	const GarmentDef dress = garmentIn({ClothingSlot::Tops, ClothingSlot::Bottoms});
	EXPECT_EQ(namesOf(putOn(worn, {.garment = &dress, .colors = {}})), (Names{"Shirt", "Trousers"}));
	EXPECT_EQ(worn.front().garment, &dress);
	EXPECT_EQ(worn.size(), 4U);
}

// The order an outfit is written in decides nothing: every shipped outfit, in every order, is the same garments
// innermost first, with the trousers over the shirt.
TEST_F(FigureGarmentsTest, AnOutfitIsWornTheSameWhateverOrderItIsWrittenIn) {
	for (const OutfitDef& outfit : human->figure->outfits) {
		std::vector<std::string> written;
		for (const OutfitWearDef& wear : outfit.wears) {
			written.push_back(wear.garment);
		}
		std::ranges::sort(written);
		const std::vector<std::string> worn = namesOf(human->wearing(outfit.name));
		ASSERT_EQ(worn.size(), written.size()) << outfit.name << "'s garments don't clash";
		do {
			ASSERT_EQ(namesOf(wearing(written)), worn) << outfit.name;
		} while (std::ranges::next_permutation(written).found);
		if (const auto shirt = std::ranges::find(worn, "Shirt"); shirt != worn.end()) {
			EXPECT_LT(shirt, std::ranges::find(worn, "Trousers")) << outfit.name << "'s shirt is tucked in";
		}
	}
	EXPECT_EQ(namesOf(human->wearing("Traveller")), (std::vector<std::string>{"Shirt", "Trousers", "Boots", "Backpack"}));

	// Where the belt is, the trousers are over the shirt.
	const std::vector<FigureWorn>  traveller = human->wearing("Traveller");
	const std::vector<DressedPart> bones = dressFigure(*human->figure, human->body, traveller, kFinest, *human->figure->clip("stand"));
	const std::vector<ClothLayer>& trunk = bones[SkeletonDef::kSpineBone].cloth;
	ASSERT_EQ(trunk.size(), 2U);
	EXPECT_EQ(trunk.back().worn->garment, human->garments.at("Trousers").get());
	EXPECT_GT(trunk.back().standOff.at(0.42F), trunk.front().standOff.at(0.42F));
}

// The coat's skirt holds both legs at every step of the walk on every build: at its middle ring (the knees) and at
// its hem, neither leg with what it wears is outside the ring's curve.
TEST_F(FigureGarmentsTest, AHangHoldsBothLegsThroughTheWalk) {
	const FigureDef&			  figure = *human->figure;
	const std::vector<FigureWorn> coat = wearing({"Shirt", "Trousers", "Boots", "LongCoat"});
	const float					  exponent = std::ranges::find(figure.body.parts, "torso", &BodyPartDef::bone)->exponent;
	for (const Build& build : kBuilds) {
		const FigureBody body = human->built(build.girth, build.muscle);
		for (int frame = 0; frame < 32; ++frame) {
			const Dressed dressed = dress(body, coat, "walk", static_cast<float>(frame) / 32.0F);
			ASSERT_EQ(dressed.garments.hangs.size(), 1U);
			const FigureHang& hang = dressed.garments.hangs.front();
			ASSERT_EQ(hang.keys.size(), 3U);
			EXPECT_TRUE(hang.coversSecond) << "its hem is past the knee";
			const LoftSpec spec = makeLoftSpec(hang.start, hang.end, dressed.pose.across, dressed.pose.front, false);
			const size_t   thigh = SkeletonDef::limbBone(hang.limb, 0);
			const size_t   shin = SkeletonDef::limbBone(hang.limb, 1);
			const float	   past = (hang.hem - 1.0F) * body.boneLengths[thigh] / body.boneLengths[shin];
			for (const size_t side : {kLeftSide, kRightSide}) {
				const glm::vec3 knee = dressed.pose.joints[limbJoint(hang.limb, side, 1)];
				const glm::vec3 ankle = dressed.pose.joints[limbJoint(hang.limb, side, 2)];
				const struct {
					glm::vec3		  point;
					float			  radius;
					const SectionKey& ring;
				} levels[] = {
					{knee, reachOf(sectionAt(body.sections[thigh], 1.0F)) + dressed.bones[human->figure->skeleton.limbPart(hang.limb, side, 0)].wornBetween(0.99F, 1.0F), hang.keys[1]},
					{glm::mix(knee, ankle, past), reachOf(sectionAt(body.sections[shin], past)) + dressed.bones[human->figure->skeleton.limbPart(hang.limb, side, 1)].wornBetween(past - 0.01F, past + 0.01F),
					 hang.keys[2]},
				};
				for (const auto& level : levels) {
					const glm::vec3 offset = level.point - spec.start;
					const glm::vec2 centre{glm::dot(offset, spec.across), glm::dot(offset, spec.front) - level.ring.forward};
					for (int step = 0; step < 16; ++step) {
						const float		angle = 2.0F * std::numbers::pi_v<float> * static_cast<float>(step) / 16.0F;
						const glm::vec2 point = centre + glm::vec2{std::cos(angle), std::sin(angle)} * level.radius;
						const float		inside =
							std::pow(std::abs(point.x) / level.ring.width, exponent) + std::pow(std::abs(point.y) / level.ring.depth, exponent);
						ASSERT_LE(inside, 1.002F) << build.name << ", frame " << frame << ", side " << side;
					}
				}
			}
			// It starts outside what the trunk wears at the hips.
			const float rootAt = figure.skeleton.spineBelow / (figure.skeleton.spineBelow + body.boneLengths[SkeletonDef::kSpineBone]);
			const LoftSection root = sectionAt(body.sections[SkeletonDef::kSpineBone], rootAt);
			EXPECT_GT(hang.keys[0].width, root.width + dressed.bones[SkeletonDef::kSpineBone].wornBetween(rootAt - 0.01F, rootAt + 0.01F));
		}
	}
}

// Over a lap a coat falls from the knees, and draws in on its way to the hem: as wide there as at the knees it is a
// board with square corners.
TEST_F(FigureGarmentsTest, ASeatedHemDrawsInFromTheKnees) {
	for (const Build& build : kBuilds) {
		const Dressed dressed = dress(human->built(build.girth, build.muscle), wearing({"Shirt", "Trousers", "Boots", "LongCoat"}), "sit", 0.0F);
		ASSERT_EQ(dressed.garments.hangs.size(), 1U) << build.name;
		const FigureHang& coat = dressed.garments.hangs.front();
		ASSERT_TRUE(coat.fallsTo.has_value()) << build.name;
		ASSERT_EQ(coat.keys.size(), 3U);
		EXPECT_LT(coat.keys[2].width, 0.85F * coat.keys[1].width) << build.name;
		EXPECT_GT(coat.keys[2].width, 0.6F * coat.keys[1].width) << build.name;
	}
}

// A pauldron is a ball on each shoulder, as wide at least as the arm is there with what it wears, on every build.
TEST_F(FigureGarmentsTest, ACapSitsOnEachSidesJointAndIsWiderThanTheArmUnderIt) {
	const FigureDef&			  figure = *human->figure;
	const std::vector<FigureWorn> guard = human->wearing("Guard");
	const size_t				  upperArm = *figure.skeleton.boneIndex("upperArm");
	for (const Build& build : kBuilds) {
		const FigureBody body = human->built(build.girth, build.muscle);
		const Dressed	 dressed = dress(body, guard, "stand", 0.0F);
		ASSERT_EQ(dressed.garments.caps.size(), 2U) << build.name;
		float		sides = 1.0F;
		for (const FigureCap& cap : dressed.garments.caps) {
			EXPECT_EQ(dressed.spans[cap.part].bone, upperArm);
			const float under = reachOf(sectionAt(body.sections[upperArm], 0.0F)) + dressed.bones[cap.part].wornBetween(0.0F, 0.01F);
			EXPECT_GT(std::min(cap.volume.radii.x, cap.volume.radii.y), under) << build.name;
			sides *= glm::dot(cap.volume.centre - dressed.pose.joints[kSpineTopJoint], dressed.pose.across);
		}
		EXPECT_LT(sides, 0.0F) << "one on the left and one on the right";
	}
	EXPECT_TRUE(dress(human->body, guard, "stand", 0.0F, 8.0F).garments.caps.empty()) << "its lod is 24";
}

// A pack sits against the back of whatever the trunk wears under it, on every build, and its straps are a shell over
// the same clothes. Lying down it is put by: neither the pack nor its straps are on a sleeper.
TEST_F(FigureGarmentsTest, APackSitsBehindWhatTheBackWearsAndIsPutByLyingDown) {
	const GarmentPackDef& def = human->garments.at("Backpack")->packs.front();
	for (const std::vector<std::string>& names :
		 {std::vector<std::string>{"Shirt", "Backpack"}, {"Shirt", "PaddedJacket", "Backpack"}, {"Shirt", "LongCoat", "Breastplate", "Backpack"}}) {
		const std::vector<FigureWorn> outfit = wearing(names);
		for (const Build& build : kBuilds) {
			const FigureBody   body = human->built(build.girth, build.muscle);
			const Dressed	   dressed = dress(body, outfit, "stand", 0.0F);
			const DressedPart& trunk = dressed.bones[SkeletonDef::kSpineBone];
			ASSERT_EQ(dressed.garments.packs.size(), 1U);
			const float under = trunk.wornBetween(def.from, def.to);
			for (const SectionKey& key : dressed.garments.packs.front().keys) {
				const LoftSection back = sectionAt(body.sections[SkeletonDef::kSpineBone], key.at);
				const float		  backSurface = back.forward - back.depth - under;
				EXPECT_LT(key.forward, backSurface) << "its middle is behind the back";
				EXPECT_NEAR(key.forward + key.depth, backSurface + 0.012F, 1.0e-4F) << "its near face is sunk a little into the clothes: " << build.name;
			}
			ASSERT_EQ(trunk.shells.size(), 1U);
			EXPECT_GE(trunk.shells.front().standOff.start, under + 0.004F - 1.0e-5F);

			const Dressed lying = dress(body, outfit, "sleep", 0.0F);
			EXPECT_TRUE(lying.garments.packs.empty());
			EXPECT_TRUE(lying.bones[SkeletonDef::kSpineBone].shells.empty());
		}
	}
	const std::vector<FigureWorn> traveller = human->wearing("Traveller");
	EXPECT_TRUE(hasColor(mesh(human->body, traveller, "stand", 0.0F, 180.0F, kFinest), human->colorOf("Backpack", "main")));
	EXPECT_FALSE(hasColor(mesh(human->body, traveller, "sleep", 0.0F, 0.0F, kFinest), human->colorOf("Backpack", "main")));
	EXPECT_FALSE(hasColor(mesh(human->body, traveller, "sleep", 0.0F, 0.0F, kFinest), human->colorOf("Backpack", "strap"))) << "its straps";
	// The straps are on his front and the pack's trim on its back; the trim's lod is 48.
	EXPECT_TRUE(hasColor(mesh(human->body, traveller, "stand", 0.0F, 0.0F, kFinest), human->colorOf("Backpack", "strap")));
	EXPECT_TRUE(hasColor(mesh(human->body, traveller, "stand", 0.0F, 180.0F, 48.0F), human->colorOf("Backpack", "trim")));
	EXPECT_FALSE(hasColor(mesh(human->body, traveller, "stand", 0.0F, 180.0F, 24.0F), human->colorOf("Backpack", "trim")));
}

// Asleep, a guard has his armor off, helmet, plates, and pauldrons, and is in the clothes he had under it: the very
// mesh of someone who wears those alone. Seated he keeps it on.
TEST_F(FigureGarmentsTest, ArmorIsOffASleeperAndHisClothesStayOn) {
	const std::vector<FigureWorn> guard = human->wearing("Guard");
	std::vector<FigureWorn>		  clothes = guard;
	std::erase_if(clothes, [](const FigureWorn& worn) { return worn.garment->armour; });
	ASSERT_EQ(clothes.size() + 2, guard.size()) << "the Helmet and the Breastplate are armour";
	const FigureMesh asleep = mesh(human->body, guard, "sleep", 0.0F, 0.0F, kFinest);
	const FigureMesh unarmored = mesh(human->body, clothes, "sleep", 0.0F, 0.0F, kFinest);
	EXPECT_TRUE(std::ranges::equal(asleep.mesh.vertices, unarmored.mesh.vertices, [](const auto& left, const auto& right) { return left.x == right.x && left.y == right.y; }));
	EXPECT_TRUE(std::ranges::equal(asleep.mesh.colors, unarmored.mesh.colors, [](const auto& left, const auto& right) {
		return left.r == right.r && left.g == right.g && left.b == right.b;
	}));
	EXPECT_TRUE(hasColor(mesh(human->body, guard, "sit", 0.0F, 0.0F, kFinest), human->colorOf("Helmet", "main")));
	EXPECT_FALSE(dress(human->body, guard, "sit", 0.0F).garments.caps.empty());
}

// A coat's sleeves hide the pauldrons of the breastplate under it; they aren't grown to stand out through it.
// What doesn't reach the shoulder hides nothing.
TEST_F(FigureGarmentsTest, APauldronIsNotDrawnUnderASleeve) {
	HumanFigure				 drawn = *human;
	test_support::TempFolder folder{"figure-garments-pauldrons"};
	addTestGarments(drawn, folder.path());
	const auto caps = [&](std::initializer_list<const char*> names) {
		std::vector<FigureWorn> worn;
		for (const char* name : names) {
			putOn(worn, drawn.worn(name));
		}
		return dress(human->body, worn, "stand", 0.0F).garments.caps.size();
	};
	EXPECT_EQ(caps({"Shirt", "Trousers", "Boots", "Breastplate", "Helmet", "Backpack"}), 2U);
	EXPECT_EQ(caps({"Shirt", "Breastplate", "LongCoat"}), 0U);
	EXPECT_EQ(caps({"Shirt", "Breastplate", "PaddedJacket"}), 0U);
	EXPECT_EQ(caps({"Shirt", "Breastplate", "OpenCoat"}), 0U);

	// A sleeve that starts below the shoulder, and cloth on the front of the arm alone.
	const auto capsUnder = [&](const FigureWorn& outer) {
		std::vector<FigureWorn> worn = {drawn.worn("Breastplate")};
		putOn(worn, outer);
		return dress(human->body, worn, "stand", 0.0F).garments.caps.size();
	};
	GarmentDef armlets = garmentIn({ClothingSlot::Outerwear});
	armlets.plates = {{.bone = "upperArm", .from = 0.5F, .to = 1.0F, .standOffStart = 0.03F, .standOffEnd = 0.03F}};
	EXPECT_EQ(capsUnder(wornGarment(armlets, {})), 2U);
	const TestGarment apron{
		.name = "SleevedApron",
		.main = "#445566",
		.garment = R"(<garment fits="Human" wornIn="Outerwear" materialGroup="cloth"><color name="main"/><slot name="left-arm" loose="0.03" sides="front"/><slot name="right-arm" mirror="left-arm"/></garment>)",
		.drawings = {{"left-arm-front.svg", kArmSize, R"(<path data-color="main" d="M0,0 H100 V238 H0 Z"/>)"}},
	};
	const std::shared_ptr<const GarmentDef> loaded = loadTestGarment(folder.path(), apron, drawn.report);
	ASSERT_NE(loaded, nullptr);
	const std::shared_ptr<const GarmentDef> oneSided = cutForHim(drawn, *loaded);
	EXPECT_EQ(capsUnder(wornGarment(*oneSided, {})), 2U);
}

// A belt's marks are a shell: a coat over the whole of it hides it, and what is under it or over some of it doesn't.
TEST_F(FigureGarmentsTest, AShellIsNotDrawnThroughAGarmentOverIt) {
	GarmentDef belt = garmentIn({ClothingSlot::Belt});
	belt.shells = {{.bone = "torso", .from = 0.4F, .to = 0.47F, .standOff = 0.004F}};
	GarmentDef cropped = garmentIn({ClothingSlot::Outerwear});
	cropped.plates = {{.bone = "torso", .from = 0.43F, .to = 1.0F, .standOffStart = 0.03F, .standOffEnd = 0.03F}};
	const auto shellsWith = [&](const FigureWorn& other) {
		std::vector<FigureWorn> worn = {wornGarment(belt, {})};
		putOn(worn, other);
		return dress(human->body, worn, "stand", 0.0F).bones[SkeletonDef::kSpineBone].shells.size();
	};
	EXPECT_EQ(shellsWith(human->worn("LongCoat")), 0U);
	EXPECT_EQ(shellsWith(human->worn("PaddedJacket")), 0U);
	EXPECT_EQ(shellsWith(human->worn("Trousers")), 1U);
	EXPECT_EQ(shellsWith(human->worn("Breastplate")), 1U);
	EXPECT_EQ(shellsWith(wornGarment(cropped, {})), 1U);
}

// Whatever is put on and in whatever order, a layer of a garment stands outside every layer of the garments under it
// along the stretch they share. A stand-off is added to the body's own section, so this holds on every build.
TEST_F(FigureGarmentsTest, WhateverIsWornNoGarmentsLayerIsInsideOneUnderIt) {
	std::vector<std::string> names = {"Underclothes", "Shirt", "Trousers", "Shoes", "Boots", "LongCoat", "PaddedJacket", "Breastplate", "Helmet", "Backpack"};
	std::mt19937			 shuffles(20261221);
	for (int order = 0; order < 200; ++order) {
		std::shuffle(names.begin(), names.end(), shuffles);
		// The first few of them, so that it is not always the fullest outfits.
		const std::vector<std::string> some(names.begin(), names.begin() + 2 + order % 9);
		const std::vector<FigureWorn>  outfit = wearing(some);
		const std::vector<DressedPart> bones = dressFigure(*human->figure, human->body, outfit, kFinest, *human->figure->clip("stand"));
		for (size_t bone = 0; bone < bones.size(); ++bone) {
			struct Layer {
				const FigureWorn* worn = nullptr;
				StandOff		  standOff;
			};
			std::vector<Layer> layers;
			for (const PartLayer& plate : bones[bone].layers | std::views::drop(1)) {
				layers.push_back({plate.worn, plate.standOff});
			}
			for (const ClothLayer& cloth : bones[bone].cloth) {
				layers.push_back({cloth.worn, cloth.standOff});
			}
			for (size_t outer = 0; outer < layers.size(); ++outer) {
				for (size_t inner = 0; inner < layers.size(); ++inner) {
					// FigureWorn's place in the outfit is its order, innermost first.
					if (layers[inner].worn >= layers[outer].worn) {
						continue;
					}
					const float from = std::max(layers[inner].standOff.from, layers[outer].standOff.from);
					const float to = std::min(layers[inner].standOff.to, layers[outer].standOff.to);
					for (int step = 0; step <= 8 && from < to; ++step) {
						const float at = std::lerp(from, to, static_cast<float>(step) / 8.0F);
						ASSERT_GT(layers[outer].standOff.at(at), layers[inner].standOff.at(at))
							<< "order " << order << ", bone " << bone << " at " << at;
					}
				}
			}
		}
		// What the outfit adds fits over all of it on the widest and the narrowest build, with no part's order in a loop.
		for (const Build& build : {kBuilds[0], kBuilds[3]}) {
			const FigureMesh built = mesh(human->built(build.girth, build.muscle), outfit, "walk", 0.25F, 65.0F, 4.0F);
			ASSERT_TRUE(built.error.empty()) << built.error;
			ASSERT_EQ(built.orderLoops, 0) << "order " << order << ", " << build.name;
		}
	}
}

// A mark is drawn on the side of its part that faces the viewer: a pack's straps from the front and not from behind.
TEST_F(FigureGarmentsTest, AMarkIsDrawnOnlyWhereItsSideFacesTheViewer) {
	const std::vector<FigureWorn> pack = wearing({"Shirt", "Backpack"});
	const cedar::Color			  strap = human->colorOf("Backpack", "strap");
	EXPECT_TRUE(hasColor(mesh(human->body, pack, "stand", 0.0F, 0.0F, kFinest), strap));
	EXPECT_FALSE(hasColor(mesh(human->body, pack, "stand", 0.0F, 180.0F, kFinest), strap));
	EXPECT_FALSE(hasColor(mesh(human->body, pack, "stand", 0.0F, 0.0F, 8.0F), strap)) << "their lod is 24";
}

TEST_F(FigureGarmentsTest, FromTheFrontAGreavesTopIsOverTheTrousersUnderIt) {
	const std::vector<FigureWorn> outfit = wearing({"Trousers", "Breastplate"});
	const FigureDef&			  figure = *human->figure;
	const ClipDef&				  stand = *figure.clip("stand");
	const ViewProjection		  view = viewProjection(Viewpoint::Front, human->view);
	const cedar::Color			  plate = outfit.back().colors.front();
	const size_t				  shin = *figure.skeleton.boneIndex("shin");
	for (const float degrees : {0.0F, 45.0F, 180.0F}) {
		const float		 turn = degrees * std::numbers::pi_v<float> / 180.0F;
		const FigureMesh built = buildFigureMesh({
			.figure = figure,
			.body = human->body,
			.outfit = outfit,
			.clip = stand,
			.turnRadians = turn,
			.level = detailLevelFor(figure.detailLevels, kFinest),
			.viewpoint = Viewpoint::Front,
			.view = human->view,
		});
		const FigurePose pose =
			poseFigure(figure, human->body, stand, evaluateClip(figure, stand, 0.0F, human->body.girth), {}, turn, view.steepCheats);
		for (const FigurePartSpan& span : figurePartSpans(figure.skeleton, pose)) {
			if (span.bone != shin) {
				continue;
			}
			const glm::vec2 point = projectToView(glm::mix(span.start, span.end, 0.16F), view); // the greave starts at 0.1
			cedar::Color	painted{};
			for (size_t index = 0; index < built.mesh.indices.size(); index += 3) {
				const auto side = [&](size_t from, size_t to) {
					const cedar::Vec2 a = built.mesh.vertices[built.mesh.indices[index + from]];
					const cedar::Vec2 b = built.mesh.vertices[built.mesh.indices[index + to]];
					return (b.x - a.x) * (point.y - a.y) - (b.y - a.y) * (point.x - a.x);
				};
				const std::array<float, 3> sides = {side(0, 1), side(1, 2), side(2, 0)};
				if (std::ranges::min(sides) > 0.0F || std::ranges::max(sides) < 0.0F) {
					painted = built.mesh.colors[built.mesh.indices[index]];
				}
			}
			EXPECT_NEAR(painted.r / plate.r, painted.b / plate.b, 0.01F) << "the plate or its shade, at turn " << degrees;
			EXPECT_GE(painted.r / plate.r, figure.shade - 0.01F) << "at turn " << degrees;
		}
	}
}

// At the default zoom, from the game's camera, a pauldron, a bracer, and a greave have their outline between them and the
// cloth they are worn on, which is painted a second time at the joints, where it runs on from one part to the next.
TEST_F(FigureGarmentsTest, APlateKeepsItsOutlineOverTheClothItIsWornOn) {
	std::vector<FigureWorn> guard = human->wearing("Guard");
	const auto				plated = std::ranges::find(guard, human->garments.at("Breastplate").get(), &FigureWorn::garment);
	ASSERT_NE(plated, guard.end());
	// The plates in a colour of their own, to tell them from the chest.
	GarmentDef	 breastplate = *plated->garment;
	const size_t plateColor = breastplate.colors.size();
	breastplate.colors.push_back({.name = "plates"});
	for (GarmentPlateDef& plate : breastplate.plates) {
		plate.color = plateColor;
	}
	for (GarmentCapDef& cap : breastplate.caps) {
		cap.color = plateColor;
	}
	plated->garment = &breastplate;
	plated->colors.push_back({0.2F, 0.9F, 0.3F, 1.0F});
	enum class Seen : uint8_t { Neither, Plate, Cloth };
	const auto seenAs = [&](cedar::Color painted) {
		const auto isTone = [&](cedar::Color color) {
			return std::ranges::any_of(std::array{color, shaded(color, human->figure->shade)}, [&](cedar::Color tone) {
				return std::abs(painted.r - tone.r) + std::abs(painted.g - tone.g) + std::abs(painted.b - tone.b) < 1.0e-3F;
			});
		};
		if (isTone(plated->colors[plateColor])) {
			return Seen::Plate;
		}
		return std::ranges::any_of(guard.begin(), plated, [&](const FigureWorn& worn) { return std::ranges::any_of(worn.colors, isTone); }) ? Seen::Cloth : Seen::Neither;
	};
	constexpr float kCell = 0.01F;
	constexpr int	kAcross = 300; // a square on the screen round his feet
	for (const auto& [clip, phase] : {std::pair{"stand", 0.0F}, std::pair{"walk", 0.0F}, std::pair{"walk", 0.25F}}) {
		for (int turn = 0; turn < 8; ++turn) {
			const FigureMesh  built = mesh(human->body, guard, clip, phase, static_cast<float>(turn) * 45.0F, 24.0F);
			std::vector<Seen> seen(static_cast<size_t>(kAcross) * kAcross, Seen::Neither);
			for (size_t corner = 0; corner < built.mesh.indices.size(); corner += 3) {
				std::array<glm::vec2, 3> points;
				for (size_t which = 0; which < 3; ++which) {
					const cedar::Vec2 vertex = built.mesh.vertices[built.mesh.indices[corner + which]];
					points[which] = glm::vec2{vertex.x, vertex.y} / kCell + static_cast<float>(kAcross) / 2.0F;
				}
				const Seen	painted = seenAs(built.mesh.colors[built.mesh.indices[corner]]);
				const float way = turnOf(points);
				const Box	box = boxOf(points);
				for (int row = std::max(0, static_cast<int>(box.low.y)); row <= std::min(kAcross - 1, static_cast<int>(box.high.y)); ++row) {
					for (int column = std::max(0, static_cast<int>(box.low.x)); column <= std::min(kAcross - 1, static_cast<int>(box.high.x)); ++column) {
						if (insideConvex(points, way, glm::vec2{column, row} + 0.5F)) {
							seen[static_cast<size_t>(row * kAcross + column)] = painted;
						}
					}
				}
			}
			EXPECT_GT(std::ranges::count(seen, Seen::Plate), 100) << clip << " " << phase << " at " << turn * 45;
			int touching = 0;
			for (size_t cell = kAcross; cell < seen.size(); ++cell) {
				for (const size_t beside : {cell - 1, cell - kAcross}) {
					touching += (seen[cell] == Seen::Plate && seen[beside] == Seen::Cloth) || (seen[cell] == Seen::Cloth && seen[beside] == Seen::Plate) ? 1 : 0;
				}
			}
			EXPECT_EQ(touching, 0) << clip << " " << phase << " at " << turn * 45;
		}
	}
}

// At the default zoom pale cloth has a faint line where it ends on skin, and none where it ends on more cloth or the level
// draws no lines.
TEST_F(FigureGarmentsTest, ClothHasAFaintEdgeWhereItEndsOnSkin) {
	const auto faint = [&](const std::vector<std::string>& names, float density) {
		const FigureMesh   built = mesh(human->body, wearing(names), "stand", 0.0F, 0.0F, density);
		const cedar::Color line = human->view.outlineColor;
		return std::ranges::count_if(built.mesh.colors, [&](const cedar::Color& vertex) { return vertex.r == line.r && vertex.g == line.g && vertex.b == line.b && vertex.a < 1.0F; });
	};
	EXPECT_EQ(faint({}, 24.0F), 0);
	EXPECT_GT(faint({"Underclothes"}, 24.0F), 0);
	EXPECT_GT(faint({"Shirt"}, 24.0F), 0) << "its cuffs and its neck";
	EXPECT_LT(faint({"Shirt", "Trousers"}, 24.0F), faint({"Shirt"}, 24.0F) + faint({"Trousers"}, 24.0F)) << "its tail is under the trousers' waist";
	EXPECT_EQ(faint({"Underclothes"}, 8.0F), 0);
	EXPECT_EQ(faint({"Underclothes"}, 48.0F), 0) << "there every edge has a line in the full colour";
}

// Every shipped outfit on every build is one mesh inside 16-bit indices at every level, in a clean order at every
// turn of the walk. The counts are printed: the design doc quotes them (section 5.13).
//
// Seated he is met at one phase, since the clip holds still, on a low seat, the Chair's, and a high one. With no seat
// under him (a top under 0.1 m) his hips are at his feet and some builds have a loop: the Coat on both heavy ones facing
// front, other outfits near 45 and 315 degrees. Nothing shipped draws that: a <usePose> that seats him must name its seat
// (AssetRegistry::checkSeats, which reads nothing else), and no shipped action has motion="sit". A mood's posture is laid
// over a sitter too, so each is met on the Chair.
TEST_F(FigureGarmentsTest, EveryOutfitIsOneMeshAtEveryLevelOnEveryBuild) {
	struct Seated {
		float			  top;
		const PostureDef* posture;
	};
	constexpr std::array<const char*, 4> kClips = {"stand", "walk", "workAtSurface", "sleep"};
	constexpr std::array<float, 4>		 kTurns = {0.0F, 65.0F, 180.0F, 290.0F};
	std::vector<Seated> seats = {{0.2F, nullptr}, {0.34F, nullptr}, {0.5F, nullptr}};
	ASSERT_FALSE(human->figure->postures.empty());
	for (const PostureDef& posture : human->figure->postures) {
		seats.push_back({0.34F, &posture});
	}
	for (const char* name : kOutfits) {
		const std::vector<FigureWorn> outfit = human->wearing(name);
		std::string					  counts;
		for (const float density : human->figure->detailLevels) {
			size_t		  most = 0;
			const uint8_t level = detailLevelFor(human->figure->detailLevels, density);
			for (size_t build = 0; build < kBuilds.size(); ++build) {
				const FigureBody body = human->built(kBuilds[build].girth, kBuilds[build].muscle);
				for (size_t clip = 0; clip < kClips.size(); ++clip) {
					for (size_t turn = 0; turn < kTurns.size(); ++turn) {
						EXPECT_EQ(figureOrderLoops(argsOf(body, outfit, kClips[clip], 0.25F, kTurns[turn], density)), 0)
							<< name << ", " << kBuilds[build].name << ", " << kClips[clip] << " at " << kTurns[turn];
					}
					// To draw it takes most of the time, so each build is drawn in each clip at one turn, and each clip at all four.
					const float		 turn = kTurns[(build + clip) % kTurns.size()];
					const FigureMesh built = mesh(body, outfit, kClips[clip], 0.25F, turn, density);
					ASSERT_TRUE(built.error.empty()) << name << ": " << built.error;
					EXPECT_EQ(built.level, level) << name << ", " << kBuilds[build].name << ", " << kClips[clip] << " at " << turn;
					EXPECT_EQ(built.orderLoops, 0) << name << ", " << kBuilds[build].name << ", " << kClips[clip] << " at " << turn;
					most = std::max(most, built.mesh.vertices.size());
				}
			}
			EXPECT_LT(most, 65535U) << name << " at " << density;
			counts += " " + std::to_string(most);
		}
		std::cout << "[ vertices ] " << name << ":" << counts << "\n";
		const FigureBody heavy = human->built(1.0F, 1.0F);
		for (int turn = 0; turn < 12; ++turn) {
			for (int frame = 0; frame < 8; ++frame) {
				ASSERT_EQ(figureOrderLoops(argsOf(heavy, outfit, "walk", static_cast<float>(frame) / 8.0F, static_cast<float>(turn) * 30.0F + 15.0F, 4.0F)), 0)
					<< name << " at " << turn * 30 + 15 << ", frame " << frame;
			}
		}
		for (const Build& build : kBuilds) {
			const FigureBody body = human->built(build.girth, build.muscle);
			for (const auto& [seatTop, posture] : seats) {
				for (int turn = 0; turn < 24; ++turn) {
					EXPECT_EQ(
						figureOrderLoops({
							.figure = *human->figure,
							.body = body,
							.outfit = outfit,
							.clip = *human->figure->clip("sit"),
							.turnRadians = static_cast<float>(turn) * 15.0F * std::numbers::pi_v<float> / 180.0F,
							.pins = {.restTop = seatTop},
							.posture = posture,
							.level = detailLevelFor(human->figure->detailLevels, 24.0F),
							.view = human->view,
						}),
						0
					) << name << ", " << build.name << ", seated at " << seatTop << ", " << (posture != nullptr ? posture->name : "no posture") << ", turned " << turn * 15;
				}
			}
		}
	}
}
