#pragma once

// CopyClothingMenu - the colonists one colonist's clothing setup can be copied to, as checked items, over a Copy button
// that does it to them all and closes.

#include <ecs/EntityID.h>

#include <sitka/components/Button.h>
#include <sitka/shapes/Rectangle.h>

#include <functional>
#include <string>
#include <vector>

namespace world_sim {

	class CopyClothingMenu : public sitka::Rectangle {
	  public:
		struct Person {
			ecs::EntityID id = 0;
			std::string	  name;

			bool operator==(const Person&) const = default;
		};

		struct Args {
			UI_COMMON_ARGS
			std::vector<Person>												 colonists; // at least one
			std::function<void(const std::vector<ecs::EntityID>& colonists)> onCopy;
		};

		explicit CopyClothingMenu(const Args& args);

		static sitka::Ref<CopyClothingMenu> open(sitka::Component& opener, const Args& args);

		[[nodiscard]] const char*	 typeName() const override { return "CopyClothingMenu"; }
		[[nodiscard]] sitka::StyleId themeStyle() const override;

	  protected:
		void							   onMount() override;
		[[nodiscard]] sitka::PointerEvents defaultPointerEvents() const override { return sitka::PointerEvents::Auto; }

	  private:
		void check(ecs::EntityID colonist, bool checked);

		std::vector<Person>												 colonists;
		std::function<void(const std::vector<ecs::EntityID>& colonists)> onCopy;
		std::vector<ecs::EntityID>										 chosen;
		sitka::Ref<sitka::Component>									 names;
		sitka::Ref<sitka::Button>										 copyButton;
	};

} // namespace world_sim
