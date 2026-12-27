#include "PlacementMode.h"

#include <cedar/utils/Log.h>
#include <ecs/PointText.h>

namespace world_sim {

PlacementMode::PlacementMode(const Args& args)
	: m_onPlace(args.onPlace) {}

void PlacementMode::selectItem(const std::string& defName, uint32_t turnQuanta, AfterPlacing after) {
	if (m_state != PlacementState::None) {
		return;
	}
	if (defName.empty()) {
		return;
	}
	m_selectedDefName = defName;
	m_ghostPosition = {};
	m_ghostTurnQuanta = turnQuanta;
	m_afterPlacing = after;
	m_state = PlacementState::Placing;
	// Invalid until the first ghost update reports a placeable spot under the cursor.
	m_isValidPlacement = false;
	LOG_DEBUG(Game, "PlacementMode: selected '%s' for placement", defName.c_str());
}

void PlacementMode::cancel() {
	if (m_state == PlacementState::None) {
		return;
	}
	LOG_DEBUG(Game, "PlacementMode: cancelled");
	m_state = PlacementState::None;
	m_selectedDefName.clear();
	m_isValidPlacement = false;
}

void PlacementMode::updateGhost(world::WorldPoint point, uint32_t turnQuanta, bool valid) {
	m_ghostPosition = point;
	m_ghostTurnQuanta = turnQuanta;
	m_isValidPlacement = valid;
}

bool PlacementMode::tryPlace() {
	if (m_state != PlacementState::Placing) {
		return false;
	}

	if (!m_isValidPlacement) {
		LOG_DEBUG(Game, "PlacementMode: invalid placement position");
		return false;
	}
	if (!m_onPlace) {
		LOG_WARNING(Game, "PlacementMode: no place callback registered");
		return false;
	}

	LOG_DEBUG(
		Game, "PlacementMode: placing '%s' at %s turned %u quanta", m_selectedDefName.c_str(), ecs::pointText(m_ghostPosition).c_str(),
		m_ghostTurnQuanta
	);

	m_onPlace(m_selectedDefName, m_ghostPosition, m_ghostTurnQuanta);

	if (m_afterPlacing == AfterPlacing::PlaceAnother) {
		// The spot is taken now, until the next ghost update says otherwise.
		m_isValidPlacement = false;
		return true;
	}

	// Return to normal state after placing
	m_state = PlacementState::None;
	m_selectedDefName.clear();
	return true;
}

} // namespace world_sim
