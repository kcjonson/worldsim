#include "FigurePreview.h"
#include "PaneFacts.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/ViewConfig.h>
#include <assets/ViewProjection.h>
#include <cedar/primitives/Primitives.h>
#include <ecs/figure/BodyRoll.h>
#include <ecs/figure/WornRoll.h>
#include <sitka/components/Button.h>
#include <sitka/components/Checkbox.h>
#include <sitka/components/SegmentedControl.h>
#include <sitka/shapes/Rectangle.h>
#include <sitka/theme/Tokens.h>
#include <sitka/theme/Variants.h>
#include <world/rendering/ItemViewDrawing.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>
#include <string_view>
#include <utility>

namespace asset_manager {

	namespace {

		constexpr float kGap = 12.0F;
		constexpr float kColumnGap = 20.0F;
		constexpr float kLabelGap = 6.0F;
		constexpr float kSwatch = 12.0F;
		constexpr float kValueWidth = 56.0F;
		constexpr float kTurnValueWidth = 72.0F;
		constexpr float kPickerWidth = 150.0F;
		constexpr float kLooksWidth = 200.0F;
		constexpr float kBoneWidth = 2.0F;
		constexpr float kJointRadius = 3.5F;
		constexpr float kFullTurn = 2.0F * std::numbers::pi_v<float>;
		// A clip paced by distance has no seconds of its own: this many cycles a second reads as a relaxed walk.
		constexpr float kStrideCyclesPerSecond = 0.8F;
		// A range narrower than this is told apart by a third decimal.
		constexpr float kFineRange = 0.2F;

		const sitka::Layout kKeepHeight{.flexShrink = 0.0F};

		sitka::Layout row(float gap) {
			return {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Row, .gap = gap, .alignItems = sitka::AlignItems::Center, .flexShrink = 0.0F};
		}

		std::vector<sitka::SelectOption> selectOptions(const std::vector<worldview::FigureOption>& options) {
			std::vector<sitka::SelectOption> entries;
			for (const worldview::FigureOption& option : options) {
				entries.push_back({.label = option.label, .value = option.value});
			}
			return entries;
		}

		const assets::ItemOverlayStyle& look() {
			return assets::ConstructionRegistry::Get().rendering().itemOverlays;
		}

		std::string turnText(float radians) {
			return std::format("{:.1f} deg", static_cast<double>(radians) * 180.0 / std::numbers::pi);
		}

		std::string numberText(const worldview::BodyLimits& limits, float value) {
			return std::format("{:.{}f}", static_cast<double>(value), limits.most - limits.least < kFineRange ? 3 : 2);
		}

		void setText(const sitka::Ref<sitka::Text>& ref, std::string value) {
			if (sitka::Text* text = ref.get()) {
				text->setText(std::move(value));
			}
		}

		/// Re-resolved by name each time: a reload clears the registry, and a stored definition would dangle.
		const assets::AssetDefinition* figureDef(const std::string& defName) {
			const assets::AssetDefinition* def = assets::AssetRegistry::Get().getDefinition(defName);
			return def != nullptr && def->figure != nullptr ? def : nullptr;
		}

		uint8_t shownLevel(const assets::FigureDef& figure, const worldview::FigurePicks& picks) {
			return picks.level.value_or(static_cast<uint8_t>(figure.detailLevels.size() - 1));
		}

	} // namespace

	// ─── The figure ───────────────────────────────────────────────────────────────────────────────────────

	FigureStageView::FigureStageView(const Args& args)
		: defName(args.defName),
		  state(args.state),
		  onCounted(args.onCounted) {}

	void FigureStageView::onMount() {
		requestUpdate();
	}

	void FigureStageView::show(const FigurePreviewState& value) {
		const worldview::FigurePicks& before = *state.picks;
		const worldview::FigurePicks& now = *value.picks;
		if (now.body != before.body || now.outfit != before.outfit) {
			look.reset();
		}
		if (now.clip != before.clip) {
			phase = 0.0F;
		}
		if (now.clip != before.clip || now.posture != before.posture || now.viewpoint != before.viewpoint) {
			box.reset();
		}
		if (now != before) {
			steps.clear();
		}
		state = value;
		requestUpdate();
	}

	void FigureStageView::update(float dt) {
		const assets::AssetDefinition* def = figureDef(defName);
		if (def == nullptr || !assets::GameViewConfig::Get().loaded()) {
			return;
		}
		const assets::FigureDef&	  figure = *def->figure;
		const worldview::FigurePicks& picks = *state.picks;
		const assets::ClipDef&		  clip = *figure.clip(picks.clip);
		const bool					  moves = !worldview::holdsOnePose(clip);
		if (state.playing && moves) {
			phase += clip.period > 0.0F ? dt / clip.period : dt * kStrideCyclesPerSecond;
			phase -= std::floor(phase);
			requestUpdate();
		}
		if (!look.has_value()) {
			const assets::OutfitDef* outfit = figure.outfit(picks.outfit); // none for a figure with no outfits
			const ecs::Worn			 worn = outfit != nullptr ? ecs::wornOutfit(*outfit, assets::AssetRegistry::Get()) : ecs::Worn{};
			look = worldview::personLook(*def, &picks.body, &worn);
		}
		if (!box.has_value()) {
			box = worldview::stageBox(*def, picks.clip, picks.posture, picks.viewpoint);
			bones = worldview::skeletonLines(figure.skeleton);
		}
		if (steps.empty()) {
			steps.resize(moves ? worldview::figurePhaseSteps(figure.detailLevels[shownLevel(figure, picks)]) : 1);
		}
		const size_t reached = moves ? worldview::figureStep(phase, static_cast<uint16_t>(steps.size())) : 0;
		const bool	 builds = !steps[reached].has_value();
		if (reached == step && !builds) {
			return;
		}
		step = reached;
		if (builds) {
			steps[step] = stager.build(worldview::stageFigure(figure, picks, phase), *look);
		}
		if (onCounted) {
			onCounted();
		}
	}

	void FigureStageView::render() {
		const cedar::Vec2 size = getSize();
		if (size.x <= 0.0F || size.y <= 0.0F || !box.has_value() || step >= steps.size() || !steps[step].has_value()) {
			return;
		}
		const worldview::StagedFigure& shown = *steps[step];
		const glm::vec2				   extent = box->high - box->low;
		const glm::vec2				   middle = (box->high + box->low) / 2.0F;
		const float					   scale = std::min(size.x / extent.x, size.y / extent.y);
		const worldview::ItemScreenFrame frame{
			.pivot = {size.x * 0.5F - middle.x * scale, size.y * 0.5F - middle.y * scale}, .pixelsPerMeter = scale
		};
		for (const cedar::TessellatedMesh& piece : shown.pieces) {
			worldview::drawItemView(piece, frame, asset_manager::look(), {.opacity = opacity(), .key = drawKey()});
		}
		if (state.trueJoints) {
			drawJoints(shown, frame, true);
		}
		if (state.drawnJoints) {
			drawJoints(shown, frame, false);
		}
	}

	void FigureStageView::drawJoints(const worldview::StagedFigure& shown, const worldview::ItemScreenFrame& frame, bool honest) {
		const assets::ViewProjection  view = assets::viewProjection(state.picks->viewpoint, assets::GameViewConfig::Get().config());
		const std::vector<glm::vec3>& joints = honest ? shown.pose.honest : shown.pose.joints;
		cedar::Color				  color = worldview::colorOf(honest ? asset_manager::look().colliderColor : asset_manager::look().anchorColor);
		color.a = opacity();
		const auto place = [&](size_t joint) { return frame.toScreen(shown.figureOrigin + assets::projectToView(joints[joint], view)); };
		for (const auto& [from, to] : bones) {
			cedar::Primitives::drawLine(
				{.start = place(from), .end = place(to), .style = {.color = color, .width = kBoneWidth}, .id = "figure_joints", .key = drawKey()}
			);
		}
		for (size_t joint = 0; joint < joints.size(); ++joint) {
			cedar::Primitives::drawCircle(
				{.center = place(joint), .radius = kJointRadius, .style = {.fill = color}, .id = "figure_joints", .key = drawKey()}
			);
		}
	}

	// ─── The pane ─────────────────────────────────────────────────────────────────────────────────────────

	FigurePreview::FigurePreview(const Args& args)
		: defName(args.defName),
		  state(args.state),
		  factsWidth(args.factsWidth),
		  onChange(args.onChange) {}

	void FigurePreview::onMount() {
		const assets::AssetDefinition* def = figureDef(defName);
		if (def == nullptr) {
			return;
		}
		state.picks = state.picks.has_value() ? worldview::settledPicks(*def->figure, *state.picks) : worldview::openingPicks(*def->figure);
		sitka::Layout columns = getLayout();
		columns.display = sitka::Display::Flex;
		columns.flexDirection = sitka::FlexDirection::Row;
		columns.gap = kColumnGap;
		setLayout(columns);
		buildStage(addChild<sitka::Component>(
			{.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = kGap, .flexGrow = 1.0F}}
		));
		facts = addChild<sitka::Component>({
			.id = "am_figure_info",
			.size = {factsWidth, sitka::kAuto},
			// Room on the right for the scrollbar.
			.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = kGap, .padding = {0.0F, kGap, 0.0F, 0.0F}},
			.overflow = sitka::Overflow::Scroll,
		});
		buildFacts(facts);
		changed();
	}

	void FigurePreview::buildStage(sitka::Ref<sitka::Component> column) {
		const assets::FigureDef& figure = *figureDef(defName)->figure;
		const auto				 labelled = [](sitka::Ref<sitka::Component> parent, const char* label) {
			  sitka::Ref<sitka::Component> entry = parent.addChild<sitka::Component>({.layout = row(kLabelGap)});
			  entry.addChild<sitka::Text>({.layout = kKeepHeight, .style = sitka::styles::text::secondary, .text = label});
			  return entry;
		};

		sitka::Ref<sitka::Component> pickers = column.addChild<sitka::Component>({.layout = row(kGap)});
		labelled(pickers, "clip").addChild<sitka::Select>({
			.id = "am_figure_clip",
			.size = {kPickerWidth, sitka::kAuto},
			.options = selectOptions(worldview::clipOptions(figure)),
			.value = state.picks->clip,
			.controlSize = sitka::ControlSize::Sm,
			.onChange =
				[this](const std::string& clip) {
					state.picks->clip = clip;
					changed();
				},
		});
		posture = labelled(pickers, "posture").addChild<sitka::Select>({
			.id = "am_figure_posture",
			.size = {kPickerWidth, sitka::kAuto},
			.options = selectOptions(worldview::postureOptions(figure)),
			.value = state.picks->posture,
			.controlSize = sitka::ControlSize::Sm,
			.onChange =
				[this](const std::string& picked) {
					state.picks->posture = picked;
					changed();
				},
		});
		pickers.addChild<sitka::SegmentedControl>({
			.id = "am_figure_view",
			.layout = kKeepHeight,
			.options = {"Front", "In game"},
			.selected = state.picks->viewpoint == assets::Viewpoint::Front ? 0 : 1,
			.controlSize = sitka::ControlSize::Sm,
			.onChange =
				[this](int index) {
					state.picks->viewpoint = index == 0 ? assets::Viewpoint::Front : assets::Viewpoint::Game;
					changed();
				},
		});
		pickers.addChild<sitka::Checkbox>({
			.id = "am_figure_play",
			.label = "Play",
			.checked = state.playing,
			.onChange =
				[this](bool checked) {
					state.playing = checked;
					changed();
				},
		});

		sitka::Ref<sitka::Component> turning = column.addChild<sitka::Component>({.layout = row(kGap)});
		turning.addChild<sitka::Text>({.layout = kKeepHeight, .style = sitka::styles::text::secondary, .text = "turn"});
		// The turns the finest level is drawn at.
		const float turnStep = 360.0F / static_cast<float>(worldview::figureTurnSteps(figure.detailLevels.back()));
		turning.addChild<sitka::Slider>({
			.id = "am_figure_turn",
			.layout = {.flexGrow = 1.0F},
			.min = 0.0F,
			.max = 360.0F - turnStep,
			.step = turnStep,
			.value = state.picks->turnRadians * 360.0F / kFullTurn,
			.onChange =
				[this](float degrees) {
					state.picks->turnRadians = degrees * kFullTurn / 360.0F;
					changed();
				},
		});
		turnValue = turning.addChild<sitka::Text>({.size = {kTurnValueWidth, sitka::kAuto}, .layout = kKeepHeight, .style = sitka::styles::text::body});

		sitka::Ref<sitka::Component> drawing = column.addChild<sitka::Component>({.layout = row(16.0F)});
		if (figure.detailLevels.size() > 1) {
			std::vector<std::string> levels;
			for (const float density : figure.detailLevels) {
				levels.push_back(std::format("{:g} px/m", density));
			}
			drawing.addChild<sitka::SegmentedControl>({
				.id = "am_figure_level",
				.layout = kKeepHeight,
				.options = levels,
				.selected = shownLevel(figure, *state.picks),
				.controlSize = sitka::ControlSize::Sm,
				.onChange =
					[this](int index) {
						state.picks->level = static_cast<uint8_t>(index);
						changed();
					},
			});
		}
		// The toggles are the legend, as a parts def's are.
		const auto toggle = [&](const char* id, const char* label, const assets::StyleColor& color, bool FigurePreviewState::*flag) {
			sitka::Ref<sitka::Component> entry = drawing.addChild<sitka::Component>({.layout = row(kLabelGap)});
			entry.addChild<sitka::Rectangle>({.size = {kSwatch, kSwatch}, .layout = kKeepHeight, .style = {.backgroundColor = worldview::colorOf(color)}});
			entry.addChild<sitka::Checkbox>({
				.id = id,
				.label = label,
				.checked = state.*flag,
				.onChange =
					[this, flag](bool checked) {
						state.*flag = checked;
						changed();
					},
			});
		};
		toggle("am_figure_true_joints", "True joints", look().colliderColor, &FigurePreviewState::trueJoints);
		toggle("am_figure_drawn_joints", "Drawn joints", look().anchorColor, &FigurePreviewState::drawnJoints);

		stage = column
					.addChild<sitka::Rectangle>({
						.id = "am_figure_stage",
						.minSize = {sitka::kAuto, 0.0F},
						.layout = {.padding = 8.0F, .flexGrow = 1.0F},
						.style = sitka::styles::inset,
						.overflow = sitka::Overflow::Clip,
					})
					.addChild<FigureStageView>({
						.size = {sitka::percent(100.0F), sitka::percent(100.0F)},
						.defName = defName,
						.state = state,
						.onCounted = [this] { showCounts(); },
					});
	}

	void FigurePreview::buildFacts(sitka::Ref<sitka::Component> column) {
		const assets::AssetDefinition& def = *figureDef(defName);
		const assets::FigureDef&	   figure = *def.figure;
		const auto					   heading = [&column](const char* text) {
			column.addChild<sitka::Text>({.layout = kKeepHeight, .style = sitka::styles::label, .text = text});
		};
		const auto keyed = [&column](std::string_view key) {
			sitka::Ref<sitka::Component> line = column.addChild<sitka::Component>({.layout = row(kPaneKeyGap)});
			line.addChild<sitka::Text>(
				{.size = {kPaneKeyWidth, sitka::kAuto}, .layout = kKeepHeight, .style = sitka::styles::text::secondary, .text = std::string(key)}
			);
			return line;
		};
		const auto picker = [&](const char* id, const char* key, const std::vector<worldview::FigureOption>& options, const std::string& value, auto set) {
			keyed(key).addChild<sitka::Select>({
				.id = id,
				.size = {kLooksWidth, sitka::kAuto},
				.options = selectOptions(options),
				.value = value,
				.controlSize = sitka::ControlSize::Sm,
				.onChange =
					[this, set](const std::string& picked) {
						set(*state.picks, picked);
						changed();
					},
			});
		};

		heading("LOOK");
		picker("am_figure_outfit", "outfit", worldview::outfitOptions(figure), state.picks->outfit, [](worldview::FigurePicks& picks, const std::string& picked) {
			picks.outfit = picked;
		});
		picker("am_figure_hair", "hair", worldview::hairOptions(figure), state.picks->body.hairStyle, [](worldview::FigurePicks& picks, const std::string& picked) {
			picks.body.hairStyle = picked;
		});
		picker(
			"am_figure_beard", "beard", worldview::beardOptions(), std::string(assets::kBeardNames[static_cast<size_t>(state.picks->body.beard)]),
			[](worldview::FigurePicks& picks, const std::string& picked) {
				picks.body.beard = static_cast<assets::Beard>(std::ranges::find(assets::kBeardNames, picked) - assets::kBeardNames.begin());
			}
		);

		heading("BODY  -  LENGTHS IN METRES");
		bodyRows.clear();
		for (const ecs::BodyField& field : ecs::kBodyFields) {
			const worldview::BodyLimits	 limits = worldview::bodyLimits(figure, field);
			sitka::Ref<sitka::Component> line = keyed(field.id);
			BodyRow						 body;
			if (limits.varies()) {
				body.slider = line.addChild<sitka::Slider>({
					.id = std::format("am_figure_body_{}", field.id),
					.size = {0.0F, sitka::kAuto},
					.layout = {.flexGrow = 1.0F},
					.min = limits.least,
					.max = limits.most,
					.value = state.picks->body.*field.value,
					.onChange =
						[this, member = field.value](float value) {
							state.picks->body.*member = value;
							changed();
						},
				});
			}
			body.value = line.addChild<sitka::Text>({.size = {kValueWidth, sitka::kAuto}, .layout = kKeepHeight, .style = sitka::styles::text::body});
			bodyRows.push_back(body);
		}
		column.addChild<sitka::Button>({
			.id = "am_figure_base_body",
			.layout = {.flexShrink = 0.0F, .alignSelf = sitka::AlignItems::Start},
			.label = "Base body",
			.controlSize = sitka::ControlSize::Sm,
			.onPress =
				[this] {
					const assets::AssetDefinition* shown = figureDef(defName);
					if (shown == nullptr) {
						return;
					}
					const ecs::Body base = worldview::openingPicks(*shown->figure).body;
					for (size_t index = 0; index < bodyRows.size(); ++index) {
						const float value = base.*ecs::kBodyFields[index].value;
						state.picks->body.*ecs::kBodyFields[index].value = value;
						if (sitka::Slider* slider = bodyRows[index].slider.get()) {
							slider->setValue(value);
						}
					}
					changed();
				},
		});

		heading("FIGURE");
		const auto value = [&keyed](const char* key, const char* id, std::string text = {}) {
			return keyed(key).addChild<sitka::Text>(
				{.id = id,
				 .layout = {.flexShrink = 1.0F},
				 .style = sitka::styles::text::body,
				 .text = std::move(text),
				 .wrap = true,
				 .overflowWrap = sitka::OverflowWrap::Anywhere}
			);
		};
		if (!def.label.empty()) {
			value("label", "am_figure_label", def.label);
		}
		item = value("shown with", "am_figure_item");
		pace = value("clip", "am_figure_pace");
		level = value("level", "am_figure_level_fact");
		triangles = value("triangles", "am_figure_triangles");
		vertices = value("vertices", "am_figure_vertices");
		slices = value("depth slices", "am_figure_slices");
		orderLoops = value("order loops", "am_figure_order_loops");
	}

	void FigurePreview::changed() {
		const assets::AssetDefinition* def = figureDef(defName);
		if (def == nullptr) {
			return;
		}
		const assets::FigureDef& figure = *def->figure;
		const assets::ClipDef&	 clip = *figure.clip(state.picks->clip);
		if (sitka::Select* picker = posture.get()) {
			picker->setEnabled(!clip.lying); // a lying figure takes none
		}
		setText(turnValue, turnText(state.picks->turnRadians));
		for (size_t index = 0; index < bodyRows.size(); ++index) {
			const ecs::BodyField& field = ecs::kBodyFields[index];
			setText(bodyRows[index].value, numberText(worldview::bodyLimits(figure, field), state.picks->body.*field.value));
		}
		const std::optional<worldview::StageItem> with = worldview::stageItem(clip);
		std::string								  name = "nothing";
		if (with.has_value()) {
			name = with->def->label.empty() ? with->def->defName : with->def->label;
			name += with->use == worldview::StageItem::Use::Carried ? ", packaged" : "";
			name += state.picks->viewpoint == assets::Viewpoint::Front ? " (drawn in the in-game view only)" : "";
		} else if (clip.seated || clip.hands != assets::ClipHands::Free) {
			name = "nothing: no loaded item plays it";
		}
		setText(item, std::move(name));
		setText(
			pace, clip.period > 0.0F ? std::format("{:g} s a cycle", clip.period) : std::format("{:g} leg lengths a cycle", clip.stride)
		);
		const uint8_t shown = shownLevel(figure, *state.picks);
		setText(level, std::format("{:g} px/m{}", figure.detailLevels[shown], shown + 1U == figure.detailLevels.size() ? ", the finest" : ""));
		if (FigureStageView* view = stage.get()) {
			view->show(state);
		}
		if (onChange) {
			onChange(state);
		}
	}

	void FigurePreview::showCounts() {
		const FigureStageView* view = stage.get();
		if (view == nullptr) {
			return;
		}
		const worldview::FigureCounts counts = view->counts();
		if (!counts.error.empty()) {
			setText(triangles, counts.error);
			for (const sitka::Ref<sitka::Text>& row : {vertices, slices, orderLoops}) {
				setText(row, {});
			}
			return;
		}
		const char* const over = counts.wholeClip ? " at most in the clip" : "";
		setText(triangles, std::format("{}{}", counts.triangles, over));
		setText(vertices, std::format("{}{}", counts.vertices, over));
		setText(slices, counts.slices == 0 ? "one record" : std::to_string(counts.slices));
		setText(orderLoops, std::to_string(counts.orderLoops));
	}

} // namespace asset_manager
