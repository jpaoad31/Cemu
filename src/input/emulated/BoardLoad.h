#pragma once

// The emulated Balance Board's "Weight" group (fork addition, see BALANCE_BOARD.md "Bindable weight").
//
// Two analogue controls with binding expressions (InputExpression.h), evaluated every update:
// - Load: a multiplier on the Weight setting. Unbound = 1 (the full weight). E.g.
//     1 - 0.4 * `Space`                      hold Space: 60% of the weight
//     1 - 0.4 * `Space` + 0.5 * `B`          ... and B: 150% (a landing)
// - Load offset: kilograms added to that. Unbound = 0. E.g. 10 * `K`.
// Total on the board = clamp(weight x Load + offset, 0, 250 kg); stepping off still gives 0
// (BalanceBoardMath::LoadedWeight). The centre of balance is unchanged. Real boards ignore both.
//
// This file has the control ids and the one-click presets the board tab writes into Load: each
// preset is a term added to "1" (or to the current expression). No Cemu dependencies (tested in
// InputExpressionTest.cpp).

#include <cstdint>
#include <string>
#include <string_view>

namespace BoardLoad
{
	// BalanceBoardController control ids (out of the 1..kButtonId_Max button loops, like the mouse groups)
	constexpr uint64_t kLoad = 120;
	constexpr uint64_t kLoadOffset = 121;

	// the Load bar's range (the expression may give more; the total is clamped anyway)
	constexpr double kLoadDisplayMax = 2.0;

	// Jump: about 0 for kJumpAirSeconds after the press, then kJumpLandingExtra more (a landing
	// spike) for kJumpLandingSeconds, then back
	constexpr double kJumpAirSeconds = 0.3;
	constexpr double kJumpLandingSeconds = 0.15;
	constexpr double kJumpLandingExtra = 0.5;
	// Bob: while held, between (100 - depth)% and 100% at kBobHz (a triangle wave)
	constexpr double kBobHz = 1.5;
	constexpr int kBobDepthPercent = 40;

	// the terms; input is an input as written in an expression (`Space`, `Keyboard/keyboard:Space`)
	// " - 0.4 * `Space`": lighter by percent while held (the input's value: a trigger gives part of it)
	std::string LighterTerm(std::string_view input, int percent);
	// " + 0.5 * `Space`"
	std::string HeavierTerm(std::string_view input, int percent);
	// " - pulse(in, 0.3) + 0.5 * (pulse(in, 0.45) - pulse(in, 0.3))"
	std::string JumpTerm(std::string_view input);
	// " - 0.4 * in * abs(2 * timer(0.667) - 1)"
	std::string BobTerm(std::string_view input, int depth_percent = kBobDepthPercent, double hz = kBobHz);

	// "1" + term for an empty Load, else (current) + term
	std::string AddTerm(std::string_view current, std::string_view term);

	// the Keyboard/Mouse preset's Load: Space 60% while held, U jump, B bob
	std::string KeyboardDefaultLoad();
}
