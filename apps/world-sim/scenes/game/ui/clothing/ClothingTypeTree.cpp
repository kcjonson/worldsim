#include "ClothingTypeTree.h"

#include <sitka/Context.h>
#include <sitka/components/Checkbox.h>
#include <sitka/components/Control.h>
#include <sitka/shapes/Chevron.h>
#include <sitka/theme/Tokens.h>

#include <array>
#include <cstddef>
#include <utility>

namespace world_sim {

	namespace {

		constexpr float kRowHeight = 24.0F;
		constexpr float kIndent = 16.0F;
		constexpr float kFold = 16.0F; // the fold control's box, its caret in the middle
		constexpr float kCaret = 10.0F;
		constexpr float kFoldGap = 2.0F;

		/// Unique in a tree, and the same whatever is ticked.
		std::string rowKey(const ClothingTypeRow& row) {
			if (!row.at.has_value()) {
				return "nothing";
			}
			std::string key = "types";
			for (const std::string& branch : row.at->branches) {
				key += "/" + branch;
			}
			return row.at->garment.empty() ? key : key + "//" + row.at->garment;
		}

		class FoldControl : public sitka::Control {
		  public:
			struct Args {
				UI_COMMON_ARGS
				std::function<void()> onPress;
			};

			explicit FoldControl(const Args& args)
				: onPress(args.onPress) {}

			[[nodiscard]] const char*	 typeName() const override { return "FoldControl"; }
			[[nodiscard]] sitka::StyleId themeStyle() const override { return sitka::styles::listRow.theme; }

			void setOpen(bool open) { caret.get()->setPointing(open ? sitka::Chevron::Pointing::Down : sitka::Chevron::Pointing::Right); }

		  protected:
			void onMount() override {
				Control::onMount();
				setFocusable(false); // the row's box has the arrows for it
				const float inset = (kFold - kCaret) * 0.5F;
				caret = addChild<sitka::Component>({.position = {inset, inset}, .size = {kCaret, kCaret}}).addChild<sitka::Chevron>({});
			}

			void activate() override { onPress(); }

		  private:
			std::function<void()>	   onPress;
			sitka::Ref<sitka::Chevron> caret;
		};

		class TypeRow : public sitka::Component {
		  public:
			struct Args {
				UI_COMMON_ARGS
				ClothingTypeRow			  row;
				std::function<void(bool)> onTick;
				std::function<void(bool)> onOpen;
			};

			explicit TypeRow(const Args& args)
				: row(args.row),
				  onTick(args.onTick),
				  onOpen(args.onOpen) {}

			[[nodiscard]] const char* typeName() const override { return "TypeRow"; }

			[[nodiscard]] std::string key() const { return rowKey(row); }
			void					  focusBox(int player) { box.get()->focus(player); }

			void show(outfits::TickState state, bool nowOpen) {
				open = nowOpen;
				if (FoldControl* shown = fold.get()) {
					shown->setOpen(open);
				}
				box.get()->setChecked(state == outfits::TickState::Ticked);
				box.get()->setIndeterminate(state == outfits::TickState::Mixed);
			}

		  protected:
			void onMount() override {
				setSize({sitka::kAuto, kRowHeight});
				sitka::Layout line = getLayout();
				line.display = sitka::Display::Flex;
				line.gap = kFoldGap;
				line.padding = {0.0F, 0.0F, 0.0F, kIndent * static_cast<float>(row.depth)};
				line.alignItems = sitka::AlignItems::Center;
				line.flexShrink = 0.0F;
				setLayout(line);
				if (row.hasTypesUnder) {
					fold = addChild<FoldControl>(
						{.id = getId() + "_fold", .size = {kFold, kFold}, .layout = {.flexShrink = 0.0F}, .onPress = [this] {
							 onOpen(!open);
						 }}
					);
				} else {
					addChild<sitka::Component>({.size = {kFold, kFold}, .layout = {.flexShrink = 0.0F}});
				}
				box = addChild<sitka::Checkbox>({.id = getId() + "_box", .label = row.label, .onChange = onTick});
			}

			void handleKey(sitka::KeyEvent& event) override {
				const sitka::Direction folds = open ? sitka::Direction::Left : sitka::Direction::Right;
				if (row.hasTypesUnder && event.type == sitka::KeyEvent::Type::Navigate && event.direction == folds) {
					onOpen(!open);
					event.consume();
				}
			}

		  private:
			ClothingTypeRow				row;
			std::function<void(bool)>	onTick;
			std::function<void(bool)>	onOpen;
			bool						open = false;
			sitka::Ref<FoldControl>		fold;
			sitka::Ref<sitka::Checkbox> box;
		};

	} // namespace

	ClothingTypeTree::ClothingTypeTree(const Args& args)
		: onTick(args.onTick) {}

	void ClothingTypeTree::onMount() {
		sitka::Layout column = getLayout();
		column.display = sitka::Display::Flex;
		column.flexDirection = sitka::FlexDirection::Column;
		setLayout(column);
		setFocusGroup(sitka::FocusGroup{.orientation = sitka::FocusGroup::Orientation::Vertical});
	}

	void ClothingTypeTree::show(const std::string& of, std::vector<ClothingTypeRow> newRows) {
		rows = std::move(newRows);
		if (of != shownOf) {
			shownOf = of;
			opened.clear();
			for (const ClothingTypeRow& row : rows) {
				if (row.at == outfits::TypePath{} || row.state == outfits::TickState::Mixed) {
					opened.insert(rowKey(row));
				}
			}
		}
		showRows();
	}

	void ClothingTypeTree::setOpen(const std::string& row, bool open) {
		if (open) {
			opened.insert(row);
		} else {
			opened.erase(row);
		}
		std::array<bool, sitka::kMaxPlayers> hadFocus{};
		for (int player = 0; player < sitka::kMaxPlayers; ++player) {
			hadFocus[static_cast<std::size_t>(player)] = hasFocusOf(player);
		}
		showRows();
		// A row that folded away with the focus on it leaves it to the branch.
		for (int player = 0; player < sitka::kMaxPlayers; ++player) {
			if (!hadFocus[static_cast<std::size_t>(player)] || hasFocusOf(player)) {
				continue;
			}
			for (const sitka::ComponentId child : getChildren()) {
				auto& shown = static_cast<TypeRow&>(*getContext()->find(child));
				if (shown.key() == row) {
					shown.focusBox(player);
				}
			}
		}
	}

	bool ClothingTypeTree::hasFocusOf(int player) const {
		sitka::Ref<sitka::Component> at = getContext()->focused(player);
		while (at.get() != nullptr && at.get() != this) {
			at = at.get()->parent();
		}
		return at.get() != nullptr;
	}

	void ClothingTypeTree::showRows() {
		std::vector<ClothingTypeRow> shown;
		std::optional<int>			 foldedAt; // the depth of the folded branch the row would be under
		for (const ClothingTypeRow& row : rows) {
			if (foldedAt.has_value() && row.depth > *foldedAt) {
				continue;
			}
			foldedAt = row.hasTypesUnder && !opened.contains(rowKey(row)) ? std::optional(row.depth) : std::nullopt;
			shown.push_back(row);
		}
		reconcileChildren(
			shown,
			// A row is made for its slot, with a fold control or without.
			[this](const ClothingTypeRow& row) { return shownOf + rowKey(row) + (row.hasTypesUnder ? "+" : ""); },
			[this](const ClothingTypeRow& row) -> sitka::Ref<sitka::Component> {
				const std::string	key = rowKey(row);
				sitka::Ref<TypeRow> made = addChild<TypeRow>({
					.id = "type_" + (row.at.has_value() && !row.at->garment.empty() ? row.at->garment : row.label),
					.row = row,
					.onTick = [this, at = row.at](bool ticked) { onTick(at, ticked); },
					.onOpen = [this, key](bool open) { setOpen(key, open); },
				});
				made.get()->show(row.state, opened.contains(key));
				return made;
			},
			[this](sitka::Component& made, const ClothingTypeRow& row) {
				static_cast<TypeRow&>(made).show(row.state, opened.contains(rowKey(row)));
			}
		);
	}

} // namespace world_sim
