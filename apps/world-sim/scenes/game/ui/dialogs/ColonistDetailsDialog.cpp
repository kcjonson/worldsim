#include "ColonistDetailsDialog.h"

#include <sitka/Context.h>
#include <sitka/components/Button.h>
#include <cedar/utils/Log.h>

#include <algorithm>
#include <array>
#include <string>
#include <utility>
#include <vector>

namespace world_sim {

	namespace {

		// The tab bar makes each tab's ui id "tab_" + its id, so these don't share the entity panel's.
		constexpr const char* kTabBio = "dossier_bio";
		constexpr const char* kTabNeeds = "dossier_needs";
		constexpr const char* kTabSkills = "dossier_skills";
		constexpr const char* kTabSocial = "dossier_social";
		constexpr const char* kTabGear = "dossier_gear";
		constexpr const char* kTabMemory = "dossier_memory";
		constexpr const char* kTabTasks = "dossier_tasks";
		constexpr const char* kTabLog = "dossier_log";

		// The bar's tabs, in order. A tab whose content is a list that grows with the colonist (known work, thoughts)
		// doesn't set the dossier's height: it fills the tab area the others set, and scrolls.
		struct DossierTab {
			const char* id;
			const char* label;
			bool		setsHeight = true;
		};
		constexpr std::array<DossierTab, 8> kTabs{{
			{.id = kTabBio, .label = "Bio"},
			{.id = kTabNeeds, .label = "Needs"},
			{.id = kTabSkills, .label = "Skills"},
			{.id = kTabSocial, .label = "Social"},
			{.id = kTabGear, .label = "Gear"},
			{.id = kTabMemory, .label = "Memory"},
			{.id = kTabTasks, .label = "Tasks", .setsHeight = false},
			{.id = kTabLog, .label = "Log", .setsHeight = false},
		}};

		// The prototype dossier's width; its height is what its tallest tab needs. Held like the prototype's modal to
		// 92% x 86% of the window, the tab scrolling in what's left.
		constexpr float kDialogWidth = 760.0F;
		constexpr float kDialogMaxWidthPercent = 92.0F;
		constexpr float kDialogMaxHeightPercent = 86.0F;
		constexpr float kAvatarSize = 72.0F;
		constexpr float kBandGap = 20.0F;
		constexpr float kStatRowGap = 8.0F;
		constexpr float kTabTopPad = 8.0F; // with the body's gap, 16 between the tab bar and the tab

	} // namespace

	ColonistDetailsDialog::ColonistDetailsDialog(const Args& args)
		: onClose(args.onClose),
		  onWorkPriorities(args.onWorkPriorities),
		  model(args.traits) {}

	void ColonistDetailsDialog::open(sitka::Component& opener, ecs::EntityID newColonistId, int player) {
		colonistId = newColonistId;
		fresh = true;
		model.invalidateTasks();
		if (dialog.get() == nullptr) {
			sized = false;
			dialog = sitka::Dialog::open(
				opener,
				{
					.id = "colonist_dossier",
					.title = "Colonist Details",
					.kicker = "Personnel File",
					.panelSize = {kDialogWidth, sitka::kAuto},
					.modal = false,
					.footer = true,
					.onClose =
						[this] {
							closed();
							if (onClose) {
								onClose();
							}
						},
				},
				player
			);
			if (sitka::Dialog* shown = dialog.get()) {
				shown->panel().get()->setMaxSize({sitka::percent(kDialogMaxWidthPercent), sitka::percent(kDialogMaxHeightPercent)});
				build(*shown);
			}
		} else {
			dialog.get()->getContext()->bringToFront(dialog);
		}
		if (sitka::Dialog* shown = dialog.get()) {
			// Over the work table, Escape closes the dossier first: the scene closes the topmost dialog when no focus is left.
			shown->getContext()->clearFocus(player);
		}
		if (sitka::TabBar* bar = tabBar.get()) {
			bar->setSelectedId(kTabBio);
		}
		showTab(kTabBio);
		if (sitka::Component* area = tabArea.get()) {
			area->scrollTo({0.0F, 0.0F});
		}
	}

	void ColonistDetailsDialog::close() {
		if (sitka::Dialog* shown = dialog.get()) {
			sitka::Context&			  context = *shown->getContext();
			const sitka::Ref<sitka::Dialog> entry = dialog;
			closed();
			context.closeOverlay(entry);
		}
	}

	// Everything it built lives under the dialog and reads null from here.
	void ColonistDetailsDialog::closed() {
		dialog = {};
		currentTab.clear();
	}

	void ColonistDetailsDialog::build(sitka::Dialog& shown) {
		const sitka::Ref<sitka::Component> content = shown.content();

		// The header band: the avatar and a 2x2 Stat grid filling the width beside it.
		const sitka::Ref<sitka::Component> band = content.addChild<sitka::Component>(
			{.layout = {.display = sitka::Display::Flex, .gap = kBandGap, .alignItems = sitka::AlignItems::Center}}
		);
		avatarSlot = band.addChild<sitka::Component>({.size = {kAvatarSize, kAvatarSize}});
		const sitka::Ref<sitka::Component> stats = band.addChild<sitka::Component>({
			.size = {0.0F, sitka::kAuto},
			.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = kStatRowGap, .flexGrow = 1.0F},
		});
		const sitka::Component::Args	 rowArgs{.layout = {.display = sitka::Display::Flex, .gap = kBandGap}};
		const sitka::Ref<sitka::Component> top = stats.addChild<sitka::Component>(rowArgs);
		const sitka::Ref<sitka::Component> bottom = stats.addChild<sitka::Component>(rowArgs);
		const sitka::Size				 cell{0.0F, sitka::kAuto};
		top.addChild<sitka::Stat>(
			{.size = cell, .layout = {.flexGrow = 1.0F}, .label = "Role", .value = "--", .controlSize = sitka::ControlSize::Sm}
		);
		top.addChild<sitka::Stat>(
			{.size = cell, .layout = {.flexGrow = 1.0F}, .label = "Origin", .value = "--", .controlSize = sitka::ControlSize::Sm}
		);
		ageStat = bottom.addChild<sitka::Stat>(
			{.size = cell, .layout = {.flexGrow = 1.0F}, .label = "Age", .value = "--", .unit = "yrs", .controlSize = sitka::ControlSize::Sm}
		);
		moodStat = bottom.addChild<sitka::Stat>(
			{.size = cell, .layout = {.flexGrow = 1.0F}, .label = "Mood", .value = "--", .controlSize = sitka::ControlSize::Sm}
		);

		std::vector<sitka::Tab> tabs;
		tabs.reserve(kTabs.size());
		for (const DossierTab& tab : kTabs) {
			tabs.push_back({.id = tab.id, .label = tab.label});
		}
		tabBar = content.addChild<sitka::TabBar>({
			.id = "dossier_tabs",
			.tabs = std::move(tabs),
			.selectedId = kTabBio,
			.onSelect = [this](const std::string& tabId) { showTab(tabId); },
		});
		// Takes what the band and the bar leave, and scrolls a taller tab.
		tabArea = content.addChild<sitka::Component>({
			.id = "dossier_tab_area",
			.size = {sitka::kAuto, 0.0F},
			.layout =
				{.display = sitka::Display::Flex,
				 .flexDirection = sitka::FlexDirection::Column,
				 .padding = {kTabTopPad, 0.0F, 0.0F, 0.0F},
				 .flexGrow = 1.0F},
			.overflow = sitka::Overflow::Scroll,
		});

		const sitka::Ref<sitka::Component> footer = shown.footer();
		footer.addChild<sitka::Button>({
			.id = "dossier_close",
			.label = "Close",
			.variant = sitka::ButtonVariant::Ghost,
			.controlSize = sitka::ControlSize::Sm,
			.onPress = [this] {
				if (sitka::Dialog* open = dialog.get()) {
					open->close();
				}
			},
		});
		footer.addChild<sitka::Button>({
			.id = "dossier_work_priorities",
			.label = "Work Priorities",
			.variant = sitka::ButtonVariant::Secondary,
			.controlSize = sitka::ControlSize::Sm,
			.onPress = [this] { onWorkPriorities(colonistId); },
		});
		// Draft waits on its system.
		footer.addChild<sitka::Button>(
			{.enabled = false, .label = "Draft", .variant = sitka::ButtonVariant::Primary, .controlSize = sitka::ControlSize::Sm}
		);
	}

	void ColonistDetailsDialog::showTab(const std::string& tabId) {
		sitka::Component* area = tabArea.get();
		if (area == nullptr || (tabId == currentTab && tabView.get() != nullptr)) {
			return;
		}
		mountTab(tabId);
		area->scrollTo({0.0F, 0.0F});
		if (!fresh) {
			feedTab();
		}
	}

	void ColonistDetailsDialog::mountTab(const std::string& tabId) {
		sitka::Component* area = tabArea.get();
		currentTab = tabId;
		if (tabView.get() != nullptr) {
			area->removeChild(tabView);
		}
		if (tabId == kTabBio) {
			tabView = bioTab = area->addChild<BioTabView>({});
		} else if (tabId == kTabNeeds) {
			tabView = needsTab = area->addChild<NeedsTabView>({});
		} else if (tabId == kTabSkills) {
			tabView = skillsTab = area->addChild<SkillsTabView>({});
		} else if (tabId == kTabSocial) {
			tabView = socialTab = area->addChild<SocialTabView>({});
		} else if (tabId == kTabGear) {
			tabView = gearTab = area->addChild<GearTabView>({});
		} else if (tabId == kTabMemory) {
			tabView = memoryTab = area->addChild<MemoryTabView>({});
		} else if (tabId == kTabTasks) {
			tabView = tasksTab = area->addChild<TasksTabView>({});
		} else if (tabId == kTabLog) {
			tabView = logTab = area->addChild<LogTabView>({
				.onFilter = [this](ThoughtLogFilter filter) { thoughtLog.setFilter(filter); },
				.onShowOlder = [this] { thoughtLog.showOlder(); },
			});
		} else {
			LOG_ERROR(Game, "ColonistDetailsDialog: no view for the tab \"%s\"", tabId.c_str());
		}
	}

	// The panel's height for this opening: what it needs around the tab area, and the tallest tab that sets the height
	// as the model has it now, each mounted, fed and laid out once. The shown tab goes last, so it stays mounted. Held
	// until it closes: a tab switch, new data or another colonist doesn't move it, and a tab that outgrows it scrolls.
	void ColonistDetailsDialog::sizeToContent() {
		sitka::Rectangle&	  panel = *dialog.get()->panel().get();
		sitka::Context&	  context = *panel.getContext();
		const std::string shownTab = currentTab;
		float			  around = 0.0F;
		float			  tallest = 0.0F;
		const auto		  measure = [&](const DossierTab& tab) {
			   mountTab(tab.id);
			   feedTab();
			   context.layout();
			   around = panel.getSize().y - tabArea.get()->getSize().y;
			   if (const sitka::Component* view = tabView.get(); view != nullptr && tab.setsHeight) {
				   tallest = std::max(tallest, view->getBounds().height);
			   }
		};
		panel.setSize({kDialogWidth, sitka::kAuto});
		for (const DossierTab& tab : kTabs) {
			if (tab.id != shownTab && tab.setsHeight) {
				measure(tab);
			}
		}
		measure(*std::ranges::find_if(kTabs, [&shownTab](const DossierTab& tab) { return tab.id == shownTab; }));
		panel.setSize({kDialogWidth, around + kTabTopPad + tallest});
		sized = true;
	}

	void ColonistDetailsDialog::update(ecs::World& world, float deltaTime) {
		if (!isOpen()) {
			return;
		}
		const ColonistDetailsModel::UpdateType change = model.refresh(world, colonistId, deltaTime);
		if (!model.isValid()) {
			return;
		}
		if (LogTabView* tab = logTab.get()) {
			thoughtLog.refresh(world, colonistId);
			tab->update(thoughtLog);
		}
		if (!fresh && change == ColonistDetailsModel::UpdateType::None) {
			return;
		}
		const bool opened = std::exchange(fresh, false);
		// The title is the colonist's name; the kicker stays "Personnel File".
		if (dialog.get()->getTitle() != model.bio().name) {
			dialog.get()->setTitle(model.bio().name);
		}
		showHeader();
		if (opened && !sized) {
			sizeToContent();
		} else {
			feedTab();
		}
	}

	void ColonistDetailsDialog::showHeader() {
		const BioData& bio = model.bio();
		// An avatar's seed is fixed, so another colonist gets another avatar.
		if (avatar.get() == nullptr || avatarSeed != bio.name) {
			if (avatar.get() != nullptr) {
				avatarSlot.get()->removeChild(avatar);
			}
			avatarSeed = bio.name;
			avatar = avatarSlot.addChild<theme::Avatar>({.size = {kAvatarSize, kAvatarSize}, .seed = bio.name});
		}
		avatar.get()->setMood(bio.mood / 100.0F);
		ageStat.get()->setValue(bio.age);
		moodStat.get()->setValue(std::to_string(static_cast<int>(bio.mood)) + "%");
		moodStat.get()->setTone(bio.mood < 40.0F ? sitka::Tone::Danger : sitka::Tone::Positive);
	}

	// The mounted tab; the others aren't built. The Log tab is fed by update(), which builds its log only while it's shown.
	void ColonistDetailsDialog::feedTab() {
		if (!model.isValid()) {
			return;
		}
		if (BioTabView* tab = bioTab.get()) {
			tab->update(model.bio());
		}
		if (NeedsTabView* tab = needsTab.get()) {
			tab->update(model.needs());
		}
		if (SkillsTabView* tab = skillsTab.get()) {
			tab->update(SkillsData{});
		}
		if (SocialTabView* tab = socialTab.get()) {
			tab->update(model.social());
		}
		if (GearTabView* tab = gearTab.get()) {
			tab->update(model.gear());
		}
		if (MemoryTabView* tab = memoryTab.get()) {
			tab->update(model.memory());
		}
		if (TasksTabView* tab = tasksTab.get()) {
			tab->update(model.tasks());
		}
	}

} // namespace world_sim
