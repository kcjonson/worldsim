#include "scenes/game/dev/DrawingStateJson.h"
#include "scenes/game/dev/JsonZero.test.h"

#include "scenes/game/dev/DevCoordinate.h"
#include "scenes/game/world/construction/DrawingStatusHint.h"

#include <ecs/LandingPoints.test.h>
#include <world/coordinates/Frame.h>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <string>
#include <vector>

namespace {

	using world_sim::DrawingSnapshot;
	using world_sim::DrawingStateContext;
	using world_sim::StatusHintTone;

	bool contains(const std::string& json, const std::string& piece) {
		return world_sim::testing::withoutSignOfZero(json).find(piece) != std::string::npos;
	}

	// A snapshot in the frame at the landing.
	DrawingSnapshot atLanding() {
		DrawingSnapshot shot;
		shot.frame = world::Frame::at(ecs::test::kLanding);
		return shot;
	}

	// The view's answer, which must always be JSON a script can parse.
	std::string render(const DrawingSnapshot& shot, const DrawingStateContext& context = {}) {
		const world_sim::DevLanding landing{ecs::test::kLanding};
		const std::string			json = world_sim::drawingStateJson(shot, context);
		EXPECT_TRUE(nlohmann::json::accept(json)) << json;
		return json;
	}

} // namespace

TEST(DrawingStateJson, NoToolIsNoneWithNothingProposed) {
	DrawingSnapshot shot;
	shot.verdict = {.valid = true, .proposed = false};
	const std::string json = render(shot);
	EXPECT_TRUE(contains(json, "\"tool\":\"none\"")) << json;
	EXPECT_TRUE(contains(json, "\"points\":[]")) << json;
	EXPECT_TRUE(contains(json, "\"pointer\":null")) << json;
	EXPECT_TRUE(contains(json, "\"snap\":null")) << json;
	EXPECT_TRUE(contains(json, "\"verdict\":{\"valid\":true,\"proposed\":false,\"reason\":\"\"}")) << json;
}

TEST(DrawingStateJson, AFreeformShapeMidDrawNamesItsSnapGuidesAndRefusal) {
	DrawingSnapshot shot = atLanding();
	shot.tool = world_sim::ToolKind::Freeform;
	shot.followingPointer = true;
	shot.pointer = cedar::Vec2{4.2F, -2.6F};
	shot.points = {{0.0F, 0.0F}, {4.0F, 0.0F}};
	shot.snap = DrawingSnapshot::Snap{
		.point = {4.0F, -2.5F},
		.kind = construction::SnapKind::GuideLine,
		.guides = {construction::SnapGuide{
			.from = {4.0F, 0.0F},
			.source = construction::GuideSource::NearbyStructure,
			.relation = construction::GuideRelation::Perpendicular,
			.distanceFromNodeMeters = 2.5F,
		}},
		.lengthSnap = construction::LengthSnapKind::CommonLength,
		.lengthMeters = 2.5F,
		.segmentLengthMeters = 2.5F,
		.matchedEdgeCount = 2,
		.commonLengths = {2.5F, 4.0F},
	};
	shot.verdict = {.valid = false, .proposed = true, .reason = "the \"area\" is unexplored"};
	shot.status.active = true;
	shot.status.pointCount = 2;
	shot.status.material = "Wood";
	const std::string json = render(shot);
	EXPECT_TRUE(contains(json, "\"tool\":\"freeform\"")) << json;
	EXPECT_TRUE(world_sim::testing::containsNear(json, "\"pointer\":{\"x\":4.200,\"y\":-2.600},\"points\":[{\"x\":0.000,\"y\":0.000},{\"x\":4.000,\"y\":0.000}]")) << json;
	EXPECT_TRUE(world_sim::testing::containsNear(json, "\"point\":{\"x\":4.000,\"y\":-2.500},\"kind\":\"GuideLine\"")) << json;
	EXPECT_TRUE(world_sim::testing::containsNear(json, "\"source\":\"NearbyStructure\",\"relation\":\"Perpendicular\",\"from\":{\"x\":4.000,\"y\":0.000},\"distanceFromNodeMeters\":2.500")) << json;
	EXPECT_TRUE(contains(json, "\"lengthSnap\":\"CommonLength\",\"lengthMeters\":2.500,\"segmentLengthMeters\":2.500,\"matchedEdgeCount\":2,\"commonLengthsMeters\":[2.500,4.000]")) << json;
	EXPECT_TRUE(contains(json, "\"closesShape\":false")) << json;
	EXPECT_TRUE(contains(json, "\"reason\":\"the \\\"area\\\" is unexplored\"")) << json;
	EXPECT_FALSE(contains(json, "\"rectangle\"")) << json;
}

TEST(DrawingStateJson, TheRectangleToolReportsItsCornersUnderTheRectangleKey) {
	DrawingSnapshot shot = atLanding();
	shot.tool = world_sim::ToolKind::Rectangle;
	shot.followingPointer = true;
	shot.pressPending = true;
	shot.points = {{2.0F, 1.0F}};
	shot.rectangleCorners = {{2.0F, 1.0F}, {6.0F, 1.0F}, {6.0F, 4.0F}, {2.0F, 4.0F}};
	shot.rectangleLabel = "4 x 3 m";
	shot.snap =
		DrawingSnapshot::Snap{.point = {6.0F, 4.0F}, .rectangleKind = construction::RectangleSnapKind::Rounded, .closesShape = true};
	const std::string json = render(shot);
	EXPECT_TRUE(contains(json, "\"tool\":\"rectangle\"")) << json;
	EXPECT_TRUE(contains(json, "\"rectangle\":{\"pressPending\":true,\"firstCorner\":{\"x\":2.000,\"y\":1.000},\"corners\":[")) << json;
	EXPECT_TRUE(contains(json, "\"sizeLabel\":\"4 x 3 m\"")) << json;
	EXPECT_TRUE(contains(json, "\"kind\":\"Rounded\"")) << json;
	EXPECT_TRUE(contains(json, "\"segmentLengthMeters\":null")) << json;
}

TEST(DrawingStateJson, ThePaintToolReportsTheStrokeItHolds) {
	DrawingSnapshot shot = atLanding();
	shot.tool = world_sim::ToolKind::Paint;
	std::string json = render(shot);
	EXPECT_TRUE(contains(json, "\"tool\":\"paint\"")) << json;
	EXPECT_TRUE(contains(json, "\"paint\":{\"held\":false,\"points\":0,\"holes\":0}")) << json;
	shot.stroke = DrawingSnapshot::Stroke{.points = 44, .holes = 1};
	json = render(shot);
	EXPECT_TRUE(contains(json, "\"paint\":{\"held\":true,\"points\":44,\"holes\":1}")) << json;
}

TEST(DrawingStateJson, TheOpeningToolNamesTheWallAndHowFarAlongItTheOpeningIs) {
	DrawingSnapshot shot = atLanding();
	shot.tool = world_sim::ToolKind::Opening;
	shot.followingPointer = true;
	shot.openingType = "Door";
	shot.openingSnap = construction::OpeningSnap{.segment = 7, .t = 0.5F, .point = {4.0F, -26.0F}, .valid = true};
	shot.status.opening = true;
	shot.status.openingType = "Door";
	shot.status.openingWidthMeters = 0.9F;
	shot.status.openingThickness = "Regular";
	shot.status.openingThicknessesRefused = {"Thick"};
	const std::string json = render(shot);
	EXPECT_TRUE(world_sim::testing::containsNear(json, "\"opening\":{\"type\":\"Door\",\"snap\":{\"wall\":7,\"fractionAlongWall\":0.500,\"point\":{\"x\":4.000,\"y\":-26.000}}}")) << json;
	EXPECT_TRUE(contains(
		json, "\"openingType\":\"Door\",\"openingWidthMeters\":0.900,\"openingThickness\":\"Regular\",\"openingThicknessesRefused\":[\"Thick\"]}"
	)) << json;
}

TEST(DrawingStateJson, ModifyNamesItsTargetAndWhetherTheNextCommitCuts) {
	DrawingSnapshot shot;
	shot.tool = world_sim::ToolKind::Modify;
	shot.modifyTarget = 4;
	shot.modifySubtract = true;
	shot.status = {.active = true, .modify = true, .modifySubtract = true, .subtractToggle = false, .areaDeltaSquareMeters = -12.0F};
	const std::string json = render(shot);
	EXPECT_TRUE(contains(json, "\"tool\":\"modify\"")) << json;
	EXPECT_TRUE(contains(json, "\"modify\":{\"target\":4,\"subtract\":true}")) << json;
	EXPECT_TRUE(contains(json, "\"subtractToggle\":false,\"areaDeltaSquareMeters\":-12.000")) << json;
}

TEST(DrawingStateJson, SettingsKeyGuideAndDialogAreThereWithOrWithoutATool) {
	DrawingStateContext context;
	context.settings.angleSteps = true;
	context.dialogOpen = true;
	DrawingSnapshot withTool;
	withTool.tool = world_sim::ToolKind::Wall;
	for (const DrawingSnapshot& shot : {DrawingSnapshot{}, withTool}) {
		const auto parsed = nlohmann::json::parse(render(shot, context));
		const auto& settings = parsed.at("settings");
		EXPECT_EQ(settings.size(), 14U);
		EXPECT_TRUE(settings.at("angleSteps").get<bool>());
		EXPECT_FALSE(settings.at("guidesFromShape").get<bool>());
		EXPECT_TRUE(parsed.at("dialogOpen").get<bool>());
		EXPECT_TRUE(parsed.at("keyGuide").contains("shown"));
	}
	context.dialogOpen = false;
	context.settings.angleSteps = false;
	const auto parsed = nlohmann::json::parse(render(withTool, context));
	EXPECT_FALSE(parsed.at("dialogOpen").get<bool>());
	EXPECT_FALSE(parsed.at("settings").at("angleSteps").get<bool>());
}

TEST(DrawingStateJson, EachSettingAloneChangesItsOwnKeyAndNoOther) {
	using world_sim::DrawingSettings;
	struct Flag {
		const char* key;
		bool DrawingSettings::* member;
	};
	const std::vector<Flag> flags = {
		{"angleSteps", &DrawingSettings::angleSteps},
		{"guidesFromShape", &DrawingSettings::guidesFromShape},
		{"alignToExistingBuildings", &DrawingSettings::alignToExistingBuildings},
		{"guidesFromNorthAndSouth", &DrawingSettings::guidesFromNorthAndSouth},
		{"guideCrossings", &DrawingSettings::guideCrossings},
		{"commonLengths", &DrawingSettings::commonLengths},
		{"guideDistances", &DrawingSettings::guideDistances},
		{"angleReadout", &DrawingSettings::angleReadout},
		{"roundLengths", &DrawingSettings::roundLengths},
		{"showKeyGuide", &DrawingSettings::showKeyGuide},
	};
	const auto settingsOf = [](const DrawingSettings& settings) {
		DrawingStateContext context;
		context.settings = settings;
		return nlohmann::json::parse(render(DrawingSnapshot{}, context)).at("settings");
	};
	const auto baseline = settingsOf(DrawingSettings{});
	EXPECT_EQ(baseline.size(), flags.size() + 4);
	for (const Flag& flag : flags) {
		DrawingSettings changed;
		changed.*flag.member = true;
		auto expected = baseline;
		expected[flag.key] = true;
		EXPECT_EQ(settingsOf(changed), expected) << flag.key;
	}
	DrawingSettings freeform;
	freeform.foundationMode = assets::DrawingMode::Freeform;
	auto expected = baseline;
	expected["foundationMode"] = "Freeform";
	EXPECT_EQ(settingsOf(freeform), expected);
	freeform.fieldMode = assets::DrawingMode::Freeform;
	expected["fieldMode"] = "Freeform";
	EXPECT_EQ(settingsOf(freeform), expected);
	freeform.brushShape = geometry::BrushShape::Square;
	expected["brushShape"] = "Square";
	EXPECT_EQ(settingsOf(freeform), expected);
	freeform.brushWidthMeters = 7.5F;
	expected["brushWidthMeters"] = 7.5;
	EXPECT_EQ(settingsOf(freeform), expected);
}

TEST(DrawingStateJson, TheKeyGuideIsShownWhenAToolIsActiveAndTheSettingIsOn) {
	struct Case {
		bool tool;
		bool showKeyGuide;
		bool collapsed;
		bool shown;
	};
	const std::vector<Case> cases = {
		{false, true, false, false},
		{true, false, false, false},
		{true, true, false, true},
		{true, true, true, true},
	};
	for (const Case& entry : cases) {
		DrawingSnapshot shot;
		if (entry.tool) {
			shot.tool = world_sim::ToolKind::Freeform;
		}
		DrawingStateContext context;
		context.settings.showKeyGuide = entry.showKeyGuide;
		context.keyGuideCollapsed = entry.collapsed;
		const auto keyGuide = nlohmann::json::parse(render(shot, context)).at("keyGuide");
		EXPECT_EQ(keyGuide.at("shown").get<bool>(), entry.shown) << entry.tool << entry.showKeyGuide << entry.collapsed;
		EXPECT_EQ(keyGuide.at("collapsed").get<bool>(), entry.collapsed) << entry.tool << entry.showKeyGuide << entry.collapsed;
	}
}

TEST(DrawingStateJson, TheStatusHintAndTheJsonAgreeForEachStateItDistinguishes) {
	using world_sim::DrawingStatus;
	struct Case {
		const char*	   name;
		DrawingStatus  status;
		const char*	   text;
		StatusHintTone tone;
	};
	const auto rectangle = [](int points, bool valid, const char* message) {
		return DrawingStatus{
			.active = true, .mode = assets::DrawingMode::Rectangle, .pointCount = points, .valid = valid, .message = message
		};
	};
	const auto freeform = [](int points, bool valid, const char* message) {
		return DrawingStatus{
			.active = true, .mode = assets::DrawingMode::Freeform, .pointCount = points, .valid = valid, .message = message
		};
	};
	const auto field = [](assets::DrawingMode mode, int points, bool valid, const char* message) {
		return DrawingStatus{
			.active = true, .mode = mode, .use = world_sim::AreaUse::Field, .pointCount = points, .valid = valid, .message = message
		};
	};
	const auto clearingField = [&field](bool valid, const char* message) {
		DrawingStatus status = field(assets::DrawingMode::Rectangle, 1, valid, message);
		status.clears = "3 trees, 2 rocks";
		return status;
	};
	const auto wall = [](int points, bool valid, const char* message) {
		return DrawingStatus{.active = true, .wall = true, .pointCount = points, .valid = valid, .message = message};
	};
	const auto opening = [](bool valid, const char* message) {
		return DrawingStatus{.active = true, .opening = true, .valid = valid, .message = message};
	};
	const auto modify = [](int points, bool subtract, bool valid, const char* message) {
		return DrawingStatus{
			.active = true, .modify = true, .modifySubtract = subtract, .pointCount = points, .valid = valid, .message = message
		};
	};
	const std::vector<Case> cases = {
		{"no tool", {}, "Ready", StatusHintTone::Ok},
		{"rectangle, no corner", rectangle(0, true, ""), "Click or drag from a corner", StatusHintTone::Ok},
		{"rectangle, one corner", rectangle(1, true, ""), "Click the opposite corner", StatusHintTone::Ok},
		{"rectangle, refused", rectangle(1, false, "not on buildable ground"), "not on buildable ground", StatusHintTone::Crit},
		{"freeform, no point", freeform(0, true, ""), "Ready", StatusHintTone::Ok},
		{"freeform, two points", freeform(2, true, ""), "Keep placing points", StatusHintTone::Warn},
		{"freeform, three points", freeform(3, true, ""), "Click origin to close", StatusHintTone::Ok},
		{"freeform, refused", freeform(3, false, "crosses itself"), "crosses itself", StatusHintTone::Crit},
		{"freeform, refused with one point", freeform(1, false, "crosses itself"), "crosses itself", StatusHintTone::Crit},
		{"freeform, invalid with no message", freeform(3, false, ""), "Ready", StatusHintTone::Ok},
		{"field, no corner", field(assets::DrawingMode::Rectangle, 0, true, ""), "Ready", StatusHintTone::Ok},
		{"field, two points", field(assets::DrawingMode::Freeform, 2, true, ""), "Ready", StatusHintTone::Ok},
		{"field, nothing painted", field(assets::DrawingMode::Paint, 0, true, ""), "Drag to paint", StatusHintTone::Ok},
		{"field, refused", field(assets::DrawingMode::Freeform, 2, false, "overlaps Field 1"), "overlaps Field 1", StatusHintTone::Crit},
		{"field, with things on it", clearingField(true, ""), "Clears 3 trees, 2 rocks", StatusHintTone::Warn},
		{"field, with things on it and refused", clearingField(false, "overlaps Field 1"), "overlaps Field 1", StatusHintTone::Crit},
		{"modify, no point", modify(0, false, true, ""), "Start on the foundation's edge", StatusHintTone::Ok},
		{"modify, first point off the edge",
		 modify(0, false, false, "start on the foundation's edge"),
		 "start on the foundation's edge",
		 StatusHintTone::Crit},
		{"modify, an addition's first point", modify(1, false, true, ""), "Ctrl to subtract", StatusHintTone::Ok},
		{"modify, a cut's first point", modify(1, true, true, ""), "Click the edge to finish", StatusHintTone::Ok},
		{"modify, a point off the edge", modify(2, false, true, ""), "Click the edge to finish", StatusHintTone::Ok},
		{"modify, a cut refused",
		 modify(1, true, false, "finish the pending removal first"),
		 "finish the pending removal first",
		 StatusHintTone::Crit},
		{"wall, no foundation yet", wall(0, true, ""), "Click a foundation to start", StatusHintTone::Warn},
		{"wall, chain started", wall(2, true, ""), "Right-click / Enter to finish", StatusHintTone::Ok},
		{"wall, refused", wall(2, false, "off the foundation"), "off the foundation", StatusHintTone::Crit},
		{"opening, fits", opening(true, ""), "Click a wall to place", StatusHintTone::Ok},
		{"opening, no wall near", opening(false, ""), "Hover a wall", StatusHintTone::Warn},
		{"opening, no wall in range", opening(false, "no wall in range"), "no wall in range", StatusHintTone::Warn},
		{"opening, blocked", opening(false, "too close to a corner"), "too close to a corner", StatusHintTone::Crit},
		{"opening, wall being demolished",
		 opening(false, "the wall is being demolished"),
		 "the wall is being demolished",
		 StatusHintTone::Crit},
	};
	for (const Case& entry : cases) {
		const world_sim::StatusHint hint = world_sim::statusHint(entry.status);
		EXPECT_EQ(hint.text, entry.text) << entry.name;
		EXPECT_EQ(hint.tone, entry.tone) << entry.name;
		DrawingSnapshot shot;
		shot.status = entry.status;
		const auto parsed = nlohmann::json::parse(render(shot));
		EXPECT_EQ(parsed.at("status").at("hint").get<std::string>(), entry.text) << entry.name;
	}
}

// The status names what an area tool draws, and which way its rows run once it has a shape; no other tool has either.
TEST(DrawingStateJson, AnAreaToolNamesItsUseAndAFieldItsRowDirection) {
	const auto statusOf = [](const world_sim::DrawingStatus& status) {
		DrawingSnapshot shot;
		shot.status = status;
		return nlohmann::json::parse(render(shot)).at("status");
	};
	const auto field = statusOf(
		{.active = true, .mode = assets::DrawingMode::Rectangle, .use = world_sim::AreaUse::Field, .rowMillidegrees = 22500, .pointCount = 1}
	);
	EXPECT_EQ(field.at("use").get<std::string>(), "field");
	EXPECT_DOUBLE_EQ(field.at("rowDegrees").get<double>(), 22.5);
	const auto foundation = statusOf({.active = true, .mode = assets::DrawingMode::Freeform});
	EXPECT_EQ(foundation.at("use").get<std::string>(), "foundation");
	EXPECT_FALSE(foundation.contains("rowDegrees"));
	EXPECT_FALSE(statusOf({.active = true, .wall = true}).contains("use"));
}
