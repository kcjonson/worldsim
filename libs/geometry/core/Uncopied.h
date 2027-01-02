#pragma once

namespace geometry {

	// What its owner works in and keeps only to save allocating it again: a copy of the owner starts without.
	template <typename Scratch>
	struct Uncopied : Scratch {
		Uncopied() = default;
		Uncopied(const Uncopied& /*other*/)
			: Scratch() {}
		Uncopied(Uncopied&&) noexcept = default;
		Uncopied& operator=(const Uncopied& /*other*/) { return *this; }
		Uncopied& operator=(Uncopied&&) noexcept = default;
		~Uncopied() = default;
	};

} // namespace geometry
