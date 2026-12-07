#pragma once

// The Remote GamePad's motion: INPUT packets -> the MotionSample the emulated GamePad reads.
// (Header only; the standalone RemoteGamePadProtocolTest.cpp uses it.)
//
// With an attitude (orientation valid: CoreMotion's deviceMotion.attitude, gravity-anchored by the
// phone), the GamePad orientation (VPAD angle and dir) IS that attitude, turned into the handler's
// frame with a heading reference (MotionAttitude::Anchor): nothing is integrated, so tilt cannot
// drift and the heading only moves as much as the phone's own heading does. The reference is set
// on the first sample, when the phone's recentre counter changes (its Recentre button, or a
// restarted motion reference) and on a "recentre" binding (RequestRecentre).
// Without one (a phone that doesn't send it), the gyro is integrated by Mahony fusion as before.

#include "input/api/RemoteGamePad/RemoteGamePadProtocol.h"
#include "input/motion/MotionAttitude.h"
#include "input/motion/MotionHandler.h"

#include <algorithm>

namespace RemoteGamePad
{
	class MotionTracker
	{
	public:
		enum class Mode
		{
			None,
			Attitude,  // the phone's attitude
			Integrate, // the gyro, Mahony fusion
		};

		// a new phone: everything, including the heading reference
		void Reset() { *this = {}; }

		// the same phone from another address: only the integration step restarts
		void ResetTiming() { m_last_ts = 0; }

		// a recentre from Cemu's side (a binding): applied with the next motion sample
		void RequestRecentre() { m_recentre_requested = true; }

		// true when the motion sample changed
		bool OnInput(const Input& in)
		{
			if (!in.motion_valid())
				return false;
			const uint64_t ts = (in.has_motion_ext && in.motion_timestamp_us != 0) ? in.motion_timestamp_us : in.timestamp_us;
			const auto m = ToMotionHandlerFrame(in.gyro, in.accel);
			bool recentre = m_recentre_requested;
			m_recentre_requested = false;
			if (in.has_motion_ext)
			{
				if (m_have_count && in.recentre_count != m_recentre_count)
					recentre = true;
				m_have_count = true;
				m_recentre_count = in.recentre_count;
				m_heading = in.heading;
			}

			if (in.orientation_valid())
			{
				const MotionAttitude::Quat qg{in.orientation[0], in.orientation[1], in.orientation[2], in.orientation[3]};
				if (recentre || !m_anchor.IsSet() || m_mode != Mode::Attitude)
				{
					m_anchor.Recentre(qg);
					m_recentres++;
				}
				m_mode = Mode::Attitude;
				m_handler.processAttitudeSample(m.gx, m.gy, m.gz, m.ax, m.ay, m.az, m_anchor.Apply(qg));
				m_last_ts = ts;
				m_sample = m_handler.getMotionSample();
				return true;
			}

			// no attitude: integrate the gyro with the sample timestamps (a repeated sample, same
			// timestamp, isn't integrated twice)
			bool changed = false;
			if (m_mode == Mode::Attitude)
				m_last_ts = 0;
			m_mode = Mode::Integrate;
			if (m_last_ts != 0 && ts > m_last_ts)
			{
				const float dt = std::min((float)(ts - m_last_ts) / 1000000.0f, 0.1f); // after a gap, no huge step
				m_handler.processMotionSample(dt, m.gx, m.gy, m.gz, m.ax, m.ay, m.az);
				changed = true;
			}
			if (recentre)
			{
				m_handler.recentreYaw();
				m_recentres++;
				changed = true;
			}
			if (ts > m_last_ts || ts + 10000000 < m_last_ts)
				m_last_ts = ts; // forward, or the sender's clock restarted
			if (changed)
				m_sample = m_handler.getMotionSample();
			return changed;
		}

		const MotionSample& sample() const { return m_sample; }
		Mode mode() const { return m_mode; }
		uint8_t heading() const { return m_heading; }
		bool has_heading_info() const { return m_have_count; }
		uint32_t recentres() const { return m_recentres; }
		// for tests: the handler quaternion (w, x, y, z)
		MotionAttitude::Quat quaternion() const
		{
			MotionSample s = m_sample;
			float q[4];
			s.getQuaternion(q);
			return {q[0], q[1], q[2], q[3]};
		}

	private:
		WiiUMotionHandler m_handler{};
		MotionSample m_sample{};
		MotionAttitude::Anchor m_anchor{};
		Mode m_mode = Mode::None;
		uint64_t m_last_ts = 0;
		bool m_have_count = false;
		uint8_t m_recentre_count = 0;
		uint8_t m_heading = kHeadingGyro;
		bool m_recentre_requested = false;
		uint32_t m_recentres = 0;
	};
}
