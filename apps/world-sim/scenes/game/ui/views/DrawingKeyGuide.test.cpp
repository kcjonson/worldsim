// The key guide's content against the drawing-system spec's Key guide tables, the keys that collapse it,
// and its legend glyphs against the preview's look.

#include "DrawingKeyGuide.h"

#include "scenes/game/world/construction/DrawingSystem.h"

#include <assets/ConstructionRegistry.h>

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace world_sim {

	namespace {

		std::string phrase(const std::vector<KeyGuidePart>& parts) {
			std::string text;
			for (const KeyGuidePart& part : parts) {
				text += (text.empty() ? "" : " ") + part.text;
			}
			return text;
		}

		// A tool's rows as the player reads them, "Keys: Action." each.
		std::string rowsRead(ToolKind tool) {
			std::string read;
			for (const KeyGuideKeyRow& row : keyGuideContent(tool, AreaUse::Foundation, DrawingSettings{}).keyRows) {
				read += (read.empty() ? "" : " ") + phrase(row.keys) + ": " + row.action + ".";
			}
			return read;
		}

		constexpr std::array
			kEveryTool{ToolKind::Rectangle, ToolKind::Paint, ToolKind::Freeform, ToolKind::Wall, ToolKind::Opening, ToolKind::Modify};

		// The words among the keys, which are dim text and never chips.
		const std::set<std::string> kDimWords{
			"or",
			"again",
			"point 1",
			"a wall",
			"a foundation edge",
			"the edge, points outside, the edge again",
			"hides this",
			"/"
		};

		std::vector<LegendGlyph> glyphs(ToolKind tool, const DrawingSettings& settings) {
			std::vector<LegendGlyph> shown;
			for (const KeyGuideLegendRow& row : keyGuideContent(tool, AreaUse::Foundation, settings).legendRows) {
				shown.push_back(row.glyph);
			}
			return shown;
		}

		DrawingSettings everyHelper() {
			return {
				.angleSteps = true,
				.guidesFromShape = true,
				.alignToExistingBuildings = true,
				.guidesFromNorthAndSouth = true,
				.guideCrossings = true,
				.commonLengths = true,
				.guideDistances = true,
				.angleReadout = true,
				.roundLengths = true,
				.showKeyGuide = true,
			};
		}

	} // namespace

	TEST(KeyGuideContentTest, EachToolListsTheDesignSpecsKeyRows) {
		EXPECT_EQ(
			rowsRead(ToolKind::Rectangle),
			"Click: Place two opposite corners (or drag). Backspace / Esc / Right-click: Drop the first corner. Esc again: Leave "
			"the tool. Alt: Hold to place the raw cursor (no snapping)."
		);
		EXPECT_EQ(
			rowsRead(ToolKind::Paint),
			"Drag: Paint. Click: Paint one dab. [ / ]: Smaller or larger brush. Esc / Right-click: Drop what is being painted. "
			"Esc again: Leave the tool."
		);
		EXPECT_EQ(
			rowsRead(ToolKind::Freeform),
			"Click: Place a point. Click point 1: Close the shape. Backspace: Undo a point. Esc / Right-click: Cancel the shape. "
			"Esc again: Leave the tool. Alt: Hold to turn snapping off."
		);
		EXPECT_EQ(
			rowsRead(ToolKind::Wall),
			"Click: Place a point. Click point 1: Close the loop. Double-click / Enter: End the wall. Right-click: End the wall "
			"and leave the tool. Backspace: Undo a point. Esc: End the wall. Esc again: Leave the tool. Ctrl+click a foundation "
			"edge: Wall the whole edge. Alt: Hold to turn snapping off."
		);
		EXPECT_EQ(rowsRead(ToolKind::Opening), "Click a wall: Place it. Esc / Right-click: Leave the tool.");
		EXPECT_EQ(
			rowsRead(ToolKind::Modify),
			"Click the edge, points outside, the edge again: Add. Ctrl: Hold to subtract (points inside). Backspace: Undo a "
			"point. Esc / Right-click: Cancel the edit. Esc again: Stop modifying. Alt: Hold to turn snapping off."
		);
	}

	// Drawing a field adds the keys that turn its rows, before the row for Alt.
	TEST(KeyGuideContentTest, AFieldListsTheKeysThatTurnItsRows) {
		for (const ToolKind tool : {ToolKind::Rectangle, ToolKind::Freeform}) {
			std::vector<KeyGuideKeyRow>		  rows = keyGuideContent(tool, AreaUse::Field, DrawingSettings{}).keyRows;
			const std::vector<KeyGuideKeyRow> foundation = keyGuideContent(tool, AreaUse::Foundation, DrawingSettings{}).keyRows;
			ASSERT_EQ(rows.size(), foundation.size() + 1);
			const auto turn = rows.end() - 2;
			EXPECT_EQ(phrase(turn->keys), "Q / E");
			EXPECT_EQ(turn->action, "Turn the rows");
			rows.erase(turn);
			EXPECT_EQ(rows, foundation);
		}
		// Paint has no row for Alt, since nothing snaps.
		const std::vector<KeyGuideKeyRow> painted = keyGuideContent(ToolKind::Paint, AreaUse::Field, DrawingSettings{}).keyRows;
		EXPECT_EQ(painted.back().action, "Turn the rows");
	}

	// Only the keys themselves are chips, in every tool's rows; the words among them are not.
	TEST(KeyGuideContentTest, OnlyKeysAreChips) {
		for (const ToolKind tool : kEveryTool) {
			for (const KeyGuideKeyRow& row : keyGuideContent(tool, AreaUse::Field, DrawingSettings{}).keyRows) {
				ASSERT_FALSE(row.keys.empty()) << row.action;
				EXPECT_TRUE(row.keys.front().chip) << row.action;
				for (const KeyGuidePart& part : row.keys) {
					EXPECT_EQ(part.chip, !kDimWords.contains(part.text)) << '"' << part.text << "\" in \"" << row.action << '"';
				}
			}
		}
	}

	// Placing an item that turns (rotatable-placed-items 14.4): Q / E, drag, Alt, and Esc / Right-click, no legend.
	TEST(KeyGuideContentTest, PlacingListsTheTurningKeys) {
		const KeyGuideContent content = placingKeyGuideContent();
		std::vector<std::string> actions;
		for (const KeyGuideKeyRow& row : content.keyRows) {
			actions.push_back(row.action);
		}
		EXPECT_EQ(actions, (std::vector<std::string>{"Turn", "Turn to face the pointer", "Hold to turn freely", "Leave"}));
		EXPECT_TRUE(content.legendRows.empty());
		EXPECT_EQ(content.foot, keyGuideContent(ToolKind::Freeform, AreaUse::Foundation, DrawingSettings{}).foot);
	}

	TEST(KeyGuideContentTest, TheFootLineSaysHowToHideIt) {
		const KeyGuideContent content = keyGuideContent(ToolKind::Freeform, AreaUse::Foundation, DrawingSettings{});
		ASSERT_EQ(content.foot.size(), 4U);
		EXPECT_EQ(
			content.foot,
			(std::vector<KeyGuidePart>{
				{.text = "?", .chip = true},
				{.text = "or", .chip = false},
				{.text = "H", .chip = true},
				{.text = "hides this", .chip = false},
			})
		);
	}

	TEST(KeyGuideContentTest, EachLegendRowIsSwitchedByItsHelpers) {
		using enum LegendGlyph;
		const std::vector<std::pair<DrawingSettings, std::vector<LegendGlyph>>> cases{
			{DrawingSettings{}, {}},
			{DrawingSettings{.angleSteps = true}, {Guide, RightAngle}},
			{DrawingSettings{.guidesFromShape = true}, {Guide, RightAngle}},
			{DrawingSettings{.alignToExistingBuildings = true}, {Guide, RightAngle}},
			{DrawingSettings{.guidesFromNorthAndSouth = true}, {Guide, RightAngle}},
			{DrawingSettings{.guideCrossings = true}, {}},
			{DrawingSettings{.guidesFromNorthAndSouth = true, .guideCrossings = true}, {Guide, RightAngle, Crossing}},
			{DrawingSettings{.commonLengths = true}, {CommonLength}},
			{DrawingSettings{.guideDistances = true}, {}},
			{DrawingSettings{.angleReadout = true}, {RightAngle, AngleArc}},
			{DrawingSettings{.roundLengths = true}, {}},
			{everyHelper(), {Guide, RightAngle, Crossing, CommonLength, AngleArc}},
		};
		for (const ToolKind tool : {ToolKind::Freeform, ToolKind::Wall, ToolKind::Modify}) {
			for (std::size_t index = 0; index < cases.size(); ++index) {
				EXPECT_EQ(glyphs(tool, cases[index].first), cases[index].second) << "case " << index << ", tool " << static_cast<int>(tool);
			}
		}
	}

	TEST(KeyGuideContentTest, LegendRowsReadAsTheDesignSpecsLines) {
		std::vector<std::string> lines;
		for (const KeyGuideLegendRow& row : keyGuideContent(ToolKind::Freeform, AreaUse::Foundation, everyHelper()).legendRows) {
			lines.push_back(row.text);
		}
		EXPECT_EQ(
			lines,
			(std::vector<std::string>{
				"Lined up with something",
				"A square corner",
				"Two guides cross",
				"= and ticks: same length as an edge already built",
				"Arc and degrees: the corner's angle",
			})
		);
	}

	TEST(KeyGuideContentTest, TheRectangleAndOpeningToolsHaveNoLegend) {
		EXPECT_TRUE(keyGuideContent(ToolKind::Rectangle, AreaUse::Field, everyHelper()).legendRows.empty());
		EXPECT_TRUE(keyGuideContent(ToolKind::Paint, AreaUse::Field, everyHelper()).legendRows.empty());
		EXPECT_TRUE(keyGuideContent(ToolKind::Opening, AreaUse::Foundation, everyHelper()).legendRows.empty());
	}

	TEST(KeyGuideToggleTest, TheQuestionMarkCharacterAndAPressOfHToggleIt) {
		using Type = sitka::InputEvent::Type;
		EXPECT_TRUE(togglesKeyGuide({.type = Type::Char, .codepoint = U'?'}));
		EXPECT_TRUE(togglesKeyGuide({.type = Type::KeyDown, .key = sitka::Key::H}));
		EXPECT_TRUE(togglesKeyGuide({.type = Type::KeyDown, .mods = sitka::ModShift, .key = sitka::Key::H}));
	}

	TEST(KeyGuideToggleTest, NothingElseTogglesIt) {
		using Type = sitka::InputEvent::Type;
		EXPECT_FALSE(togglesKeyGuide({.type = Type::Char, .codepoint = U'h'}));
		EXPECT_FALSE(togglesKeyGuide({.type = Type::Char, .codepoint = U'H'}));
		EXPECT_FALSE(togglesKeyGuide({.type = Type::Char, .codepoint = U'/'}));
		EXPECT_FALSE(togglesKeyGuide({.type = Type::KeyDown, .repeat = true, .key = sitka::Key::H}));
		EXPECT_FALSE(togglesKeyGuide({.type = Type::KeyUp, .key = sitka::Key::H}));
		EXPECT_FALSE(togglesKeyGuide({.type = Type::KeyDown, .key = sitka::Key::Slash}));
		EXPECT_FALSE(togglesKeyGuide({.type = Type::KeyDown, .key = sitka::Key::J}));
	}

	// The game takes the toggle only while a drawing tool is active, no modal dialog is open, and Show key guide is on.
	TEST(KeyGuideToggleTest, TheGameTakesItOnlyWhileAToolIsOnNoDialogIsOpenAndTheSettingIs) {
		using Type = sitka::InputEvent::Type;
		const sitka::InputEvent							  question{.type = Type::Char, .codepoint = U'?'};
		const sitka::InputEvent							  pressH{.type = Type::KeyDown, .key = sitka::Key::H};
		const KeyGuideToggle::State								  on{.toolActive = true, .modalDialogOpen = false, .showKeyGuide = true};
		const std::vector<std::pair<KeyGuideToggle::State, bool>> cases{
			{on, true},
			{{.toolActive = false, .modalDialogOpen = false, .showKeyGuide = true}, false},
			{{.toolActive = true, .modalDialogOpen = true, .showKeyGuide = true}, false},
			{{.toolActive = true, .modalDialogOpen = false, .showKeyGuide = false}, false},
		};
		for (std::size_t index = 0; index < cases.size(); ++index) {
			KeyGuideToggle toggle;
			EXPECT_EQ(toggle.takes(question, cases[index].first), cases[index].second) << "?, case " << index;
			EXPECT_EQ(toggle.takes(pressH, cases[index].first), cases[index].second) << "H, case " << index;
		}
		KeyGuideToggle toggle;
		EXPECT_FALSE(toggle.takes({.type = Type::Char, .codepoint = U'h'}, on));
	}

	// A held `?` is a key-down, its `?`, then repeated key-downs each with a `?`: it toggles once, and a fresh press after
	// the release toggles again.
	TEST(KeyGuideToggleTest, AHeldQuestionMarkTogglesOnce) {
		using Type = sitka::InputEvent::Type;
		const KeyGuideToggle::State	 on{.toolActive = true, .modalDialogOpen = false, .showKeyGuide = true};
		const sitka::InputEvent press{.type = Type::KeyDown, .mods = sitka::ModShift, .key = sitka::Key::Slash};
		const sitka::InputEvent repeat{
			.type = Type::KeyDown, .mods = sitka::ModShift, .repeat = true, .key = sitka::Key::Slash
		};
		const sitka::InputEvent release{.type = Type::KeyUp, .mods = sitka::ModShift, .key = sitka::Key::Slash};
		const sitka::InputEvent question{.type = Type::Char, .codepoint = U'?'};
		KeyGuideToggle				 toggle;
		int							 toggles = 0;
		const auto					 feed = [&](const sitka::InputEvent& event) {
			  if (toggle.takes(event, on)) {
				  ++toggles;
			  }
		};
		feed(press);
		feed(question);
		for (int held = 0; held < 5; ++held) {
			feed(repeat);
			feed(question);
		}
		feed(release);
		EXPECT_EQ(toggles, 1);
		feed(press);
		feed(question);
		EXPECT_EQ(toggles, 2);
	}

	// Every glyph's marks lie in its box (a stroke's points, a dot's disc, the band an arc draws over its sweep), at the
	// default look and with the marker and the crossing dot set far larger than the box.
	TEST(LegendGlyphTest, EveryGlyphStaysInItsBox) {
		assets::PreviewStyle large;
		large.rightAngleMarkerPx = 40.0F;
		large.guideCrossingDotPx = 30.0F;
		const auto inside = [](cedar::Vec2 point, float reach) {
			return point.x - reach >= 0.0F && point.y - reach >= 0.0F && point.x + reach <= kLegendGlyphWidth &&
				   point.y + reach <= kLegendGlyphHeight;
		};
		constexpr int kArcSamples = 32;
		using enum LegendGlyph;
		for (const assets::PreviewStyle& style : {assets::PreviewStyle{}, large}) {
			for (const LegendGlyph glyph : {Guide, RightAngle, Crossing, CommonLength, AngleArc}) {
				const DrawingFeedbackPlan plan = planLegendGlyph(glyph, style, {1.0F, 1.0F, 1.0F, 1.0F});
				EXPECT_FALSE(plan.strokes.empty()) << static_cast<int>(glyph);
				for (const FeedbackStroke& stroke : plan.strokes) {
					for (std::size_t index = 0; index < stroke.pointCount; ++index) {
						EXPECT_TRUE(inside(stroke.points[index], 0.0F)) << static_cast<int>(glyph) << " point " << index;
					}
				}
				for (const FeedbackDot& dot : plan.dots) {
					EXPECT_TRUE(inside(dot.center, dot.radius)) << static_cast<int>(glyph) << " dot radius " << dot.radius;
				}
				for (const FeedbackArc& arc : plan.arcs) {
					for (int sample = 0; sample <= kArcSamples; ++sample) {
						const float angle = arc.startRadians + (arc.sweepRadians * static_cast<float>(sample) / kArcSamples);
						for (const float radius : {arc.radius - (arc.width * 0.5F), arc.radius + (arc.width * 0.5F)}) {
							const cedar::Vec2 point{
								arc.center.x + (radius * std::cos(angle)), arc.center.y + (radius * std::sin(angle))
							};
							EXPECT_TRUE(inside(point, 0.0F))
								<< static_cast<int>(glyph) << " arc at " << angle << " radians, radius " << radius;
						}
					}
				}
			}
		}
	}

	// The right-angle marker's legs keep to the box: the look's length while it fits, the cap beyond it.
	TEST(LegendGlyphTest, TheRightAngleMarkersLegsAreHeldToTheBox) {
		const auto legOf = [](float markerPx) {
			assets::PreviewStyle style;
			style.rightAngleMarkerPx = markerPx;
			const DrawingFeedbackPlan plan = planLegendGlyph(LegendGlyph::RightAngle, style, {});
			const FeedbackStroke&	  marker = plan.strokes.back();
			EXPECT_EQ(marker.pointCount, 3U);
			// Its first point is the corner plus the upright leg, its last the corner plus the level one.
			return std::pair{marker.points[2].x - marker.points[0].x, marker.points[2].y - marker.points[0].y};
		};
		const auto [smallAcross, smallUp] = legOf(6.0F);
		EXPECT_FLOAT_EQ(smallAcross, 6.0F);
		EXPECT_FLOAT_EQ(smallUp, 6.0F);
		const auto [largeAcross, largeUp] = legOf(40.0F);
		EXPECT_LT(largeAcross, kLegendGlyphHeight);
		EXPECT_LT(largeUp, kLegendGlyphHeight);
		EXPECT_FLOAT_EQ(largeAcross, largeUp);
	}

	// The solid edges take the geometry colour the panel passes in, and the marks the marker look.
	TEST(LegendGlyphTest, EdgesTakeTheGeometryColourAndMarksTheMarkerLook) {
		assets::PreviewStyle style;
		style.markerOpacity = 0.7F;
		const cedar::Color geometry{0.25F, 0.5F, 0.75F, 1.0F};
		const cedar::Color marker{style.guideColor.r, style.guideColor.g, style.guideColor.b, 0.7F};
		const auto				same = [](cedar::Color left, cedar::Color right) {
			 return left.r == right.r && left.g == right.g && left.b == right.b && left.a == right.a;
		};

		const DrawingFeedbackPlan square = planLegendGlyph(LegendGlyph::RightAngle, style, geometry);
		ASSERT_EQ(square.strokes.size(), 2U);
		EXPECT_TRUE(same(square.strokes[0].color, geometry));
		EXPECT_TRUE(same(square.strokes[1].color, marker));

		const DrawingFeedbackPlan angle = planLegendGlyph(LegendGlyph::AngleArc, style, geometry);
		ASSERT_EQ(angle.strokes.size(), 1U);
		ASSERT_EQ(angle.arcs.size(), 1U);
		EXPECT_TRUE(same(angle.strokes[0].color, geometry));
		EXPECT_TRUE(same(angle.arcs[0].color, marker));

		const DrawingFeedbackPlan length = planLegendGlyph(LegendGlyph::CommonLength, style, geometry);
		ASSERT_GE(length.strokes.size(), 2U);
		EXPECT_TRUE(same(length.strokes[1].color, geometry));

		const DrawingFeedbackPlan crossing = planLegendGlyph(LegendGlyph::Crossing, style, geometry);
		ASSERT_EQ(crossing.dots.size(), 1U);
		EXPECT_TRUE(same(crossing.dots[0].fill, marker));
	}

	// The glyphs take the look keys the preview's marks take: the guide's dash, width and opacity, the marker opacity,
	// and the common-length color by source.
	TEST(LegendGlyphTest, GlyphsFollowThePreviewsLookKeys) {
		assets::PreviewStyle style;
		style.guideDashPx = 2.0F;
		style.guideGapPx = 3.0F;
		style.guideWidth = 1.25F;
		style.guideOpacity = 0.5F;
		style.markerOpacity = 0.8F;
		style.guideColorMode = assets::GuideColorMode::BySource;

		const DrawingFeedbackPlan guide = planLegendGlyph(LegendGlyph::Guide, style, {});
		ASSERT_EQ(guide.strokes.size(), 1U);
		ASSERT_TRUE(guide.strokes[0].dash.has_value());
		EXPECT_EQ(guide.strokes[0].dash->dash, 2.0F);
		EXPECT_EQ(guide.strokes[0].dash->gap, 3.0F);
		EXPECT_EQ(guide.strokes[0].width, 1.25F);
		EXPECT_EQ(guide.strokes[0].color.a, 0.5F);
		EXPECT_EQ(guide.strokes[0].color.r, style.guideColorShape.r);

		const DrawingFeedbackPlan crossing = planLegendGlyph(LegendGlyph::Crossing, style, {});
		ASSERT_EQ(crossing.dots.size(), 1U);
		EXPECT_EQ(crossing.dots[0].radius, style.guideCrossingDotPx);
		EXPECT_EQ(crossing.dots[0].fill.a, 0.8F);

		const DrawingFeedbackPlan length = planLegendGlyph(LegendGlyph::CommonLength, style, {});
		ASSERT_FALSE(length.strokes.empty());
		EXPECT_EQ(length.strokes.back().color.r, style.guideColorLength.r);
		EXPECT_EQ(length.strokes.back().color.a, 0.8F);
	}

} // namespace world_sim
