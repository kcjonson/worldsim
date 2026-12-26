// Party Select Scene - New Game step 2 of 3.
//
// A 280px roster column of crew cards beside a raised, accented dossier panel
// for the selected member, under a header and over a footer. The roster
// scrolls when the party outgrows the column; the dossier scrolls its own
// content. The assembled party is stored in NewGameSetup and spawns at landing.

#include "NewGameSetup.h"
#include "SceneTypes.h"
#include "scenes/party-select/MockCrew.h"
#include "scenes/scenario-select/Scenarios.h"
#include "scenes/shared/SalalUi.h"
#include "scenes/shared/Starfield.h"
#include <theme/Theme.h>

#include <application/App.h>
#include <cedar/primitives/Primitives.h>
#include <theme/Avatar.h>
#include <theme/Keys.h>
#include <theme/Panel.h>
#include <sitka/components/Button.h>
#include <sitka/components/Control.h>
#include <sitka/components/Divider.h>
#include <sitka/components/ProgressBar.h>
#include <sitka/components/Stat.h>
#include <sitka/shapes/Rectangle.h>
#include <sitka/shapes/Text.h>
#include <cedar/utils/Log.h>

#include <algorithm>
#include <array>
#include <format>
#include <functional>
#include <random>
#include <string>
#include <vector>

namespace {

	constexpr const char* kSceneName = "party_select";
	constexpr float		  kRosterWidth = 280.0F;
	constexpr float		  kCardHeight = 64.0F;

	namespace tokens = world_sim::tokens;
	namespace family = sitka::tokens::font::family;

	size_t partySizeForScenario(const std::string& scenarioId) {
		for (const world_sim::ScenarioDef& s : world_sim::kScenarios) {
			if (scenarioId == s.id) {
				return static_cast<size_t>(s.partyCount);
			}
		}
		return 3; // direct scene jumps arrive with no scenario chosen
	}

	std::string survivorLine(size_t n) {
		constexpr std::array<const char*, 8> kWords{"One", "Two", "Three", "Four", "Five", "Six", "Seven", "Eight"};
		const std::string					 count = (n >= 1 && n <= kWords.size()) ? kWords[n - 1] : std::to_string(n);
		return std::format("{} survivor{} walked away from the wreck. Learn who they are.", count, n == 1 ? "" : "s");
	}

	const char* moodLabel(float mood) {
		if (mood < 0.3F) {
			return "Distressed";
		}
		if (mood < 0.55F) {
			return "Uneasy";
		}
		return mood < 0.75F ? "Stable" : "Content";
	}

	sitka::Tone moodTone(float mood) {
		if (mood < 0.3F) {
			return sitka::Tone::Danger;
		}
		return mood < 0.55F ? sitka::Tone::Warning : sitka::Tone::Positive;
	}

	struct RosterSlot {
		const world_sim::CrewDef* def; // template: origin/backstory/skills
		std::string				  name;
		std::string				  role;
		int						  age;
		float					  mood;
	};

	// Mono, small and tracked: the roles, the mood labels and the counts.
	sitka::Style label(const sitka::Theme& theme, sitka::ColorToken color, sitka::DimensionToken size = tokens::fontSize::fs2xs) {
		return world_sim::text(
			theme,
			{.family = family::mono,
			 .size = size,
			 .color = color,
			 .tracking = tokens::letterSpacing::lsWide,
			 .transform = cedar::TextTransform::Uppercase}
		);
	}

	// A crew member in the roster: the portrait, the name over the role, and the mood's meter over its
	// label. A control, so a click or a player's activate selects it.
	class RosterCard : public sitka::Control {
	  public:
		struct Args {
			UI_COMMON_ARGS
			std::function<void()> onPress;
		};

		explicit RosterCard(const Args& args)
			: onPress(args.onPress) {}

		void setSlot(const RosterSlot& value) {
			slot = value;
			rebuild();
		}

		void setSelected(bool value) {
			setActive(value);
			rebuild();
		}

		[[nodiscard]] const char* typeName() const override { return "RosterCard"; }

	  protected:
		void onMount() override {
			Control::onMount();
			const sitka::Theme& theme = getContext()->getTheme();
			sitka::Layout		 layout = getLayout();
			layout.display = sitka::Display::Flex;
			layout.gap = theme.get(tokens::spacing::space3);
			layout.padding = {0.0F, theme.get(tokens::spacing::space3)};
			layout.alignItems = sitka::AlignItems::Center;
			setLayout(layout);
			rebuild();
		}

		void activate() override {
			if (onPress) {
				onPress();
			}
		}

	  private:
		void rebuild() {
			const sitka::Context* context = getContext();
			if (context == nullptr || slot.def == nullptr) {
				return;
			}
			for (const sitka::ComponentId child : std::vector(getChildren())) {
				removeChild(context->find(child)->self());
			}
			const sitka::Theme& theme = context->getTheme();
			const bool		 selected = isActive();
			setStyle({
				.backgroundColor = theme.get(selected ? tokens::color::bgActive : tokens::color::bgPanel),
				.borderColor = theme.get(selected ? tokens::color::accent : tokens::color::lineHairline),
				.borderWidth = theme.get(tokens::border::bw),
			});
			addChild<theme::Avatar>({.size = {40.0F, 40.0F}, .seed = slot.name, .mood = slot.mood, .selected = selected});
			sitka::Ref<sitka::Component> names = addChild<sitka::Component>({
				.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = 4.0F, .flexGrow = 1.0F},
			});
			names.addChild<sitka::Text>({
				.style =
					world_sim::text(theme, {.family = family::display, .size = tokens::fontSize::fsMd, .color = tokens::color::textBright}),
				.text = slot.name,
			});
			names.addChild<sitka::Text>({.style = label(theme, tokens::color::textFaint), .text = slot.role});
			sitka::Ref<sitka::Component> mood = addChild<sitka::Component>({
				.size = {56.0F, sitka::kAuto},
				.layout = {
					.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = 4.0F, .alignItems = sitka::AlignItems::End
				},
			});
			mood.addChild<sitka::ProgressBar>(
				{.size = {sitka::percent(100.0F), sitka::kAuto}, .value = slot.mood, .controlSize = sitka::ControlSize::Sm}
			);
			mood.addChild<sitka::Text>({.style = label(theme, tokens::color::textFaint), .text = moodLabel(slot.mood)});
		}

		std::function<void()> onPress;
		RosterSlot			  slot{nullptr, {}, {}, 0, 1.0F};
	};

	class PartySelectScene : public app::Scene {
	  public:
		void onEnter(app::App& app) override {
			owner = &app;
			LOG_INFO(Game, "PartySelectScene - Entering");
			theme::apply(ui());

			const auto& setup = world_sim::NewGameSetup::Get();
			partySize = partySizeForScenario(setup.scenarioId);
			// Re-seed whenever the stored party doesn't match the scenario's size (first visit, or Back
			// and a different scenario pick).
			if (setup.party.size() == partySize) {
				restoreRoster(setup.party);
			} else {
				resetRoster();
			}
			selectedIndex = 0;
			build();
		}

		void onExit() override {
			LOG_INFO(Game, "PartySelectScene - Exiting");
			// Persist the crew so Back from the world creator (and the final land) sees the same roster.
			world_sim::NewGameSetup::Get().party = buildParty();
		}

		void update(const app::FrameContext& frame) override {
			if (theme::key(frame.input, sitka::Key::Escape).pressed()) {
				goBack();
			}
		}

		void render(float /*alpha*/) override {
			const sitka::Theme& theme = ui().getTheme();
			cedar::Primitives::clear(theme.get(tokens::color::bgVoid));
			const float screenW = cedar::Primitives::PercentWidth(100.0F);
			const float screenH = cedar::Primitives::PercentHeight(100.0F);
			world_sim::renderStarfield(theme, static_cast<int>(screenW), static_cast<int>(screenH), 57U, true);
		}

		std::string exportState() const override {
			std::string names;
			for (size_t i = 0; i < roster.size(); ++i) {
				names += std::format("{}\"{}\"", i > 0 ? "," : "", roster[i].name);
			}
			return std::format(
				R"({{"scene":"party_select","selected":"{}","roster":[{}]}})", roster[static_cast<size_t>(selectedIndex)].name, names
			);
		}
		const char* name() const override { return kSceneName; }

	  private:
		void build() {
			const sitka::Theme& theme = ui().getTheme();
			const float		 space2 = theme.get(tokens::spacing::space2);
			const float		 space3 = theme.get(tokens::spacing::space3);
			const float		 space5 = theme.get(tokens::spacing::space5);
			const sitka::Style	 rule{.backgroundColor = theme.get(tokens::color::lineHairline)};
			const auto		 column = [](float gap) {
				  return sitka::Layout{.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = gap};
			};

			sitka::Ref<sitka::Component> page = root().addChild<sitka::Component>({
				.id = "party_root",
				.size = {sitka::percent(100.0F), sitka::percent(100.0F)},
				.layout = {
					.display = sitka::Display::Flex,
					.flexDirection = sitka::FlexDirection::Column,
					.gap = space5,
					.padding = {theme.get(tokens::spacing::space8), theme.get(tokens::spacing::space10)}
				},
			});

			sitka::Ref<sitka::Component> header = page.addChild<sitka::Component>({.id = "party_header", .layout = column(space2)});
			header.addChild<sitka::Text>({
				.id = "kicker",
				.style = world_sim::text(
					theme,
					{.family = family::mono,
					 .size = tokens::fontSize::fs2xs,
					 .color = tokens::color::accent,
					 .tracking = tokens::letterSpacing::lsWider,
					 .transform = cedar::TextTransform::Uppercase}
				),
				.text = "// NEW GAME    STEP 02 / 03",
			});
			header.addChild<sitka::Text>({
				.id = "title",
				.style = world_sim::text(
					theme, {.family = family::display, .size = tokens::fontSize::fs3xl, .color = tokens::color::textBright}
				),
				.text = "Assemble the Crew",
			});
			header.addChild<sitka::Text>({
				.id = "subtitle",
				.style = world_sim::text(theme, {.size = tokens::fontSize::fsBase, .color = tokens::color::textDim}),
				.text = survivorLine(partySize),
				.wrap = true,
			});

			// The two panes: the roster column at its width, the dossier taking the rest.
			sitka::Ref<sitka::Component> main = page.addChild<sitka::Component>({
				.id = "party_main",
				.layout = {.display = sitka::Display::Flex, .gap = space5, .flexGrow = 1.0F},
			});
			sitka::Ref<sitka::Component> rosterColumn = main.addChild<sitka::Component>({
				.id = "party_roster",
				.size = {kRosterWidth, sitka::kAuto},
				.layout = column(space3),
			});
			sitka::Ref<sitka::Component> rosterList = rosterColumn.addChild<sitka::Component>({
				.id = "roster_list",
				.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = space2, .flexGrow = 1.0F},
				.overflow = sitka::Overflow::Scroll,
				.pointerEvents = sitka::PointerEvents::Auto, // for the wheel between what is in it
			});
			cards.clear();
			for (size_t i = 0; i < roster.size(); ++i) {
				const int			index = static_cast<int>(i);
				sitka::Ref<RosterCard> card = rosterList.addChild<RosterCard>({
					.size = {sitka::kAuto, kCardHeight},
					.onPress = [this, index] { select(index); },
				});
				if (RosterCard* made = card.get()) {
					made->setSlot(roster[i]);
				}
				cards.push_back(card);
			}

			sitka::Ref<sitka::Component> actions = rosterColumn.addChild<sitka::Component>({.id = "roster_actions", .layout = column(space2)});
			actions.addChild<sitka::Rectangle>({.size = {sitka::kAuto, 1.0F}, .style = rule});
			sitka::Ref<sitka::Component> actionsRow = actions.addChild<sitka::Component>({
				.id = "roster_actions_row",
				.layout = {
					.display = sitka::Display::Flex, .alignItems = sitka::AlignItems::Center, .justifyContent = sitka::JustifyContent::SpaceBetween
				},
			});
			actionsRow.addChild<sitka::Button>({
				.id = "btn_party_randomize",
				.size = {130.0F, 36.0F},
				.label = "Randomize",
				.icon = "dice",
				.onPress = [this] { randomize(); },
			});
			actionsRow.addChild<sitka::Text>({
				.id = "slots_label",
				.style = label(theme, tokens::color::textFaint),
				.text = std::format("{} / {} SLOTS", roster.size(), partySize),
			});

			sitka::Ref<theme::Panel> dossierPanel = main.addChild<theme::Panel>({
				.id = "party_dossier",
				.layout = {.flexGrow = 1.0F},
				.variant = ::theme::PanelVariant::Raised,
				.accent = ::theme::PanelAccent::Accent,
			});
			if (::theme::Panel* panel = dossierPanel.get()) {
				dossier = panel->body().addChild<sitka::Component>({
					.id = "dossier_content",
					.layout =
						{.display = sitka::Display::Flex,
						 .flexDirection = sitka::FlexDirection::Column,
						 .gap = theme.get(tokens::spacing::space4),
						 .flexGrow = 1.0F},
					.overflow = sitka::Overflow::Scroll,
					.pointerEvents = sitka::PointerEvents::Auto, // for the wheel between what is in it
				});
			}

			sitka::Ref<sitka::Component> footer = page.addChild<sitka::Component>({.id = "party_footer", .layout = column(space3)});
			footer.addChild<sitka::Rectangle>({.id = "footer_rule", .size = {sitka::kAuto, 1.0F}, .style = rule});
			sitka::Ref<sitka::Component> footerRow = footer.addChild<sitka::Component>({
				.id = "party_footer_row",
				.layout = {
					.display = sitka::Display::Flex, .alignItems = sitka::AlignItems::Center, .justifyContent = sitka::JustifyContent::SpaceBetween
				},
			});
			footerRow.addChild<sitka::Button>({
				.id = "btn_party_back",
				.size = {120.0F, 40.0F},
				.label = "Back",
				.icon = "chevronLeft",
				.onPress = [this] { goBack(); },
			});
			footerRow.addChild<sitka::Button>({
				.id = "btn_party_generate",
				.size = {220.0F, 40.0F},
				.label = "Generate Planet",
				.icon = "arrowRight",
				.variant = sitka::ButtonVariant::Primary,
				.onPress = [this] { confirm(); },
			});

			select(selectedIndex);
		}

		// The dossier for `slot`: the hero line, the stats, the backstory and the skills.
		void showDossier(const RosterSlot& slot) {
			sitka::Component* content = dossier.get();
			if (content == nullptr) {
				return;
			}
			for (const sitka::ComponentId child : std::vector(content->getChildren())) {
				content->removeChild(ui().find(child)->self());
			}
			content->scrollTo({0.0F, 0.0F});
			const sitka::Theme& theme = ui().getTheme();

			sitka::Ref<sitka::Component> hero = dossier.addChild<sitka::Component>({
				.layout = {.display = sitka::Display::Flex, .gap = 16.0F, .alignItems = sitka::AlignItems::Center},
			});
			hero.addChild<theme::Avatar>({.size = {72.0F, 72.0F}, .seed = slot.name, .mood = slot.mood});
			sitka::Ref<sitka::Component> heroNames = hero.addChild<sitka::Component>({
				.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = 8.0F},
			});
			heroNames.addChild<sitka::Text>({
				.style = world_sim::text(
					theme, {.family = family::display, .size = tokens::fontSize::fs2xl, .color = tokens::color::textBright}
				),
				.text = slot.name,
			});
			heroNames.addChild<sitka::Text>({.style = label(theme, tokens::color::accent, tokens::fontSize::fsXs), .text = slot.role});
			dossier.addChild<sitka::Rectangle>(
				{.size = {sitka::kAuto, 1.0F}, .style = {.backgroundColor = theme.get(tokens::color::lineHairline)}}
			);

			sitka::Ref<sitka::Component> stats = dossier.addChild<sitka::Component>({.layout = {.display = sitka::Display::Flex, .gap = 32.0F}});
			stats.addChild<sitka::Stat>({.label = "Origin", .value = slot.def->origin, .controlSize = sitka::ControlSize::Sm});
			stats.addChild<sitka::Stat>(
				{.label = "Age", .value = std::to_string(slot.age), .unit = " yrs", .controlSize = sitka::ControlSize::Sm}
			);
			stats.addChild<sitka::Stat>(
				{.label = "Mood", .value = moodLabel(slot.mood), .tone = moodTone(slot.mood), .controlSize = sitka::ControlSize::Sm}
			);

			dossier.addChild<sitka::Divider>({.label = "Background"});
			dossier.addChild<sitka::Text>({
				.id = "dossier_backstory",
				.size = {sitka::percent(100.0F), sitka::kAuto},
				.style = world_sim::text(theme, {.size = tokens::fontSize::fsBase, .color = tokens::color::text}),
				.text = slot.def->backstory,
				.wrap = true,
			});

			dossier.addChild<sitka::Divider>({.label = "Skills"});
			for (const world_sim::CrewSkillDef& skill : slot.def->skills) {
				sitka::Ref<sitka::Component> row = dossier.addChild<sitka::Component>(
					{.layout = {
						 .display = sitka::Display::Flex, .gap = theme.get(tokens::spacing::space2), .alignItems = sitka::AlignItems::Center
					 }}
				);
				row.addChild<sitka::Text>(
					{.size = {140.0F, sitka::kAuto}, .style = label(theme, tokens::color::textDim, tokens::fontSize::fsXs), .text = skill.name}
				);
				row.addChild<sitka::ProgressBar>({
					.size = {0.0F, sitka::kAuto},
					.layout = {.flexGrow = 1.0F},
					.value = skill.level / 20.0F,
					.tone = sitka::Tone::Accent,
					.controlSize = sitka::ControlSize::Sm,
				});
				sitka::Style value = world_sim::text(
					theme,
					{.family = family::mono,
					 .size = tokens::fontSize::fsXs,
					 .color = tokens::color::accentBright,
					 .align = cedar::HorizontalAlign::Right}
				);
				row.addChild<sitka::Text>({.size = {32.0F, sitka::kAuto}, .style = value, .text = std::format("{:.0f}", skill.level)});
			}

		}

		void select(int idx) {
			selectedIndex = idx;
			for (size_t i = 0; i < cards.size(); ++i) {
				if (RosterCard* card = cards[i].get()) {
					card->setSelected(static_cast<int>(i) == idx);
				}
			}
			showDossier(roster[static_cast<size_t>(idx)]);
		}

		void refreshCards() {
			for (size_t i = 0; i < cards.size() && i < roster.size(); ++i) {
				if (RosterCard* card = cards[i].get()) {
					card->setSlot(roster[i]);
				}
			}
		}

		void resetRoster() {
			roster.clear();
			for (size_t i = 0; i < partySize; ++i) {
				const world_sim::CrewDef& def = world_sim::kCrewPool[i % world_sim::kCrewPool.size()];
				RosterSlot				  slot{&def, def.name, def.role, def.age, def.mood};
				// Slots past the pool reuse a template but get a distinct identity from the reroll pools.
				if (i >= world_sim::kCrewPool.size()) {
					const size_t extra = i - world_sim::kCrewPool.size();
					slot.name = world_sim::kRerollNames[extra % world_sim::kRerollNames.size()];
					slot.role = world_sim::kRerollRoles[extra % world_sim::kRerollRoles.size()];
					slot.age = 26 + static_cast<int>(extra) * 4;
					slot.mood = 0.55F + 0.08F * static_cast<float>(extra % 4);
				}
				roster.push_back(std::move(slot));
			}
		}

		void restoreRoster(const std::vector<world_sim::PartyMember>& party) {
			roster.clear();
			for (size_t i = 0; i < party.size(); ++i) {
				const world_sim::PartyMember& member = party[i];
				// Origin is unique per template, so it recovers the CrewDef the member was rolled from.
				const world_sim::CrewDef* def = &world_sim::kCrewPool[i % world_sim::kCrewPool.size()];
				for (const world_sim::CrewDef& candidate : world_sim::kCrewPool) {
					if (member.origin == candidate.origin) {
						def = &candidate;
						break;
					}
				}
				roster.push_back({def, member.name, member.role, member.age, member.mood});
			}
			if (roster.empty()) {
				resetRoster();
			}
		}

		void randomize() {
			std::array<size_t, world_sim::kCrewPool.size()> defOrder{};
			for (size_t i = 0; i < defOrder.size(); ++i) {
				defOrder[i] = i;
			}
			std::shuffle(defOrder.begin(), defOrder.end(), rng);
			// Drawing reroll names from a shuffled order keeps them unique without rejection sampling.
			std::array<size_t, world_sim::kRerollNames.size()> nameOrder{};
			for (size_t i = 0; i < nameOrder.size(); ++i) {
				nameOrder[i] = i;
			}
			std::shuffle(nameOrder.begin(), nameOrder.end(), rng);
			size_t nextName = 0;

			roster.clear();
			for (size_t i = 0; i < partySize; ++i) {
				const world_sim::CrewDef& def = world_sim::kCrewPool[defOrder[i % defOrder.size()]];
				RosterSlot				  slot{&def, def.name, def.role, def.age, def.mood};
				// Slots past the pool repeat a template, so they must reroll to stay distinct; pool slots
				// reroll half the time for variety.
				if (i >= defOrder.size() || std::bernoulli_distribution{0.5}(rng)) {
					slot.name = world_sim::kRerollNames[nameOrder[nextName++]];
					slot.role = world_sim::kRerollRoles[std::uniform_int_distribution<size_t>{0, world_sim::kRerollRoles.size() - 1}(rng)];
					slot.age = std::uniform_int_distribution<int>{23, 45}(rng);
					slot.mood = std::uniform_real_distribution<float>{0.35F, 0.9F}(rng);
				}
				roster.push_back(std::move(slot));
			}
			refreshCards();
			select(0);
			LOG_INFO(Game, "PartySelectScene - Randomized crew");
		}

		std::vector<world_sim::PartyMember> buildParty() const {
			std::vector<world_sim::PartyMember> party;
			for (const RosterSlot& slot : roster) {
				world_sim::PartyMember member;
				member.name = slot.name;
				member.role = slot.role;
				member.origin = slot.def->origin;
				member.age = slot.age;
				member.mood = slot.mood;
				for (const world_sim::CrewSkillDef& skill : slot.def->skills) {
					member.skills.emplace(skill.name, skill.level);
				}
				member.backstory = slot.def->backstory;
				party.push_back(std::move(member));
			}
			return party;
		}

		void goBack() { owner->scenes().switchTo(world_sim::scenes::ScenarioSelect.name); }

		void confirm() { owner->scenes().switchTo(world_sim::scenes::WorldCreator.name); }

		app::App*						 owner = nullptr;
		std::vector<RosterSlot>			 roster;
		std::vector<sitka::Ref<RosterCard>> cards;
		sitka::Ref<sitka::Component>			 dossier;
		std::mt19937					 rng{std::random_device{}()};
		size_t							 partySize = 3;
		int								 selectedIndex = 0;
	};

} // namespace

// Export scene info for registry
namespace world_sim::scenes {
	extern const world_sim::SceneInfo PartySelect = {kSceneName, []() { return std::make_unique<PartySelectScene>(); }};
} // namespace world_sim::scenes
