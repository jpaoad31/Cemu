#include "input/emulated/BoardGestures.h"

#include <algorithm>
#include <cmath>

namespace BoardGestures
{
	namespace
	{
		constexpr double kPi = 3.14159265358979323846;
	}

	std::string_view Name(Gesture g)
	{
		switch (g)
		{
		case kJump: return "Jump";
		case kSquat: return "Squat";
		case kBob: return "Bob";
		case kLeftFoot: return "Left foot";
		case kRightFoot: return "Right foot";
		case kLift: return "Lift";
		case kMarch: return "March";
		case kSprint: return "Sprint";
		case kCircleCW: return "Circle (clockwise)";
		case kCircleCCW: return "Circle (counter-clockwise)";
		case kSit: return "Sit (toggle)";
		case kRock: return "Rock";
		default: return "";
		}
	}

	std::string ActiveText(uint32_t active)
	{
		std::string text;
		for (int g = 0; g < kCount; g++)
		{
			if (!(active & (1u << g)))
				continue;
			if (!text.empty())
				text += " + ";
			text += g == kSit ? std::string("Sit") : std::string(Name((Gesture)g));
		}
		return text;
	}

	double JumpValue(double f)
	{
		if (f < 0)
			return 1;
		if (f < kJumpPeakFrames)
			return kJumpPeak;
		f -= kJumpPeakFrames;
		if (f < kJumpDipFrames)
			return kJumpDip;
		f -= kJumpDipFrames;
		if (f < kJumpReturnFrames)
			return kJumpDip + (1.0 - kJumpDip) * (f / kJumpReturnFrames);
		return 1;
	}

	double BobActiveFrames()
	{
		return (1.0 - kBobDepth) / kBobRate + (kBobPeak - kBobDepth) / kBobRate + kBobPeakFrames + (kBobPeak - 1.0) / kBobSettleRate;
	}

	double BobValue(double f)
	{
		const double down = (1.0 - kBobDepth) / kBobRate;     // 5 f
		const double up = (kBobPeak - kBobDepth) / kBobRate;  // 7 f
		const double settle = (kBobPeak - 1.0) / kBobSettleRate; // 4 f
		if (f < 0)
			return 1;
		if (f < down)
			return 1.0 - kBobRate * f;
		f -= down;
		if (f < up)
			return kBobDepth + kBobRate * f;
		f -= up;
		if (f < kBobPeakFrames)
			return kBobPeak;
		f -= kBobPeakFrames;
		if (f < settle)
			return kBobPeak - kBobSettleRate * f;
		return 1;
	}

	Output Engine::update(double t, const std::array<bool, kCount>& down, const Params& params)
	{
		std::scoped_lock lock(m_mutex);
		Output out;
		const double dt_frames = m_started ? std::clamp((t - m_last) * kFrameRate, 0.0, 10.0) : 0.0;
		if (!m_started || t >= m_last)
			m_last = t;
		m_started = true;

		std::array<bool, kCount> rising{};
		for (int g = 0; g < kCount; g++)
		{
			rising[g] = down[g] && !m_down[g];
			if (rising[g])
				m_pressed_at[g] = t;
		}
		m_down = down;
		const auto frames_since = [&](double since) { return (t - since) * kFrameRate; };
		const auto set_active = [&](Gesture g) { out.active |= 1u << g; };

		// ---- transients ----
		if (rising[kJump])
			m_jump_at = t;
		{
			const double f = frames_since(m_jump_at);
			const double v = JumpValue(f);
			if (f >= 0 && f < kJumpPeakFrames + kJumpDipFrames + kJumpReturnFrames)
			{
				out.load_add += v - 1.0;
				set_active(kJump);
			}
		}

		if (down[kSquat])
		{
			m_squat = std::max(kSquatDepth, m_squat - kSquatRate * dt_frames);
			m_squat_rising = true;
			m_squat_settling = false;
		}
		else if (m_squat_rising)
		{
			m_squat += kSquatRate * dt_frames;
			if (m_squat >= kSquatOvershoot)
			{
				m_squat = kSquatOvershoot;
				m_squat_rising = false;
				m_squat_settling = true;
			}
		}
		else if (m_squat_settling)
		{
			m_squat -= kSquatSettleRate * dt_frames;
			if (m_squat <= 1.0)
			{
				m_squat = 1.0;
				m_squat_settling = false;
			}
		}
		if (m_squat != 1.0 || down[kSquat])
		{
			out.load_add += m_squat - 1.0;
			set_active(kSquat);
		}

		{
			const double period = kFrameRate / kBobHz;
			if (down[kBob] && m_bob_from < 0)
				m_bob_from = t;
			if (m_bob_from >= 0)
			{
				const double f = frames_since(m_bob_from);
				const double in_cycle = std::fmod(f, period);
				const double cycle = std::floor(f / period);
				if (down[kBob])
					m_bob_cycle = cycle;
				// after the release the cycle in progress finishes, then nothing
				else if (cycle > m_bob_cycle || in_cycle >= BobActiveFrames())
					m_bob_from = -1;
				if (m_bob_from >= 0)
				{
					out.load_add += BobValue(in_cycle) - 1.0;
					set_active(kBob);
				}
			}
		}

		// ---- posture ----
		const bool left = down[kLeftFoot], right = down[kRightFoot];
		if (left || right)
		{
			m_feet_engaged = true;
			m_feet_last = t;
		}
		if (left && right)
		{
			set_active(kLeftFoot);
			set_active(kRightFoot);
		}
		else if (left || right)
		{
			const bool lift = down[kLift];
			out.load_scale *= lift ? 1.0 : kFootLoad;
			out.x += (left ? -1.0 : 1.0) * params.foot_x;
			set_active(left ? kLeftFoot : kRightFoot);
			if (lift)
				set_active(kLift);
		}
		else if (m_feet_engaged)
		{
			if (t - m_feet_last < kFeetOffSeconds)
				out.load_scale = 0; // off the board
			else
				m_feet_engaged = false;
		}

		if (rising[kSit])
			m_sit = !m_sit;
		if (rising[kRock])
			m_rock_from = t;
		if (down[kRock])
		{
			const double phase = std::fmod((t - m_rock_from) * kRockHz, 1.0);
			const double mid = (kRockLow + kRockHigh) * 0.5, half = (kRockHigh - kRockLow) * 0.5;
			out.load_scale *= mid - half * std::cos(2 * kPi * phase);
			if (phase >= kRockPushFrom && phase < kRockPushTo)
				out.y -= kRockPushBack;
			set_active(kRock);
		}
		else if (m_sit)
		{
			out.load_scale *= kSitLoad;
			set_active(kSit);
		}

		// ---- centre of balance ----
		if (rising[kMarch] || rising[kSprint])
			m_march_from = t;
		if (down[kMarch] || down[kSprint])
		{
			const double step = down[kSprint] ? kSprintFrames : kMarchFrames;
			const double f = frames_since(m_march_from);
			const double index = std::floor(f / step);
			const double in_step = f - index * step;
			const double side = std::fmod(index, 2.0) == 0 ? -1.0 : 1.0; // left first
			const double previous = index == 0 ? 0.0 : -side;
			const double k = std::min(1.0, (in_step + 1.0) / kMarchEdgeFrames);
			out.x += kMarchAmplitude * (previous + (side - previous) * k);
			set_active(down[kSprint] ? kSprint : kMarch);
		}

		const bool cw = down[kCircleCW], ccw = down[kCircleCCW];
		if ((rising[kCircleCW] && cw) || (rising[kCircleCCW] && ccw))
			m_circle_from = t;
		if (cw != ccw)
		{
			// starts at the front; clockwise seen from above goes front -> right
			const double angle = 2 * kPi * kCircleHz * (t - m_circle_from);
			out.x += kCircleRadius * std::sin(angle) * (cw ? 1.0 : -1.0);
			out.y += kCircleRadius * std::cos(angle);
			set_active(cw ? kCircleCW : kCircleCCW);
		}
		return out;
	}

	Composed Compose(double binding_load, double x, double y, const Output& g)
	{
		Composed c;
		c.load = (binding_load + g.load_add) * g.load_scale;
		c.x = std::clamp(x + g.x, -1.0, 1.0);
		c.y = std::clamp(y + g.y, -1.0, 1.0);
		return c;
	}
}
