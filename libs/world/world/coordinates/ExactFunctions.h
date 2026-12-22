#pragma once

// The functions that carry a point between two sheets (docs/technical/world-coordinates.md section 3): each to within
// an ulp or so of a double, and built from additions, products, quotients, and scaling by powers of two only, which IEEE
// 754 rounds the same way everywhere, so an answer is the same bits on every machine. foundation::det_math is as
// repeatable but promises one part in 10^9, which is millimetres on an Earth-sized cap. The logarithm is
// worldgen::naturalLog.

namespace world::exact {

	struct SineCosine {
		double sine = 0.0;
		double cosine = 1.0;
	};

	// e to the power x, for x from -700 to 700.
	double exponential(double x);

	// Of an angle in radians from -pi/4 to pi/4; the caller takes out the quarter turns, which it can do in integers.
	SineCosine sineCosine(double radians);

	// The angle in radians whose tangent is `ratio`, from -1 to 1.
	double arctangent(double ratio);

} // namespace world::exact
