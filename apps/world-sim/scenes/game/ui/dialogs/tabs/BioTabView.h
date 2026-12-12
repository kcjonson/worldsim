#pragma once

// BioTabView - the dossier's Bio tab: the background paragraph, a Traits divider over the traits, and
// what the colonist is doing now, in the accent.

#include <sitka/Component.h>
#include <sitka/shapes/Text.h>

#include <string>
#include <vector>

namespace world_sim {

	struct BioData {
		std::string				 name;
		std::string				 age = "--"; // until there is an age system
		std::vector<std::string> traits;
		std::string				 background = "No background";
		float					 mood = 100.0F; // 0-100
		std::string				 moodLabel;		// band name from the mood config, e.g. "Content"
		std::string				 currentTask;	// "Going to food", "Re-routing"
	};

	class BioTabView : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
		};

		void update(const BioData& data);

		[[nodiscard]] const char* typeName() const override { return "BioTabView"; }

	  protected:
		void onMount() override;

	  private:
		sitka::Ref<sitka::Text> background;
		sitka::Ref<sitka::Text> traits;
		sitka::Ref<sitka::Text> currently;
	};

} // namespace world_sim
