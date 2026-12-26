#pragma once

// ClothingFigure - a figure standing and facing the viewer in what is worn, by the mesh the world draws people with: the
// colonist on the dossier's Equipped tab, a dummy where an outfit is made. It goes between ClothingSlotBoxes' columns and
// fills them. One scale for every body, so a tall one is taller here too. Built when who it shows or the loaded
// definitions change.

#include <ecs/components/Body.h>
#include <ecs/figure/WornLooks.h>
#include <world/rendering/FigureStage.h>

#include <sitka/Component.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace world_sim {

	// Who stands there: a figure def, and the person of it. None of a body or of worn is the def's own.
	struct ClothingPerson {
		std::string					  defName;
		std::optional<ecs::Body>	  body;
		std::optional<ecs::WornLooks> worn;
		bool						  isDummy = false; // nobody: the def's own body in plain grey, with no face and no hair

		bool operator==(const ClothingPerson&) const = default;
	};

	class ClothingFigure : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
		};

		[[nodiscard]] const char* typeName() const override { return "ClothingFigure"; }

		void show(const ClothingPerson& value);

	  protected:
		void onMount() override;
		void render() override;

	  private:
		void build(const assets::AssetRegistry& registry);

		ClothingPerson							 person;
		std::optional<worldview::StagedFigure>	 shown;
		worldview::StageBox						 box;
		std::string								 boxDef;	 // the figure def `box` and `dummy` are of
		std::shared_ptr<const assets::FigureDef> dummy;		 // null until a dummy is shown
		std::optional<uint64_t>					 generation; // the registry's when all of it was built
	};

} // namespace world_sim
