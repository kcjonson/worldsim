#include "BioTabView.h"
#include "MeterDraw.h"

#include <sitka/Context.h>

#include <string>

namespace world_sim {

	namespace {
		constexpr float kRowGap = 10.0F;

		// A tendency's name, with how often he picked it lately at the right (the font atlas has no middot to join them).
		class TendencyRow : public sitka::Component {
		  public:
			struct Args {
				UI_COMMON_ARGS
				TendencyLine line;
			};

			explicit TendencyRow(const Args& args)
				: line(args.line) {}

			void setLine(const TendencyLine& newLine) {
				line = newLine;
				show();
			}

			[[nodiscard]] const char* typeName() const override { return "TendencyRow"; }

		  protected:
			void onMount() override {
				const sitka::Theme& theme = getContext()->getTheme();
				sitka::Layout		 row = getLayout();
				row.display = sitka::Display::Flex;
				row.gap = theme.get(tokens::spacing::space2);
				row.alignItems = sitka::AlignItems::Center;
				setLayout(row);
				name = addChild<sitka::Text>({.layout = {.flexGrow = 1.0F}, .style = tabs::labelText(theme)});
				earned = addChild<sitka::Text>({.layout = {.flexShrink = 0.0F}, .style = tabs::mutedText(theme)});
				show();
			}

		  private:
			void show() {
				name.get()->setText(line.name);
				earned.get()->setVisible(!line.earned.empty());
				earned.get()->setText(line.earned);
			}

			TendencyLine			line;
			sitka::Ref<sitka::Text> name;
			sitka::Ref<sitka::Text> earned;
		};
	} // namespace

	void BioTabView::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		sitka::Layout		 column = getLayout();
		column.display = sitka::Display::Flex;
		column.flexDirection = sitka::FlexDirection::Column;
		column.gap = kRowGap;
		setLayout(column);
		background = addChild<sitka::Text>(
			{.style = world_sim::text(theme, {.size = tokens::fontSize::fsMd, .color = tokens::color::text}), .wrap = true}
		);
		addChild<tabs::KickerDivider>({.label = "Traits"});
		traits = addChild<sitka::Text>(
			{.style = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::textDim}), .wrap = true}
		);
		addChild<tabs::KickerDivider>({.label = "Tendencies"});
		noTendencies = addChild<sitka::Text>({.id = "bio_no_tendencies", .style = tabs::mutedText(theme), .text = "None"});
		tendencyRows = addChild<sitka::Component>({
			.id = "bio_tendencies",
			.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = theme.get(tokens::spacing::space2)},
		});
		currently = addChild<sitka::Text>({.style = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::accent})});
		update({});
	}

	void BioTabView::update(const BioData& data) {
		if (background.get() == nullptr) {
			return;
		}
		background.get()->setText(data.background);
		std::string traitsLine;
		for (const std::string& trait : data.traits) {
			traitsLine += traitsLine.empty() ? trait : ", " + trait;
		}
		traits.get()->setText(traitsLine.empty() ? "None" : traitsLine);
		noTendencies.get()->setVisible(data.tendencies.empty());
		tendencyRows.get()->setVisible(!data.tendencies.empty());
		sitka::Component& rows = *tendencyRows.get();
		rows.reconcileChildren(
			data.tendencies,
			[](const TendencyLine& line) { return line.name; },
			[&rows](const TendencyLine& line) -> sitka::Ref<sitka::Component> { return rows.addChild<TendencyRow>({.id = "bio_tendency", .line = line}); },
			[](sitka::Component& shown, const TendencyLine& line) { static_cast<TendencyRow&>(shown).setLine(line); }
		);
		currently.get()->setText("Currently: " + (data.currentTask.empty() ? std::string("Idle") : data.currentTask));
	}

} // namespace world_sim
