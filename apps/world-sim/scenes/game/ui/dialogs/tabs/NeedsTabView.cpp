#include "NeedsTabView.h"
#include "MeterDraw.h"

#include <sitka/Context.h>

#include <algorithm>
#include <string>

namespace world_sim {

	namespace {

		constexpr float kColumnGap = 24.0F;
		constexpr float kRowGap = 14.0F;
		constexpr float kSectionGap = 12.0F;
		constexpr float kComfortOpacity = 0.7F;
		constexpr float kAilmentsHeight = 58.0F;

		sitka::Style amountText(const sitka::Theme& theme) {
			return world_sim::text(theme, {.family = sitka::tokens::font::family::mono, .size = tokens::fontSize::fsSm, .color = tokens::color::text});
		}

		struct BreakdownRowText {
			std::string label;
			std::string left;
			std::string amount;
		};

		BreakdownRowText rowText(const MoodNeedRow& row) {
			return {.label = row.label, .amount = row.amount};
		}

		BreakdownRowText rowText(const MoodThoughtRow& row) {
			return {.label = row.label, .left = row.left, .amount = row.amount};
		}

		// A label, or a label over its time left, with the amount at the right.
		class BreakdownRow : public sitka::Component {
		  public:
			struct Args {
				UI_COMMON_ARGS
				BreakdownRowText row;
			};

			explicit BreakdownRow(const Args& args)
				: row(args.row) {}

			void setRow(const BreakdownRowText& newRow) {
				row = newRow;
				show();
			}

			[[nodiscard]] const char* typeName() const override { return "MoodBreakdownRow"; }

		  protected:
			void onMount() override {
				const sitka::Theme& theme = getContext()->getTheme();
				sitka::Layout		 layout = getLayout();
				layout.display = sitka::Display::Flex;
				layout.gap = theme.get(tokens::spacing::space2);
				layout.alignItems = sitka::AlignItems::Start;
				setLayout(layout);
				sitka::Ref<sitka::Component> words = addChild<sitka::Component>({
					.size = {0.0F, sitka::kAuto},
					.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .flexGrow = 1.0F},
				});
				label = words.addChild<sitka::Text>({.style = tabs::labelText(theme), .wrap = true});
				left = words.addChild<sitka::Text>({.style = tabs::smallText(theme), .wrap = true});
				amount = addChild<sitka::Text>({.layout = {.flexShrink = 0.0F}, .style = amountText(theme)});
				show();
			}

		  private:
			void show() {
				label.get()->setText(row.label);
				left.get()->setVisible(!row.left.empty());
				left.get()->setText(row.left);
				amount.get()->setText(row.amount);
			}

			BreakdownRowText  row;
			sitka::Ref<sitka::Text> label;
			sitka::Ref<sitka::Text> left;
			sitka::Ref<sitka::Text> amount;
		};

		sitka::Ref<sitka::Component> column(sitka::Component& parent, float gap) {
			return parent.addChild<sitka::Component>({
				.size = {0.0F, sitka::kAuto},
				.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = gap, .flexGrow = 1.0F},
			});
		}

	} // namespace

	void NeedsTabView::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		sitka::Layout		 layout = getLayout();
		layout.display = sitka::Display::Flex;
		layout.flexDirection = sitka::FlexDirection::Column;
		layout.gap = theme.get(tokens::spacing::space2);
		setLayout(layout);

		moodMeter = addChild<sitka::ProgressBar>({.label = "Mood", .controlSize = sitka::ControlSize::Sm});
		addChild<sitka::Text>({
			.margin = {0.0F, 0.0F, theme.get(tokens::spacing::space1), 0.0F},
			.style = world_sim::text(theme, {.size = tokens::fontSize::fsXs, .color = tokens::color::textFaint}),
			.text = "Mood eases toward a target made of the needs below and the thoughts this colonist holds.",
			.wrap = true,
		});

		sitka::Ref<sitka::Component> columns =
			addChild<sitka::Component>({.layout = {.display = sitka::Display::Flex, .gap = kColumnGap, .alignItems = sitka::AlignItems::Start}});
		// Its groups are built at the first update, which says which needs the colonist acts on.
		needColumn = column(*columns.get(), kRowGap);

		sitka::Ref<sitka::Component> right = column(*columns.get(), theme.get(tokens::spacing::space2));
		right.addChild<tabs::KickerDivider>({.label = "Mood breakdown"});
		const sitka::Style label = tabs::labelText(theme);
		const auto		sumRow = [&](const char* id, const char* name) {
			 sitka::Ref<sitka::Component> row = right.addChild<sitka::Component>(
				 {.id = id, .layout = {.display = sitka::Display::Flex, .gap = theme.get(tokens::spacing::space2)}}
			 );
			 row.addChild<sitka::Text>({.layout = {.flexGrow = 1.0F}, .style = label, .text = name});
			 return row.addChild<sitka::Text>({.layout = {.flexShrink = 0.0F}, .style = amountText(theme)});
		};
		needRows = right.addChild<sitka::Component>({
			.id = "mood_breakdown_needs",
			.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = theme.get(tokens::spacing::space2)},
		});
		needsFloor = right.addChild<sitka::Text>({
			.id = "mood_breakdown_needs_floor",
			.visible = false,
			.style = tabs::smallText(theme),
			.text = "Needs take mood to 0 at most",
			.wrap = true,
		});
		thoughtRows = right.addChild<sitka::Component>({
			.id = "mood_breakdown_thoughts",
			.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = theme.get(tokens::spacing::space2)},
		});
		noThoughts = right.addChild<sitka::Text>({
			.id = "mood_breakdown_no_thoughts",
			.style = tabs::smallText(theme),
			.text = "No thought is moving this colonist's mood.",
			.wrap = true,
		});
		moodTarget = sumRow("mood_breakdown_target", "Target");
		clampedNote = right.addChild<sitka::Text>({.id = "mood_breakdown_clamped", .visible = false, .style = tabs::smallText(theme), .wrap = true});
		right.addChild<tabs::KickerDivider>({.margin = {kSectionGap, 0.0F, 0.0F, 0.0F}, .label = "Body & ailments"});
		right.addChild<tabs::EmptyState>({
			.minSize = {sitka::kAuto, kAilmentsHeight},
			.title = "No injuries or ailments",
			.subtitle = "Wounds, illness, and treatment arrive with the medical update.",
		});
	}

	void NeedsTabView::update(const NeedsData& data) {
		sitka::ProgressBar* mood = moodMeter.get();
		if (mood == nullptr) {
			return;
		}
		const sitka::Tone moodTone = data.mood < 25.0F ? sitka::Tone::Danger : (data.mood < 50.0F ? sitka::Tone::Warning : sitka::Tone::Positive);
		mood->setValue(data.mood / 100.0F);
		mood->setTone(moodTone);
		// An ASCII separator: the font atlas has no middot.
		mood->setValueText(std::to_string(static_cast<int>(data.mood)) + "% - " + (data.moodLabel.empty() ? "Mood" : data.moodLabel));

		showNeedGroups(data.needs);
		for (std::size_t slot = 0; slot < data.needs.size(); ++slot) {
			const NeedRow&	 need = data.needs[slot];
			sitka::ProgressBar* meter = needMeters[slot].get();
			const sitka::Tone	 tone = need.isCritical ? sitka::Tone::Danger : (need.needsAttention ? sitka::Tone::Warning : sitka::Tone::Positive);
			meter->setValue(need.value / 100.0F);
			meter->setTone(tone);
			meter->setValueText(std::to_string(static_cast<int>(need.value)) + "%");
		}
		if (!breakdownShown || data.moodBreakdown != shownBreakdown) {
			showBreakdown(data.moodBreakdown);
		}
	}

	void NeedsTabView::showNeedGroups(const std::vector<NeedRow>& needs) {
		NeedGroups groups;
		for (const NeedRow& need : needs) {
			groups.emplace_back(need.label, need.actedOn);
		}
		if (shownGroups == groups) {
			return;
		}
		shownGroups = std::move(groups);
		const sitka::Theme& theme = getContext()->getTheme();
		sitka::Component&	 parent = *needColumn.get();
		if (needList.get() != nullptr) {
			parent.removeChild(needList);
		}
		needList = parent.addChild<sitka::Component>(
			{.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = kRowGap, .flexGrow = 1.0F}}
		);
		needMeters.assign(needs.size(), {});
		const auto addMeter = [&](std::size_t slot) {
			needMeters[slot] = needList.addChild<sitka::ProgressBar>({
				.style = {.opacity = needs[slot].actedOn ? 1.0F : kComfortOpacity},
				.label = needs[slot].label,
				.controlSize = sitka::ControlSize::Sm,
			});
		};
		needList.addChild<tabs::KickerDivider>({.label = "Needs"});
		for (std::size_t slot = 0; slot < needs.size(); ++slot) {
			if (needs[slot].actedOn) {
				addMeter(slot);
			}
		}
		if (std::ranges::all_of(needs, &NeedRow::actedOn)) {
			return;
		}
		needList.addChild<tabs::KickerDivider>({.margin = {kSectionGap, 0.0F, 0.0F, 0.0F}, .label = "Comfort"});
		for (std::size_t slot = 0; slot < needs.size(); ++slot) {
			if (!needs[slot].actedOn) {
				addMeter(slot);
			}
		}
		needList.addChild<sitka::Text>({
			.style = world_sim::text(theme, {.size = tokens::fontSize::fs2xs, .color = tokens::color::textFaint}),
			.text = "Comfort needs are tracked, but colonists don't act on them.",
			.wrap = true,
		});
	}

	void NeedsTabView::showBreakdown(const MoodBreakdown& breakdown) {
		breakdownShown = true;
		shownBreakdown = breakdown;
		moodTarget.get()->setText(breakdown.target);
		clampedNote.get()->setVisible(!breakdown.clampedFrom.empty());
		clampedNote.get()->setText("Clamped: the parts add to " + breakdown.clampedFrom);
		noThoughts.get()->setVisible(breakdown.thoughts.empty());
		thoughtRows.get()->setVisible(!breakdown.thoughts.empty());
		needRows.get()->setVisible(!breakdown.needs.empty());
		needsFloor.get()->setVisible(breakdown.needsAtFloor);
		sitka::Component& needs = *needRows.get();
		needs.reconcileChildren(
			breakdown.needs,
			[](const MoodNeedRow& row) { return std::to_string(static_cast<int>(row.needSlot)); },
			[&needs](const MoodNeedRow& row) -> sitka::Ref<sitka::Component> {
				return needs.addChild<BreakdownRow>({.id = "mood_breakdown_need", .row = rowText(row)});
			},
			[](sitka::Component& shown, const MoodNeedRow& row) { static_cast<BreakdownRow&>(shown).setRow(rowText(row)); }
		);
		sitka::Component& rows = *thoughtRows.get();
		rows.reconcileChildren(
			breakdown.thoughts,
			[](const MoodThoughtRow& row) { return std::to_string(row.id); },
			[&rows](const MoodThoughtRow& row) -> sitka::Ref<sitka::Component> {
				return rows.addChild<BreakdownRow>({.id = "mood_breakdown_row", .row = rowText(row)});
			},
			[](sitka::Component& shown, const MoodThoughtRow& row) { static_cast<BreakdownRow&>(shown).setRow(rowText(row)); }
		);
	}

} // namespace world_sim
