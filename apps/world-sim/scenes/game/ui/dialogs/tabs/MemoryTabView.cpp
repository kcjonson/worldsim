#include "MemoryTabView.h"
#include "TabStyles.h"

#include <sitka/Context.h>
#include <sitka/components/Badge.h>

#include <algorithm>
#include <array>
#include <string>

namespace world_sim {

	namespace {

		constexpr std::size_t kMaxRowsPerCategory = 3;
		constexpr float		  kColumnGap = 24.0F;
		constexpr float		  kSummaryGap = 24.0F;
		constexpr float		  kMetricWidth = 140.0F;
		constexpr float		  kCategoryGap = 16.0F;
		constexpr float		  kRowHeight = 16.0F;
		constexpr float		  kHeadGap = 6.0F;

		sitka::Tone categoryTone(const MemoryCategory& category) {
			if (category.count == 0) {
				return sitka::Tone::Default;
			}
			return category.name == "Threats" ? sitka::Tone::Danger : sitka::Tone::Info;
		}

		// One category: its name and count badge, then up to three entities with their positions, a
		// "+N more" line past those, or "None sighted".
		class CategoryBlock : public sitka::Component {
		  public:
			struct Args {
				UI_COMMON_ARGS
			};

			[[nodiscard]] const char* typeName() const override { return "MemoryCategory"; }

			void setCategory(const MemoryCategory& category) {
				name.get()->setText(category.name);
				badge.get()->setLabel(std::to_string(category.count));
				badge.get()->setTone(categoryTone(category));
				const std::size_t shown = std::min(category.entities.size(), kMaxRowsPerCategory);
				for (std::size_t i = 0; i < kMaxRowsPerCategory; ++i) {
					rows[i].get()->setVisible(i < shown);
					if (i < shown) {
						const MemoryEntity& entity = category.entities[i];
						entityNames[i].get()->setText(entity.name);
						entityPositions[i].get()->setText(
							"(" + std::to_string(static_cast<int>(entity.x)) + ", " + std::to_string(static_cast<int>(entity.y)) + ")"
						);
					}
				}
				const bool truncated = !category.entities.empty() && category.count > shown;
				more.get()->setVisible(truncated);
				if (truncated) {
					more.get()->setText("+" + std::to_string(category.count - shown) + " more");
				}
				none.get()->setVisible(category.entities.empty());
			}

		  protected:
			void onMount() override {
				const sitka::Theme& theme = getContext()->getTheme();
				sitka::Layout		 column = getLayout();
				column.display = sitka::Display::Flex;
				column.flexDirection = sitka::FlexDirection::Column;
				setLayout(column);
				sitka::Ref<sitka::Component> head = addChild<sitka::Component>({
					.margin = {0.0F, 0.0F, kHeadGap, 0.0F},
					.layout = {.display = sitka::Display::Flex, .alignItems = sitka::AlignItems::Center},
				});
				name = head.addChild<sitka::Text>(
					{.layout = {.flexGrow = 1.0F},
					 .style = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::textBright})}
				);
				badge = head.addChild<sitka::Badge>({});
				const sitka::Style entityStyle = world_sim::text(theme, {.size = tokens::fontSize::fsXs, .color = tokens::color::text});
				const sitka::Style positionStyle = world_sim::text(
					theme, {.family = sitka::tokens::font::family::mono, .size = tokens::fontSize::fs2xs, .color = tokens::color::dataBright}
				);
				for (std::size_t i = 0; i < kMaxRowsPerCategory; ++i) {
					rows[i] = addChild<sitka::Component>({
						.id = "memory_row",
						.size = {sitka::kAuto, kRowHeight},
						.layout = {.display = sitka::Display::Flex, .alignItems = sitka::AlignItems::Center},
					});
					entityNames[i] = rows[i].addChild<sitka::Text>({.layout = {.flexGrow = 1.0F}, .style = entityStyle});
					entityPositions[i] = rows[i].addChild<sitka::Text>({.style = positionStyle});
				}
				const sitka::Style faint = world_sim::text(theme, {.size = tokens::fontSize::fs2xs, .color = tokens::color::textFaint});
				more = addChild<sitka::Text>({.size = {sitka::kAuto, kRowHeight}, .style = faint});
				none = addChild<sitka::Text>(
					{.style = world_sim::text(theme, {.size = tokens::fontSize::fsXs, .color = tokens::color::textFaint}),
					 .text = "None sighted"}
				);
			}

		  private:
			sitka::Ref<sitka::Text>										name;
			sitka::Ref<sitka::Badge>										badge;
			std::array<sitka::Ref<sitka::Component>, kMaxRowsPerCategory> rows;
			std::array<sitka::Ref<sitka::Text>, kMaxRowsPerCategory>		entityNames;
			std::array<sitka::Ref<sitka::Text>, kMaxRowsPerCategory>		entityPositions;
			sitka::Ref<sitka::Text>										more;
			sitka::Ref<sitka::Text>										none;
		};

		sitka::Ref<sitka::Text> addMetric(sitka::Component& row, const sitka::Theme& theme, const std::string& label) {
			sitka::Ref<sitka::Component> metric = row.addChild<sitka::Component>({
				.size = {kMetricWidth, sitka::kAuto},
				.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = 2.0F},
			});
			sitka::Ref<sitka::Text>	   value = metric.addChild<sitka::Text>(
				 {.style = world_sim::text(
					  theme,
					  {.family = sitka::tokens::font::family::display, .size = tokens::fontSize::fsXl, .color = tokens::color::textBright}
				  )}
			 );
			metric.addChild<sitka::Text>(
				{.style = world_sim::text(theme, {.size = tokens::fontSize::fs2xs, .color = tokens::color::textDim}), .text = label}
			);
			return value;
		}

		void showColumn(sitka::Component& column, const std::vector<const MemoryCategory*>& categories) {
			column.reconcileChildren(
				categories,
				[](const MemoryCategory* category) { return category->name; },
				[&column](const MemoryCategory* category) -> sitka::Ref<sitka::Component> {
					sitka::Ref<CategoryBlock> block = column.addChild<CategoryBlock>({});
					block.get()->setCategory(*category);
					return block;
				},
				[](sitka::Component& block, const MemoryCategory* category) { static_cast<CategoryBlock&>(block).setCategory(*category); }
			);
		}

	} // namespace

	void MemoryTabView::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		sitka::Layout		 layout = getLayout();
		layout.display = sitka::Display::Flex;
		layout.flexDirection = sitka::FlexDirection::Column;
		layout.gap = kSummaryGap;
		setLayout(layout);

		sitka::Ref<sitka::Component> summary = addChild<sitka::Component>({.layout = {.display = sitka::Display::Flex}});
		knownValue = addMetric(*summary.get(), theme, "Locations known");
		sightValue = addMetric(*summary.get(), theme, "Sight range");

		sitka::Ref<sitka::Component> grid =
			addChild<sitka::Component>({.layout = {.display = sitka::Display::Flex, .gap = kColumnGap, .alignItems = sitka::AlignItems::Start}});
		const sitka::Component::Args columnArgs{
			.size = {0.0F, sitka::kAuto},
			.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = kCategoryGap, .flexGrow = 1.0F},
		};
		leftColumn = grid.addChild<sitka::Component>(columnArgs);
		rightColumn = grid.addChild<sitka::Component>(columnArgs);
		update({});
	}

	void MemoryTabView::update(const MemoryData& data) {
		if (knownValue.get() == nullptr) {
			return;
		}
		knownValue.get()->setText(std::to_string(data.totalKnown));
		sightValue.get()->setText(std::to_string(static_cast<int>(data.sightRadius)) + "m");
		// Alternating, left first, as the prototype's two-column grid fills.
		std::vector<const MemoryCategory*> left;
		std::vector<const MemoryCategory*> right;
		for (std::size_t i = 0; i < data.categories.size(); ++i) {
			(i % 2 == 0 ? left : right).push_back(&data.categories[i]);
		}
		showColumn(*leftColumn.get(), left);
		showColumn(*rightColumn.get(), right);
	}

} // namespace world_sim
