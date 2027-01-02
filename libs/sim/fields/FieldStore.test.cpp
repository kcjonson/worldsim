#include "FieldStore.h"

#include <construction/ConstructionPoints.test.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <string>

namespace fields {
	namespace {

		using construction::test::landingFrame;
		using geometry::Ring;

		const std::filesystem::path kShipped = test_support::repoRoot() / "assets" / "config" / "fields" / "fields.xml";

		Ring rectangle(std::int64_t width, std::int64_t depth) {
			return {{0, 0}, {width, 0}, {width, depth}, {0, depth}};
		}

		// A ring of so many corners, `radius` from its middle.
		Ring circle(int corners, double radius) {
			Ring ring;
			for (int corner = 0; corner < corners; ++corner) {
				const double turn = 2.0 * std::numbers::pi * corner / corners;
				ring.push_back({std::llround(radius * std::cos(turn)), std::llround(radius * std::sin(turn))});
			}
			return ring;
		}

		class FieldStoreTest : public ::testing::Test {
		  protected:
			void SetUp() override { ASSERT_TRUE(loaded.errors.empty()) << loaded.errors.front(); }

			FieldId addSquare() { return store.add(landingFrame(), rectangle(10'000, 10'000), 0).id; }

			const FieldConfigLoad loaded = loadFieldConfig(kShipped);
			FieldStore			  store{loaded.config};
		};

		TEST_F(FieldStoreTest, AnOutlineIsRefusedForWhatIsWrongWithIt) {
			const auto refusal = [this](const Ring& ring) {
				return store.add(landingFrame(), ring, 0).refusal;
			};
			EXPECT_EQ(refusal({{0, 0}, {9000, 0}}), "need at least 3 points");
			EXPECT_EQ(refusal(circle(1001, 200'000.0)), "too many points");
			EXPECT_EQ(refusal(rectangle(3'000'000, 10'000)), "area too large");
			EXPECT_EQ(refusal({{0, 0}, {9000, 9000}, {9000, 0}, {0, 9000}}), "shape crosses itself");
			EXPECT_EQ(refusal({{0, 0}, {10'000, 0}, {10'000, 8000}, {5000, 4}, {0, 8000}}), "shape crosses itself") << "all but touching";
			EXPECT_EQ(refusal(rectangle(1500, 1500)), "area too small");
			EXPECT_TRUE(store.all().empty());
			EXPECT_EQ(store.version(), 0U) << "a refusal changes nothing";
			EXPECT_EQ(refusal(circle(1000, 200'000.0)), "");
			EXPECT_EQ(refusal({{0, 0}, {9000, 0}, {9000, 400}, {9000, 9000}, {0, 9000}}), "")
				<< "how near points are placed is the tool's to ask";
		}

		TEST_F(FieldStoreTest, ARingIsKeptAsGivenButForItsWinding) {
			const Ring	 clockwise{{0, 0}, {0, 10'000}, {10'000, 10'000}, {10'000, 0}};
			const Field& field = *store.get(store.add(landingFrame(), clockwise, 0).id);
			EXPECT_EQ(field.ring, rectangle(10'000, 10'000));
			EXPECT_EQ(field.frame, landingFrame());
			EXPECT_EQ(field.outline, landingFrame().ring(field.ring));
		}

		TEST_F(FieldStoreTest, NumbersAndTheNamesMadeOfThemAreGivenOutOnce) {
			const FieldId first = addSquare();
			const FieldId second = addSquare();
			EXPECT_EQ(store.get(first)->name, "Field 1");
			EXPECT_EQ(store.get(second)->name, "Field 2");
			EXPECT_EQ(store.remove(second), "");
			EXPECT_EQ(store.get(second), nullptr);
			EXPECT_NE(store.remove(second), "");
			EXPECT_EQ(store.get(addSquare())->name, "Field 3");
		}

		TEST_F(FieldStoreTest, RowsCropsAndNamesHaveTheirRulesAndOnlyAChangeMovesTheVersion) {
			EXPECT_NE(store.add(landingFrame(), rectangle(10'000, 10'000), kHalfTurnMillidegrees).refusal, "");
			const FieldId		field = addSquare();
			const std::uint64_t made = store.version();
			const std::uint64_t outlines = store.outlinesVersion();
			EXPECT_NE(store.setRows(field, -1), "");
			EXPECT_NE(store.setRows(field, kHalfTurnMillidegrees), "");
			EXPECT_NE(store.rename(field, "  "), "");
			EXPECT_EQ(store.setRows(field, 0), "");
			EXPECT_EQ(store.rename(field, "Field 1"), "");
			EXPECT_EQ(store.version(), made);

			EXPECT_EQ(store.setRows(field, 179'999), "");
			EXPECT_EQ(store.version(), made + 1);
			EXPECT_EQ(store.rename(field, "By the creek"), "");
			EXPECT_EQ(store.version(), made + 2);
			EXPECT_EQ(store.get(field)->crop, 0U);
			EXPECT_EQ(store.setCrop(field, 0), "");
			EXPECT_EQ(store.version(), made + 2);
			EXPECT_EQ(store.setCrop(field, 7), "");
			EXPECT_EQ(store.version(), made + 3);
			EXPECT_EQ(store.get(field)->crop, 7U);
			EXPECT_NE(store.setCrop(field + 1, 7), "");
			EXPECT_EQ(store.get(field)->rowMillidegrees, 179'999);
			EXPECT_EQ(store.get(field)->name, "By the creek");
			EXPECT_EQ(store.outlinesVersion(), outlines) << "every spot goods go down at would be looked for again";
			EXPECT_EQ(store.remove(field), "");
			EXPECT_NE(store.outlinesVersion(), outlines);
		}

		// The rest of a file whose strips a test is about.
		constexpr const char* kGrowth = "<growthSpeed>3</growthSpeed><ripeHoldFloorDays>2</ripeHoldFloorDays></Fields>";

		TEST(FieldConfigTest, AStripIsReadInMillimetersEachWayAndGrowthAsItIs) {
			const test_support::TempFolder folder("field-config");
			const std::filesystem::path	   file = folder.path() / "fields.xml";
			std::ofstream(file) << "<Fields><mostPoints>9</mostPoints><leastPointDistanceMeters>1</leastPointDistanceMeters>"
								   "<leastAreaSquareMeters>4</leastAreaSquareMeters>"
								   "<stripWidthMeters>1.5</stripWidthMeters><stripLengthMeters>7</stripLengthMeters>"
								<< kGrowth;
			const FieldConfigLoad loaded = loadFieldConfig(file);
			ASSERT_TRUE(loaded.errors.empty()) << loaded.errors.front();
			EXPECT_EQ(loaded.config.strips.widthMm, 1500);
			EXPECT_EQ(loaded.config.strips.lengthMm, 7000);
			EXPECT_EQ(loaded.config.growth.speed, 3.0);
			EXPECT_EQ(loaded.config.growth.ripeHoldFloorDays, 2.0);
		}

		// Without it the half metres past the sixty-fourth of a strip are never closed.
		TEST(FieldConfigTest, AStripIsNoLongerThanItsHalfMetresCanBeTold) {
			const test_support::TempFolder folder("field-config");
			const std::filesystem::path	   file = folder.path() / "fields.xml";
			const auto					   errorsAt = [&file](const char* length) {
				std::ofstream(file) << "<Fields><mostPoints>9</mostPoints><leastPointDistanceMeters>1</leastPointDistanceMeters>"
									   "<leastAreaSquareMeters>4</leastAreaSquareMeters>"
									   "<stripWidthMeters>1</stripWidthMeters><stripLengthMeters>"
									<< length << "</stripLengthMeters>" << kGrowth;
				return loadFieldConfig(file).errors.size();
			};
			EXPECT_EQ(errorsAt("32"), 0U);
			EXPECT_EQ(errorsAt("32.1"), 1U);
		}

		TEST(FieldConfigTest, ANumberMissingOrUnknownIsAnError) {
			const test_support::TempFolder folder("field-config");
			const std::filesystem::path	   file = folder.path() / "fields.xml";
			std::ofstream(
				file
			) << "<Fields><mostPoints>1000</mostPoints><leastAreaSquareMeters>0</leastAreaSquareMeters><stripWidthMeters>0.05</stripWidthMeters>"
				 "<rows>1</rows></Fields>";
			EXPECT_EQ(loadFieldConfig(file).errors.size(), 7U)
				<< "no point distance, no strip length, no growth speed, no ripe hold, no area, a strip of 5 cm, and an element nothing reads";
		}

	} // namespace
} // namespace fields
