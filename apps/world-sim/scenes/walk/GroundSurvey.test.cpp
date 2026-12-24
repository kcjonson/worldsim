#include "GroundSurvey.h"

#include <gtest/gtest.h>

#include <cmath>

using namespace world_sim::walk;

namespace {

	constexpr glm::dvec2 kSize{200.0, 120.0};

	// Two grounds either side of a line, and a river across them.
	GroundSurvey country(double lineX, double riverY, double riverMeters) {
		return {kSize, [=](const glm::dvec2& at) -> std::uint8_t {
					return std::abs(at.y - riverY) < 0.5 * riverMeters ? GroundSurvey::kWater : (at.x < lineX ? 1 : 2);
				}};
	}

} // namespace

TEST(GroundSurvey, sharesAreOfTheView) {
	const GroundSurvey survey = country(10.0, 20.0, 12.0);
	const glm::dvec2   view{20.0, 10.0};

	const GroundShares dry = survey.in({-50.0, -30.0}, view);
	EXPECT_EQ(dry.edge, 0.0);
	EXPECT_EQ(dry.water, 0.0);
	EXPECT_EQ(dry.shore, 0.0);

	// A metre on either side of the line, of 20.
	const GroundShares edge = survey.in({10.0, -30.0}, view);
	EXPECT_NEAR(edge.edge, 0.1, 1e-9);
	EXPECT_EQ(edge.shore, 0.0);

	// The bank is through the middle, with two metres on either side of it.
	const GroundShares bank = survey.in({-50.0, 14.0}, view);
	EXPECT_NEAR(bank.water, 0.5, 1e-9);
	EXPECT_NEAR(bank.shore, 0.4, 1e-9);
	EXPECT_EQ(bank.edge, 0.0);

	// No edge is under water.
	EXPECT_EQ(survey.in({10.0, 20.0}, view).edge, 0.0);
	EXPECT_EQ(survey.in({10.0, 20.0}, view).water, 1.0);
}

TEST(GroundSurvey, viewsOfTwoCountriesAreFoundAlike) {
	const GroundSurvey one = country(-40.0, -25.0, 12.0);
	const GroundSurvey other = country(31.3, 25.4, 12.0);
	const glm::dvec2   view{20.0, 10.0};
	const auto		   pairs = alikeViews(one, other, view, &GroundShares::water, 3);
	ASSERT_EQ(pairs.size(), 3U);
	for (const AlikeViews& pair : pairs) {
		EXPECT_LT(pair.one.furthestFrom(pair.other), 0.02);
		EXPECT_GT(pair.other.water, 0.1);
		EXPECT_EQ(one.in(pair.oneAt, view).furthestFrom(pair.one), 0.0);
		EXPECT_EQ(other.in(pair.otherAt, view).furthestFrom(pair.other), 0.0);
	}
	EXPECT_NE(pairs[0].oneAt, pairs[1].oneAt);
}
