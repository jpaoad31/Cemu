#pragma once

// The emulated Balance Board's "Weight" group (fork addition, see BALANCE_BOARD.md "Bindable weight").
//
// Two analogue controls with binding expressions (InputExpression.h), evaluated every update:
// - Load: a multiplier on the Weight setting. Unbound = exactly 1 (the full weight). E.g.
//     1 + 0.32 * `Trackpad Pressure`        (pressure 0 = full weight)
//     0.1 + 0.5 * `Trackpad Pressure`       (Water Gun: a resting foot, pressing fires)
// - Load offset: kilograms added to that. Unbound = 0.
// Total on the board = clamp(weight x Load + offset, 0, 250 kg) (BalanceBoardMath::LoadedWeight),
// with the Gestures (BoardGestures.h) combined into Load first; stepping off still gives 0.
// Real boards ignore both. No Cemu dependencies.

#include <cstdint>

namespace BoardLoad
{
	// BalanceBoardController control ids (out of the 1..kButtonId_Max button loops, like the mouse groups)
	constexpr uint64_t kLoad = 120;
	constexpr uint64_t kLoadOffset = 121;

	// the Load bar's range (the expression may give more; the total is clamped anyway)
	constexpr double kLoadDisplayMax = 2.0;
}
