#include "TypeTicks.h"

#include <algorithm>
#include <array>
#include <cstddef>

namespace outfits {

	namespace {

		bool isAtOrAbove(const TypePath& above, std::span<const std::string> branches, std::string_view garment) {
			if (!above.garment.empty()) {
				return above.garment == garment;
			}
			return above.branches.size() <= branches.size() && std::ranges::equal(above.branches, branches.first(above.branches.size()));
		}

	} // namespace

	TypeTicks TypeTicks::startOf(assets::ClothingSlot slot) {
		using enum assets::ClothingSlot;
		constexpr std::array kDontJustComeOff{Underwear, Tops, Bottoms, Footwear};
		TypeTicks			 ticks;
		ticks.mark({}, true);
		ticks.setNothing(std::ranges::find(kDontJustComeOff, slot) == kDontJustComeOff.end());
		return ticks;
	}

	void TypeTicks::set(const TypePath& at, bool ticked, const assets::GarmentType& types) {
		mark(at, ticked);
		settle(types, {});
	}

	TypeTicks::Under TypeTicks::settle(const assets::GarmentType& type, const TypePath& at) {
		Under under;
		for (const assets::GarmentType& child : type.children) {
			if (child.garment.empty()) {
				TypePath branch = at;
				branch.branches.push_back(child.name);
				const Under inBranch = settle(child, branch);
				under.anyTicked = under.anyTicked || inBranch.anyTicked;
				under.anyUnticked = under.anyUnticked || inBranch.anyUnticked;
			} else {
				const bool ticked = includes(at.branches, child.garment);
				under.anyTicked = under.anyTicked || ticked;
				under.anyUnticked = under.anyUnticked || !ticked;
			}
		}
		if (under.anyTicked != under.anyUnticked) {
			mark(at, under.anyTicked);
		}
		return under;
	}

	void TypeTicks::mark(const TypePath& at, bool ticked) {
		std::erase_if(marks, [&](const Mark& mark) { return isAtOrAbove(at, mark.at.branches, mark.at.garment); });
		if (includes(at.branches, at.garment) != ticked) {
			marks.push_back({.at = at, .ticked = ticked});
		}
	}

	bool TypeTicks::includes(std::span<const std::string> branches, std::string_view garment) const {
		const Mark* nearest = nullptr;
		for (const Mark& mark : marks) {
			if (!isAtOrAbove(mark.at, branches, garment)) {
				continue;
			}
			if (!mark.at.garment.empty()) {
				return mark.ticked;
			}
			if (nearest == nullptr || mark.at.branches.size() > nearest->at.branches.size()) {
				nearest = &mark;
			}
		}
		return nearest != nullptr && nearest->ticked;
	}

	TickState TypeTicks::stateOf(const TypePath& at) const {
		const bool ticked = includes(at.branches, at.garment);
		const bool mixed = std::ranges::any_of(marks, [&](const Mark& mark) {
			return mark.ticked != ticked && isAtOrAbove(at, mark.at.branches, mark.at.garment);
		});
		return mixed ? TickState::Mixed : ticked ? TickState::Ticked : TickState::Unticked;
	}

	bool TypeTicks::noneTicked() const {
		return !isNothingTicked && std::ranges::none_of(marks, &Mark::ticked);
	}

} // namespace outfits
