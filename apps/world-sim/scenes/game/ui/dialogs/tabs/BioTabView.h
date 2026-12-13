#pragma once

// BioTabView - the dossier's Bio tab: the background paragraph, a Traits divider over the traits, a
// Tendencies divider over his tendencies, and what the colonist is doing now, in the accent.

#include <sitka/Component.h>
#include <sitka/shapes/Text.h>

#include <string>
#include <vector>

namespace world_sim {

	/// A low-mood behavior he has grown a tendency toward: its name ("Hoards") and how he earned it this season
	/// ("4 times this season"), empty when he has not picked it this season.
	struct TendencyLine {
		std::string name;
		std::string earned;

		bool operator==(const TendencyLine&) const = default;
	};

	struct BioData {
		std::string				  name;
		std::string				  age = "--"; // until there is an age system
		std::vector<std::string>  traits;
		std::string				  background = "No background";
		float					  mood = 100.0F; // 0-100
		std::string				  moodLabel;	 // band name from the mood config, e.g. "Content"
		std::string				  currentTask;	 // "Going to food", "Re-routing"
		std::vector<TendencyLine> tendencies;	 // strongest first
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
		sitka::Ref<sitka::Text>		 traits;
		sitka::Ref<sitka::Text>		 noTendencies;
		sitka::Ref<sitka::Component> tendencyRows;
		sitka::Ref<sitka::Text>		 currently;
	};

} // namespace world_sim
