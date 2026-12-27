#include "StorageContentsTable.h"

#include "scenes/shared/SalalUi.h"

#include <assets/AssetRegistry.h>
#include <cedar/primitives/Primitives.h>
#include <sitka/Context.h>
#include <sitka/components/Control.h>
#include <sitka/shapes/Chevron.h>

#include <algorithm>
#include <functional>
#include <optional>
#include <utility>

namespace world_sim {

	namespace {

		constexpr float kCellGap = 12.0F;
		constexpr float kCountWidth = 56.0F;
		constexpr float kScrollbarReserve = 16.0F; // so a cell never sits under the scrollbar
		constexpr float kPictureSide = 20.0F;	   // a line of the row's text, with its leading
		constexpr float kArrowSide = 10.0F;
		constexpr float kItemIndent = 16.0F; // an item's name under its category's

		sitka::Style cellText(const sitka::Theme& theme, sitka::ColorToken color = tokens::color::text) {
			return world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = color});
		}

		// `text`, or a faint dash for none.
		void setCell(sitka::Text& cell, const sitka::Theme& theme, const std::string& text) {
			cell.setText(text.empty() ? "-" : text);
			cell.setStyle(
				text.empty() ? world_sim::text(theme, {.size = tokens::fontSize::fs2xs, .color = tokens::color::textFaint}) : cellText(theme)
			);
		}

		sitka::Ref<sitka::Text> addCell(sitka::Component& row, const sitka::Theme& theme, float width) {
			const sitka::Ref<sitka::Text> cell =
				row.addChild<sitka::Text>({.size = {width, sitka::kAuto}, .wrap = true, .overflowWrap = sitka::OverflowWrap::BreakWord});
			setCell(*cell.get(), theme, {});
			return cell;
		}

		sitka::Layout rowLayout(sitka::Edges padding) {
			return {.display = sitka::Display::Flex, .gap = kCellGap, .padding = padding, .alignItems = sitka::AlignItems::Center};
		}

		// A line's cells after Count, one for each column shown, which come and go in place.
		class ColumnCells : public sitka::Component {
		  public:
			struct Args {
				UI_COMMON_ARGS
			};

			// `row` is null for a category's line, all dashes.
			void show(const std::vector<ContentsColumn>& columns, const ContentsRow* row) {
				setVisible(!columns.empty()); // with none it would still take a gap
				const sitka::Theme& theme = getContext()->getTheme();
				const auto			fill = [&](sitka::Component& cell, const ContentsColumn& column) {
					 setCell(static_cast<sitka::Text&>(cell), theme, row != nullptr ? row->*column.cell : std::string{});
				};
				reconcileChildren(
					columns,
					[](const ContentsColumn& column) { return std::string(column.heading); },
					[&](const ContentsColumn& column) -> sitka::Ref<sitka::Component> {
						const sitka::Ref<sitka::Text> cell = addCell(*this, theme, column.width);
						fill(*cell.get(), column);
						return cell;
					},
					fill
				);
			}

			[[nodiscard]] const char* typeName() const override { return "ColumnCells"; }

		  protected:
			void onMount() override { setLayout(rowLayout({})); }
		};

		class GarmentPictureBox : public sitka::Component {
		  public:
			struct Args {
				UI_COMMON_ARGS
				std::string		 garment;
				std::string		 material;
				GarmentPictures* pictures = nullptr;
			};

			explicit GarmentPictureBox(const Args& args)
				: garment(args.garment),
				  material(args.material),
				  pictures(args.pictures) {}

			[[nodiscard]] const char* typeName() const override { return "GarmentPictureBox"; }

		  protected:
			void render() override {
				if (const std::optional<cedar::Rect>& visible = getClip(); visible && !visible->intersects(screenBounds())) {
					return; // scrolled out of sight, so not built until it is scrolled to
				}
				int framebufferWidth = 0;
				int framebufferHeight = 0;
				int windowWidth = 0;
				int windowHeight = 0;
				cedar::Primitives::getViewport(framebufferWidth, framebufferHeight);
				cedar::Primitives::getLogicalViewport(windowWidth, windowHeight);
				const float devicePixels = windowWidth > 0 ? static_cast<float>(framebufferWidth) / static_cast<float>(windowWidth) : 1.0F;
				const cedar::TessellatedMesh& picture = pictures->picture(
					assets::AssetRegistry::Get(), garment, material, kPictureSide, getContext()->getScale() * std::max(devicePixels, 1.0F)
				);
				if (picture.indices.empty()) {
					return;
				}
				const cedar::Color* colors = picture.hasColors() ? picture.colors.data() : nullptr;
				if (colors != nullptr && opacity() < 1.0F) {
					faded = picture.colors;
					for (cedar::Color& color : faded) {
						color.a *= opacity();
					}
					colors = faded.data();
				}
				cedar::Primitives::drawTriangles({
					.vertices = picture.vertices.data(),
					.indices = picture.indices.data(),
					.vertexCount = picture.vertices.size(),
					.indexCount = picture.indices.size(),
					.colors = colors,
					.key = drawKey(),
				});
			}

		  private:
			std::string				  garment;
			std::string				  material;
			GarmentPictures*		  pictures;
			std::vector<cedar::Color> faded;
		};

		class CategoryLine : public sitka::Control {
		  public:
			struct Args {
				UI_COMMON_ARGS
				std::string			  label;
				std::function<void()> onPress;
			};

			explicit CategoryLine(const Args& args)
				: label(args.label),
				  onPress(args.onPress) {}

			void show(const std::vector<ContentsColumn>& columns, bool open) {
				arrow.get()->setPointing(open ? sitka::Chevron::Pointing::Down : sitka::Chevron::Pointing::Right);
				cells.get()->show(columns, nullptr);
			}

			[[nodiscard]] const char*	 typeName() const override { return "CategoryLine"; }
			[[nodiscard]] sitka::StyleId themeStyle() const override { return sitka::styles::listRow.theme; }

		  protected:
			void onMount() override {
				sitka::Control::onMount();
				const sitka::Theme& theme = getContext()->getTheme();
				setSize({getSizeSpec().width, sitka::sizeMetrics(theme, sitka::ControlSize::Sm).controlHeight});
				setLayout(rowLayout({}));
				const sitka::Ref<sitka::Component> item = addChild<sitka::Component>(
					{.size = {0.0F, sitka::kAuto},
					 .layout = {
						 .display = sitka::Display::Flex,
						 .gap = kItemIndent - kArrowSide,
						 .alignItems = sitka::AlignItems::Center,
						 .flexGrow = 1.0F
					 }}
				);
				arrow = item.addChild<sitka::Component>({.size = {kArrowSide, kArrowSide}}).addChild<sitka::Chevron>({});
				item.addChild<sitka::Text>({.style = cellText(theme, tokens::color::textBright), .text = label});
				addCell(*this, theme, kCountWidth);
				cells = addChild<ColumnCells>({});
			}

			void activate() override { onPress(); }

		  private:
			std::string				   label;
			std::function<void()>	   onPress;
			sitka::Ref<sitka::Chevron> arrow;
			sitka::Ref<ColumnCells>	   cells;
		};

		class ItemLine : public sitka::Component {
		  public:
			struct Args {
				UI_COMMON_ARGS
				ContentsRow		 row;
				GarmentPictures* pictures = nullptr;
			};

			explicit ItemLine(const Args& args)
				: row(args.row),
				  pictures(args.pictures) {}

			void show(const std::vector<ContentsColumn>& columns, const ContentsRow& shown) {
				setCell(*count.get(), getContext()->getTheme(), std::to_string(shown.count));
				cells.get()->show(columns, &shown);
			}

			[[nodiscard]] const char* typeName() const override { return "ItemLine"; }

		  protected:
			void onMount() override {
				const sitka::Theme& theme = getContext()->getTheme();
				setMinSize({sitka::kAuto, sitka::sizeMetrics(theme, sitka::ControlSize::Sm).controlHeight});
				setLayout(rowLayout({0.0F, 0.0F, 0.0F, kItemIndent}));
				const sitka::Ref<sitka::Component> item = addChild<sitka::Component>(
					{.size = {0.0F, sitka::kAuto},
					 .layout = {
						 .display = sitka::Display::Flex,
						 .gap = theme.get(tokens::spacing::space2),
						 .alignItems = sitka::AlignItems::Center,
						 .flexGrow = 1.0F
					 }}
				);
				if (row.isGarment) {
					item.addChild<GarmentPictureBox>(
						{.size = {kPictureSide, kPictureSide},
						 .garment = row.key.defName,
						 .material = row.key.material,
						 .pictures = pictures}
					);
				}
				item.addChild<sitka::Text>(
					{.size = {0.0F, sitka::kAuto},
					 .layout = {.flexGrow = 1.0F},
					 .style = cellText(theme),
					 .text = row.label,
					 .wrap = true,
					 .overflowWrap = sitka::OverflowWrap::BreakWord}
				);
				count = addCell(*this, theme, kCountWidth);
				cells = addChild<ColumnCells>({});
			}

		  private:
			ContentsRow				row;
			GarmentPictures*		pictures;
			sitka::Ref<sitka::Text> count;
			sitka::Ref<ColumnCells> cells;
		};

		// The line of a garment or a tool, which a press opens.
		class OpeningLine : public sitka::Control {
		  public:
			struct Args {
				UI_COMMON_ARGS
				ItemLine::Args							line;
				std::function<void(ecs::EntityID item)> onOpen;
			};

			explicit OpeningLine(const Args& args)
				: lineArgs(args.line),
				  opens(args.line.row.opens),
				  onOpen(args.onOpen) {}

			void show(const std::vector<ContentsColumn>& columns, const ContentsRow& shown) {
				opens = shown.opens;
				line.get()->show(columns, shown);
			}

			[[nodiscard]] const char*	 typeName() const override { return "OpeningLine"; }
			[[nodiscard]] sitka::StyleId themeStyle() const override { return sitka::styles::listRow.theme; }

		  protected:
			void onMount() override {
				sitka::Control::onMount();
				setLayout({.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column});
				line = addChild<ItemLine>(lineArgs);
			}

			void activate() override {
				if (onOpen) {
					onOpen(opens);
				}
			}

		  private:
			ItemLine::Args							lineArgs;
			ecs::EntityID							opens;
			std::function<void(ecs::EntityID item)> onOpen;
			sitka::Ref<ItemLine>					line;
		};

		// A category's line, or one of its rows when `row` is set.
		struct Line {
			std::string			 key;
			assets::ItemCategory category = assets::ItemCategory::None;
			const ContentsRow*	 row = nullptr;
		};

		std::string categoryId(assets::ItemCategory category) {
			return std::string("contents_category_") + assets::itemCategoryName(category);
		}

		std::string rowId(const ContentsKey& key) {
			return "contents_row_" + key.defName + "_" + key.material + "_" + std::to_string(key.owner);
		}

	} // namespace

	void StorageContentsTable::onMount() {
		sitka::Component::onMount();
		const sitka::Theme& theme = getContext()->getTheme();
		sitka::Layout		column = getLayout();
		column.display = sitka::Display::Flex;
		column.flexDirection = sitka::FlexDirection::Column;
		column.gap = theme.get(tokens::spacing::space1);
		setLayout(column);
		empty = addChild<sitka::Text>({.id = "contents_empty", .style = cellText(theme, tokens::color::textDim), .text = "Empty"});
		headings = addChild<sitka::Component>({.id = "contents_headings", .layout = rowLayout({0.0F, kScrollbarReserve, 0.0F, 0.0F})});
		rows = addChild<sitka::Component>({
			.id = "contents_rows",
			.size = {sitka::kAuto, 0.0F},
			.layout =
				{.display = sitka::Display::Flex,
				 .flexDirection = sitka::FlexDirection::Column,
				 .padding = {0.0F, kScrollbarReserve, 0.0F, 0.0F},
				 .flexGrow = 1.0F},
			.overflow = sitka::Overflow::Scroll,
			.pointerEvents = sitka::PointerEvents::Auto, // for the wheel between what is in it
		});
	}

	void StorageContentsTable::show() {
		const std::vector<ContentsColumn> columns = contents->columns();
		empty.get()->setVisible(contents->categories().empty());
		headings.get()->setVisible(!contents->categories().empty());
		showHeadings(columns);

		std::vector<Line> lines;
		for (const ContentsCategory& category : contents->categories()) {
			lines.push_back({.key = categoryId(category.category), .category = category.category});
			if (closed.contains(category.category)) {
				continue;
			}
			for (const ContentsRow& row : category.rows) {
				// Pressed or not, a line is one class or the other for good.
				const char* const kind = row.opens != ecs::kInvalidEntity ? "|opens" : "";
				lines.push_back({.key = rowId(row.key) + kind, .category = category.category, .row = &row});
			}
		}
		sitka::Component& list = *rows.get();
		list.reconcileChildren(
			lines,
			[](const Line& line) { return line.key; },
			[&](const Line& line) -> sitka::Ref<sitka::Component> {
				if (line.row != nullptr) {
					const std::string id = rowId(line.row->key);
					if (line.row->opens != ecs::kInvalidEntity) {
						const sitka::Ref<OpeningLine> made =
							list.addChild<OpeningLine>({.id = id, .line = {.row = *line.row, .pictures = pictures}, .onOpen = onOpenItem});
						made.get()->show(columns, *line.row);
						return made;
					}
					const sitka::Ref<ItemLine> made = list.addChild<ItemLine>({.id = id, .row = *line.row, .pictures = pictures});
					made.get()->show(columns, *line.row);
					return made;
				}
				sitka::Ref<CategoryLine> made = list.addChild<CategoryLine>({
					.id = categoryId(line.category),
					.label = assets::itemCategoryLabel(line.category),
					.onPress = [this, category = line.category] { toggle(category); },
				});
				made.get()->show(columns, !closed.contains(line.category));
				return made;
			},
			[&](sitka::Component& child, const Line& line) {
				if (line.row != nullptr && line.row->opens != ecs::kInvalidEntity) {
					static_cast<OpeningLine&>(child).show(columns, *line.row);
				} else if (line.row != nullptr) {
					static_cast<ItemLine&>(child).show(columns, *line.row);
				} else {
					static_cast<CategoryLine&>(child).show(columns, !closed.contains(line.category));
				}
			}
		);
	}

	void StorageContentsTable::showHeadings(const std::vector<ContentsColumn>& columns) {
		std::vector<std::string> wanted{"Item", "Count"};
		for (const ContentsColumn& column : columns) {
			wanted.emplace_back(column.heading);
		}
		if (wanted == headed) {
			return;
		}
		headed = std::move(wanted);
		const sitka::Style heading =
			world_sim::text(getContext()->getTheme(), {.size = tokens::fontSize::fsXs, .color = tokens::color::textDim});
		headings.get()->reconcileChildren(
			headed,
			[](const std::string& name) { return name; },
			[&](const std::string& name) -> sitka::Ref<sitka::Component> {
				const auto column = std::ranges::find(columns, name, [](const ContentsColumn& each) { return std::string(each.heading); });
				const bool isItem = name == headed.front();
				return headings.get()->addChild<sitka::Text>({
					.size =
						{isItem					   ? 0.0F
						 : column != columns.end() ? column->width
												   : kCountWidth,
						 sitka::kAuto},
					.layout = {.flexGrow = isItem ? 1.0F : 0.0F},
					.style = heading,
					.text = name,
				});
			},
			[](sitka::Component&, const std::string&) {}
		);
	}

	void StorageContentsTable::openEveryCategory() {
		closed.clear();
	}

	void StorageContentsTable::toggle(assets::ItemCategory category) {
		if (closed.erase(category) == 0) {
			closed.insert(category);
		}
		show();
	}

	void StorageContentsTable::reveal(const std::string& defName) {
		for (const ContentsCategory& category : contents->categories()) {
			const auto row = std::ranges::find(category.rows, defName, [](const ContentsRow& each) { return each.key.defName; });
			if (row == category.rows.end()) {
				continue;
			}
			getContext()->layout(); // a row's place is known, and how far the list scrolls
			for (const sitka::ComponentId id : rows.get()->getChildren()) {
				if (const sitka::Component* line = getContext()->find(id); line->getId() == rowId(row->key)) {
					rows.get()->scrollTo({0.0F, line->getBounds().y});
				}
			}
			return;
		}
	}

} // namespace world_sim
