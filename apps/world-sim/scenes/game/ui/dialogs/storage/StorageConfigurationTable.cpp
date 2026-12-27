#include "StorageConfigurationTable.h"

#include "StorageTableParts.h"

#include "scenes/game/ui/components/FoldControl.h"
#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <sitka/components/Select.h>
#include <sitka/components/TextInput.h>
#include <sitka/components/Tooltip.h>
#include <sitka/shapes/Icon.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace world_sim {

	using namespace storage_table;

	namespace {

		constexpr float		  kTickSide = 16.0F; // sitka::Checkbox's box
		constexpr float		  kIconSide = 16.0F;
		constexpr float		  kCurrentWidth = 112.0F; // "9999 +999" and the icon
		constexpr float		  kPriorityWidth = 104.0F;
		constexpr float		  kAmountWidth = 88.0F; // "No limit"
		constexpr std::size_t kAmountDigits = 6;

		constexpr std::array kPriorities{
			ecs::StoragePriority::Critical,
			ecs::StoragePriority::High,
			ecs::StoragePriority::Medium,
			ecs::StoragePriority::Low
		};

		using Edit = StorageConfigurationTable::Edit;
		using EditCallback = std::function<void(const Edit&)>;

		void showTick(sitka::Checkbox& tick, Taken taken) {
			if (tick.isChecked() != (taken == Taken::All)) {
				tick.setChecked(taken == Taken::All);
			}
			if (tick.isIndeterminate() != (taken == Taken::Some)) {
				tick.setIndeterminate(taken == Taken::Some);
			}
		}

		bool isDigit(char32_t character) {
			return character >= U'0' && character <= U'9';
		}

		// A whole number typed in place. It counts on Enter and on leaving the field, and Escape puts back the one before.
		class AmountField : public sitka::TextInput {
		  public:
			struct Args {
				UI_COMMON_ARGS
				std::string					  none; // what 0 reads, where it stands for no number at all
				std::function<void(uint32_t)> onSet;
			};

			explicit AmountField(const Args& args)
				: sitka::TextInput(sitka::TextInput::Args{.placeholder = args.none, .maxLength = kAmountDigits, .selectAllOnFocus = true}),
				  isNoneEmpty(!args.none.empty()),
				  onSet(args.onSet) {}

			void show(uint32_t value) {
				if (shown == value) {
					return;
				}
				const bool wasTyping = isTyping();
				shown = value;
				if (!wasTyping) {
					putBack();
				}
			}

			void take() {
				if (!isTyping()) {
					putBack();
					return;
				}
				uint32_t		   typed = 0;
				const std::string& digits = getText();
				std::from_chars(digits.data(), digits.data() + digits.size(), typed);
				const bool isNew = typed != shown;
				shown = typed;
				putBack();
				if (isNew) {
					onSet(typed);
				}
			}

			[[nodiscard]] const char* typeName() const override { return "AmountField"; }

		  protected:
			void onMount() override {
				sitka::TextInput::onMount();
				setOnBlur([this](sitka::Component& /*field*/) { take(); });
			}

			void handleKey(sitka::KeyEvent& event) override {
				using Type = sitka::KeyEvent::Type;
				const bool isEnter = event.key == sitka::Key::Enter || event.key == sitka::Key::KpEnter;
				if (event.type == Type::Down && isEnter) {
					take();
					selectAll();
					event.consume();
				} else if (event.type == Type::Cancel && isTyping()) {
					putBack();
					selectAll();
					event.consume();
				} else if (event.type == Type::Char && !isDigit(event.codepoint)) {
					event.consume();
				} else {
					const bool isPaste =
						event.type == Type::Down && event.key == sitka::Key::V && (event.mods & (sitka::ModControl | sitka::ModSuper)) != 0;
					const std::string before = getText();
					if (before == "0" && (event.type == Type::Char || isPaste)) {
						selectAll(); // or 25 put before it would be 250
					}
					sitka::TextInput::handleKey(event);
					if (isPaste) {
						keepPastedDigits(before);
					}
				}
			}

		  private:
			[[nodiscard]] std::string textOf(uint32_t value) const {
				return value == 0 && isNoneEmpty ? std::string{} : std::to_string(value);
			}
			// Against the text as the field has it, which cuts a number longer than it holds.
			[[nodiscard]] bool isTyping() const { return getText() != unedited; }

			void putBack() {
				setText(shown.has_value() ? textOf(*shown) : std::string{});
				unedited = getText();
			}

			void keepPastedDigits(const std::string& before) {
				std::string		  digits = getText();
				const std::size_t dropped =
					std::erase_if(digits, [](char character) { return !isDigit(static_cast<unsigned char>(character)); });
				if (digits.empty()) { // pasted over the whole number, with no digit in it or nothing at all
					setText(before);
					selectAll();
				} else if (dropped > 0) {
					setText(std::move(digits));
				}
			}

			bool						  isNoneEmpty;
			std::function<void(uint32_t)> onSet;
			std::optional<uint32_t>		  shown;
			std::string					  unedited; // the field's text for `shown`
		};

		// How many are there, how many more are on their way, and the problem icon, which says what is wrong under the pointer.
		class CurrentCell : public sitka::Component {
		  public:
			struct Args {
				UI_COMMON_ARGS
			};

			void show(const ConfigurationRow& row) {
				const sitka::Theme& theme = getContext()->getTheme();
				count.get()->setText(std::to_string(row.current));
				count.get()->setStyle(cellText(
					theme,
					row.isShort				   ? tokens::color::statusWarn
					: row.taken == Taken::None ? tokens::color::textDisabled
											   : tokens::color::text
				));
				onTheWay.get()->setVisible(row.onTheWay > 0);
				onTheWay.get()->setText("+" + std::to_string(row.onTheWay));
				const std::string text = problemText(row.source);
				problem.get()->setVisible(!text.empty());
				if (text != problemShown) {
					problemShown = text;
					getContext()->closeOverlay(openTooltip); // the pointer still on the icon opens the new one
					problem.get()->setTooltip([this, open = sitka::tooltip({.description = text})](sitka::Component& icon, cedar::Vec2 at) {
						openTooltip = open(icon, at);
						return openTooltip;
					});
					problem.get()->setStyle(
						{.color = theme.get(row.source.state == SourceState::NoRoom ? tokens::color::statusWarn : tokens::color::statusCrit)
						}
					);
				}
			}

			[[nodiscard]] const char* typeName() const override { return "CurrentCell"; }

		  protected:
			void onMount() override {
				const sitka::Theme& theme = getContext()->getTheme();
				setLayout(
					{.display = sitka::Display::Flex, .gap = theme.get(tokens::spacing::space15), .alignItems = sitka::AlignItems::Center}
				);
				count = addChild<sitka::Text>({});
				onTheWay = addChild<sitka::Text>({.visible = false, .style = cellText(theme, tokens::color::statusOk)});
				problem = addChild<sitka::Icon>({
					.id = getId() + "_problem",
					.visible = false,
					.size = {kIconSide, kIconSide},
					.layout = {.flexShrink = 0.0F},
					.pointerEvents = sitka::PointerEvents::Auto, // for the pointer to rest on
					.name = "alert",
				});
			}

		  private:
			std::string					 problemShown;
			sitka::Ref<sitka::Text>		 count;
			sitka::Ref<sitka::Text>		 onTheWay;
			sitka::Ref<sitka::Icon>		 problem;
			sitka::Ref<sitka::Component> openTooltip; // the icon's
		};

		class ConfigurationLine : public sitka::Component {
		  public:
			struct Args {
				UI_COMMON_ARGS
				ConfigurationKey	  key;
				std::string			  label;
				EditCallback		  onEdit;
				std::function<void()> onFold; // a category's
			};

			explicit ConfigurationLine(const Args& args)
				: key(args.key),
				  label(args.label),
				  onEdit(args.onEdit),
				  onFold(args.onFold) {}

			void show(const ConfigurationRow& row, bool isOwned, bool isOpen, bool isFirst) {
				const sitka::Theme& theme = getContext()->getTheme();
				const bool			isTaken = row.taken != Taken::None;
				if (key.isCategory()) {
					setMargin(categoryMargin(theme, isFirst));
				}
				if (FoldControl* arrow = fold.get()) {
					arrow->setOpen(isOpen);
				}
				taken = row.taken;
				showTick(*tick.get(), row.taken);
				name.get()->setStyle(
					key.isCategory() ? categoryText(theme, isTaken ? tokens::color::textBright : tokens::color::textDisabled)
									 : cellText(theme, isTaken ? tokens::color::text : tokens::color::textDisabled)
				);
				current.get()->show(row);
				if (const std::string value = ecs::storagePriorityToString(row.priority); priority.control.get()->getValue() != value) {
					priority.control.get()->setValue(value);
				}
				minimum.control.get()->show(row.minimum);
				maximum.control.get()->show(row.maximum);
				priority.show(isTaken);
				minimum.show(isTaken);
				maximum.show(isTaken);
				minimum.cell.get()->setVisible(!isOwned);
			}

			[[nodiscard]] const char* typeName() const override { return "ConfigurationLine"; }

		  protected:
			void onMount() override {
				const sitka::Theme& theme = getContext()->getTheme();
				const float			height = sitka::sizeMetrics(theme, sitka::ControlSize::Sm).controlHeight;
				const float			gap = theme.get(tokens::spacing::space2);
				setMinSize({sitka::kAuto, height + theme.get(tokens::spacing::space1)});
				setLayout(rowLayout({}));

				sitka::Layout takes{.display = sitka::Display::Flex, .gap = gap, .alignItems = sitka::AlignItems::Center, .flexGrow = 1.0F};
				if (!key.isCategory()) {
					takes.padding.left = FoldControl::kSide + gap + kTickSide + gap; // its tick under its category's name
				}
				const sitka::Ref<sitka::Component> item = addChild<sitka::Component>({.size = {0.0F, sitka::kAuto}, .layout = takes});
				if (key.isCategory()) {
					fold = item.addChild<FoldControl>({.id = getId() + "_fold", .layout = {.flexShrink = 0.0F}, .onPress = onFold});
				}
				tick = item.addChild<sitka::Checkbox>(
					{.id = getId() + "_tick",
					 .layout = {.flexShrink = 0.0F},
					 .onChange =
						 [this](bool takesIt) {
							 take(takesIt);
						 }}
				);
				name = item.addChild<sitka::Text>({
					.id = getId() + "_name",
					.size = {0.0F, sitka::kAuto},
					.layout = {.flexGrow = 1.0F},
					.cursor = sitka::Cursor::Pointer,
					.onClick = [this](sitka::PointerEvent& /*press*/) { key.isCategory() ? onFold() : take(taken != Taken::All); },
					.text = label,
					.wrap = true,
					.overflowWrap = sitka::OverflowWrap::BreakWord,
				});

				current = addChild<CurrentCell>({.id = getId() + "_current", .size = {kCurrentWidth, sitka::kAuto}});
				std::vector<sitka::SelectOption> levels;
				for (const ecs::StoragePriority level : kPriorities) {
					levels.push_back({.label = ecs::storagePriorityToString(level), .value = ecs::storagePriorityToString(level)});
				}
				priority.add<sitka::Select>(
					*this,
					theme,
					kPriorityWidth,
					{.id = getId() + "_priority",
					 .size = {kPriorityWidth, sitka::kAuto},
					 .options = std::move(levels),
					 .controlSize = sitka::ControlSize::Sm,
					 .onChange =
						 [this](const std::string& value) {
							 setPriority(value);
						 }}
				);
				const sitka::Style small{.fontSize = sitka::sizeMetrics(theme, sitka::ControlSize::Sm).fontSize};
				minimum.add<AmountField>(
					*this,
					theme,
					kAmountWidth,
					{.id = getId() + "_minimum",
					 .size = {kAmountWidth, height},
					 .style = small,
					 .onSet =
						 [this](uint32_t amount) {
							 onEdit([of = key, amount](StorageConfigDialogModel& model, ecs::World& world) {
								 model.setMinimum(world, of, amount);
							 });
						 }}
				);
				maximum.add<AmountField>(
					*this,
					theme,
					kAmountWidth,
					{.id = getId() + "_maximum",
					 .size = {kAmountWidth, height},
					 .style = small,
					 .none = "No limit",
					 .onSet =
						 [this](uint32_t amount) {
							 onEdit([of = key, amount](StorageConfigDialogModel& model, ecs::World& world) {
								 model.setMaximum(world, of, amount);
							 });
						 }}
				);
			}

		  private:
			// A control, or a dash in its place on a row that isn't ticked.
			template <typename Control>
			struct ControlCell {
				sitka::Ref<sitka::Component> cell;
				sitka::Ref<sitka::Text>		 dash;
				sitka::Ref<Control>			 control;

				template <typename Added>
				void add(sitka::Component& row, const sitka::Theme& theme, float width, const typename Added::Args& args) {
					cell = row.addChild<sitka::Component>({.size = {width, sitka::kAuto}});
					dash = addCell(*cell.get(), theme, width);
					control = cell.addChild<Added>(args);
				}

				void show(bool isTaken) {
					control.get()->setVisible(isTaken);
					dash.get()->setVisible(!isTaken);
				}
			};

			void take(bool takes) {
				onEdit([of = key, takes](StorageConfigDialogModel& model, ecs::World& world) { model.take(world, of, takes); });
			}

			void setPriority(const std::string& value) {
				const auto level = std::ranges::find(kPriorities, value, ecs::storagePriorityToString);
				if (level != kPriorities.end()) {
					onEdit([of = key, chosen = *level](StorageConfigDialogModel& model, ecs::World& world) {
						model.setPriority(world, of, chosen);
					});
				}
			}

			ConfigurationKey	  key;
			std::string			  label;
			EditCallback		  onEdit;
			std::function<void()> onFold;
			Taken				  taken = Taken::None;

			sitka::Ref<FoldControl>		fold; // a category's
			sitka::Ref<sitka::Checkbox> tick;
			sitka::Ref<sitka::Text>		name;
			sitka::Ref<CurrentCell>		current;
			ControlCell<sitka::Select>	priority;
			ControlCell<AmountField>	minimum;
			ControlCell<AmountField>	maximum;
		};

		std::string rowId(const ConfigurationKey& key) {
			return key.isCategory() ? std::string("configuration_category_") + assets::itemCategoryName(key.category)
									: "configuration_item_" + key.defName;
		}

	} // namespace

	void StorageConfigurationTable::onMount() {
		sitka::Component::onMount();
		const sitka::Theme& theme = getContext()->getTheme();
		const float			ring = focusRingReach(theme);
		const float			gap = theme.get(tokens::spacing::space2);
		layOut(*this);

		const sitka::Ref<sitka::Component> headings =
			addChild<sitka::Component>({.id = "configuration_headings", .layout = rowLayout({0.0F, kScrollbarReserve, 0.0F, ring})});
		const sitka::Ref<sitka::Component> takes = headings.addChild<sitka::Component>({
			.size = {0.0F, sitka::kAuto},
			.layout =
				{.display = sitka::Display::Flex,
				 .gap = gap,
				 .padding = {0.0F, 0.0F, 0.0F, FoldControl::kSide + gap},
				 .alignItems = sitka::AlignItems::Center,
				 .flexGrow = 1.0F},
		});
		everything = takes.addChild<sitka::Checkbox>({
			.id = "configuration_everything_tick",
			.onChange =
				[this](bool takesAll) {
					onEdit([takesAll](StorageConfigDialogModel& edited, ecs::World& world) { edited.takeEverything(world, takesAll); });
				},
		});
		const sitka::Style heading = headingText(theme);
		takes.addChild<sitka::Text>({.style = heading, .text = "Takes"});
		const auto add = [&](const char* text, float width) {
			return headings.addChild<sitka::Text>({.size = {width, sitka::kAuto}, .style = heading, .text = text});
		};
		add("Current", kCurrentWidth);
		add("Priority", kPriorityWidth);
		minimumHeading = add("Minimum", kAmountWidth);
		add("Maximum", kAmountWidth);
		addRule(*this);
		rows = addRows(*this, "configuration_rows", ring);
	}

	void StorageConfigurationTable::show() {
		const bool isOwned = model->isOwned();
		showTick(*everything.get(), model->takenOfAll());
		minimumHeading.get()->setVisible(!isOwned);

		std::vector<const ConfigurationRow*> lines;
		for (const ConfigurationRow& row : model->rows()) {
			if (row.key.isCategory() || !closed.contains(row.key.category)) {
				lines.push_back(&row);
			}
		}
		const auto fill = [&](sitka::Component& line, const ConfigurationRow* row) {
			static_cast<ConfigurationLine&>(line).show(*row, isOwned, !closed.contains(row->key.category), row == lines.front());
		};
		sitka::Component& list = *rows.get();
		list.reconcileChildren(
			lines,
			[](const ConfigurationRow* row) { return rowId(row->key); },
			[&](const ConfigurationRow* row) -> sitka::Ref<sitka::Component> {
				const sitka::Ref<ConfigurationLine> made = list.addChild<ConfigurationLine>({
					.id = rowId(row->key),
					.key = row->key,
					.label = row->label,
					.onEdit = onEdit,
					.onFold = [this, category = row->key.category] { toggle(category); },
				});
				fill(*made.get(), row);
				return made;
			},
			fill
		);
	}

	void StorageConfigurationTable::toggle(assets::ItemCategory category) {
		if (closed.erase(category) == 0) {
			closed.insert(category);
		}
		show();
	}

	void StorageConfigurationTable::takeTyped() {
		if (auto* field = dynamic_cast<AmountField*>(getContext()->focused().get())) {
			field->take();
		}
	}

} // namespace world_sim
