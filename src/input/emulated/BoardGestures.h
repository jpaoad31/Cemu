#pragma once

// Emulated Balance Board "Gestures" (fork addition, see BALANCE_BOARD.md "Gestures").
//
// Bindable buttons that play the body movements Wii Fit U's detectors look for, with the shapes
// and timings derived from the game's code (~/temp/wii-fit-u/board/BOARD_INPUT_AUDIT.md §3).
// Everything is in 60 Hz frames (the game reads the board once per frame).
//
//   Jump        tap: Load 1.8 for 6 f, 0.4 for 8 f, back to 1 over 4 f (never near 0)
//   Squat       hold: down at 0.06/f to 0.6 and stay; release: up at 0.06/f to 1.15, settle to 1
//               at 0.03/f. A tap is a V (a knee bend), a hold a squat.
//   Bob         hold: a dip every 1/1.5 s: down at 0.08/f to 0.6, up at 0.08/f to 1.16, 3 f there,
//               back to 1 (the cycle in progress finishes after the release)
//   Left/Right foot   one held: Load 0.5 with the centre of balance on that foot; both: full,
//               centred; neither (after a foot key was used): off the board, for up to 2 s, then
//               standing again (so an unused binding never leaves the board empty)
//   Lift        with one foot: all the weight on that foot (Load 1)
//   March       hold: centre of balance +-0.45 (balanceWeight) alternating, 24 f per step, 2 f edges
//   Sprint      the same at 11 f per step (wins over March)
//   Circle CW / CCW   hold: centre of balance on a circle of radius 0.6 (the game's units), 2 rev/s
//   Sit         toggle: Load 0.8 (hips on the board)
//   Rock        hold: sitting, Load 0.7..0.95 at 1 Hz; the centre of balance 0.1 back during each
//               push (the rising part)
//
// Combination: transient gestures (Jump, Squat, Bob) add their deviation from 1 to the Load
// binding; the posture (feet, Sit, Rock) then scales it:
//   Load = (Load binding + sum of the transients' (value - 1)) x posture
// The centre-of-balance offsets (feet, March/Sprint, Circle, Rock) are added to the Balance
// bindings' centre of balance (in board units, (R-L)/W), clamped to the board. With no gesture
// active the result is exactly the bindings' Load and centre of balance.
//
// No Cemu dependencies (tested in InputExpressionTest.cpp).

#include <array>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>

namespace BoardGestures
{
	enum Gesture
	{
		kJump,
		kSquat,
		kBob,
		kLeftFoot,
		kRightFoot,
		kLift,
		kMarch,
		kSprint,
		kCircleCW,
		kCircleCCW,
		kSit,
		kRock,
		kCount,
	};

	// BalanceBoardController control ids: kFirstId + gesture
	constexpr uint64_t kFirstId = 130;
	constexpr uint64_t Id(Gesture g) { return kFirstId + (uint64_t)g; }
	std::string_view Name(Gesture g);

	constexpr double kFrameRate = 60.0;

	// the shapes (BOARD_INPUT_AUDIT.md §3 defaults)
	constexpr double kJumpPeak = 1.8, kJumpPeakFrames = 6, kJumpDip = 0.4, kJumpDipFrames = 8, kJumpReturnFrames = 4;
	constexpr double kSquatDepth = 0.6, kSquatRate = 0.06, kSquatOvershoot = 1.15, kSquatSettleRate = 0.03;
	constexpr double kBobHz = 1.5, kBobDepth = 0.6, kBobRate = 0.08, kBobPeak = 1.16, kBobPeakFrames = 3, kBobSettleRate = 0.04;
	constexpr double kFootLoad = 0.5, kFeetOffSeconds = 2.0;
	constexpr double kMarchAmplitude = 0.45, kMarchFrames = 24, kSprintFrames = 11, kMarchEdgeFrames = 2;
	constexpr double kGameCobScale = 1.65; // the game's centre of balance = (R-L)/W x 1.65
	constexpr double kCircleRadius = 0.6 / kGameCobScale, kCircleHz = 2.0;
	constexpr double kSitLoad = 0.8, kRockLow = 0.7, kRockHigh = 0.95, kRockHz = 1.0, kRockPushBack = 0.1;
	constexpr double kRockPushFrom = 0.2, kRockPushTo = 0.45; // part of the cycle (0 = the low point)

	struct Params
	{
		double foot_x = 27.0 / 43.0; // a foot's centre, board units (foot separation / 2 / 21.5 cm)
	};

	struct Output
	{
		double load_add = 0;   // transients: sum of (value - 1)
		double load_scale = 1; // posture
		double x = 0, y = 0;   // centre-of-balance offset, board units (x right, y front)
		uint32_t active = 0;   // bit per gesture doing something now
	};
	std::string ActiveText(uint32_t active); // "March + Jump", empty if none

	class Engine
	{
	public:
		// seconds: monotonic time; down: each gesture's binding. Thread-safe.
		Output update(double seconds, const std::array<bool, kCount>& down, const Params& params = {});

	private:
		std::mutex m_mutex;
		bool m_started = false;
		double m_last = 0;
		std::array<bool, kCount> m_down{};
		std::array<double, kCount> m_pressed_at{};
		double m_jump_at = -1e9;
		// squat
		double m_squat = 1;
		bool m_squat_rising = false, m_squat_settling = false;
		// bob: the start of the running sequence (-1: none)
		double m_bob_from = -1;
		double m_bob_cycle = 0; // the cycle the key was last held in
		// feet
		bool m_feet_engaged = false;
		double m_feet_last = 0;
		bool m_sit = false;
		double m_march_from = 0, m_circle_from = 0, m_rock_from = 0;
	};

	struct Composed
	{
		double load = 1;
		double x = 0, y = 0;
	};
	// the bindings' Load and centre of balance (board units) with the gestures on top
	Composed Compose(double binding_load, double x, double y, const Output& gestures);

	// value of the Jump waveform f frames after the press (1 outside it)
	double JumpValue(double frames);
	// value of one Bob cycle f frames into it (1 after the active part)
	double BobValue(double frames);
	double BobActiveFrames(); // length of the dip-and-peak part of a cycle
}
