#pragma once

// Orientation from a device that measures its own gravity-anchored attitude (the Remote GamePad:
// CoreMotion's deviceMotion.attitude), turned into the quaternion WiiUMotionHandler keeps (the one
// Mahony fusion would converge to for the same pose), and the yaw-only "recentre". Fork addition;
// no Cemu dependencies so the standalone tests can use it (RemoteGamePadProtocolTest.cpp).
//
// Frames:
// - GamePad frame (protocol): +X right, +Y towards the top edge, +Z out of the screen.
// - Device reference frame: what the device's attitude maps into; Z up (CoreMotion's
//   xArbitrary(Corrected)ZVertical), the heading of X arbitrary.
// - Handler body frame (what WiiUMotionHandler::processMotionSample gets, the SDL path's frame):
//   h = (gp.x, -gp.z, gp.y), a +90 degree rotation about X (RemoteGamePad::ToMotionHandlerFrame).
// - Handler world frame (Mahony's world: its quaternion maps body vectors into it): X right, Y
//   towards the player, Z down (the accelerometer it is anchored to reads gravity, pointing down).
//   Mahony's start pose, Rx(+90), is the GamePad lying face up with its top edge pointing away from
//   the player (-Y); the VPAD attitude (dir) is then the identity.

#include <cmath>

namespace MotionAttitude
{
	constexpr float kPi = 3.14159265358979f;

	struct Quat
	{
		float w = 1, x = 0, y = 0, z = 0;
	};

	struct Vec
	{
		float x = 0, y = 0, z = 0;
	};

	inline Quat Mul(const Quat& a, const Quat& b)
	{
		return {a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
				a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
				a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
				a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w};
	}

	inline Quat Conj(const Quat& q) { return {q.w, -q.x, -q.y, -q.z}; }

	inline Quat Normalized(const Quat& q)
	{
		const float n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
		if (!(n > 1e-6f) || !std::isfinite(n))
			return {};
		return {q.w / n, q.x / n, q.y / n, q.z / n};
	}

	// rotation by angle (radians, right-hand rule) about a unit axis
	inline Quat AxisAngle(float angle, float ax, float ay, float az)
	{
		const float s = std::sin(angle * 0.5f);
		return {std::cos(angle * 0.5f), ax * s, ay * s, az * s};
	}

	// q v q*
	inline Vec Rotate(const Quat& q, const Vec& v)
	{
		// v + 2w (u x v) + 2 u x (u x v)
		const Vec u{q.x, q.y, q.z};
		const Vec t{2 * (u.y * v.z - u.z * v.y), 2 * (u.z * v.x - u.x * v.z), 2 * (u.x * v.y - u.y * v.x)};
		return {v.x + q.w * t.x + (u.y * t.z - u.z * t.y),
				v.y + q.w * t.y + (u.z * t.x - u.x * t.z),
				v.z + q.w * t.z + (u.x * t.y - u.y * t.x)};
	}

	// Heading (radians about the vertical, atan2 of the horizontal components) of "away from the
	// player" for a GamePad attitude in a Z-up reference frame: the horizontal part of (top edge -
	// screen normal), so it is the top edge when the pad lies flat and "into the screen" when it is
	// held upright, and well defined in between.
	inline float GamePadHeading(const Quat& qg)
	{
		const Vec y = Rotate(qg, {0, 1, 0}), z = Rotate(qg, {0, 0, 1});
		const float hx = y.x - z.x, hy = y.y - z.y;
		if (hx * hx + hy * hy < 1e-6f)
		{
			// degenerate (top edge 45 degrees up, screen 45 degrees down): "right" turned left by 90
			const Vec x = Rotate(qg, {1, 0, 0});
			return std::atan2(x.y, x.x) + kPi / 2;
		}
		return std::atan2(hy, hx);
	}

	// GamePad attitude (GamePad frame -> Z-up reference frame) to the handler quaternion (handler
	// body -> handler world), after turning the reference frame by -yawOffset about the vertical:
	//   q = Rx(180) * Rz(-yawOffset) * qg * Rx(-90)
	inline Quat GamePadToHandler(const Quat& qg, float yawOffset)
	{
		const Quat flip{0, 1, 0, 0}; // Z up -> Z down (and Y -> -Y)
		const Quat yaw = AxisAngle(-yawOffset, 0, 0, 1);
		const Quat gpFromBody = AxisAngle(-kPi / 2, 1, 0, 0);
		return Normalized(Mul(Mul(flip, Mul(yaw, Normalized(qg))), gpFromBody));
	}

	// Heading reference for a device attitude. Tilt comes straight from the attitude (anchored to
	// gravity by the device); only the heading is relative: Recentre makes the current heading
	// "straight ahead" (the Mahony start heading), as when the controller is first connected.
	class Anchor
	{
	public:
		void Recentre(const Quat& qg)
		{
			m_offset = GamePadHeading(Normalized(qg)) - kPi / 2;
			m_set = true;
		}
		void Reset() { m_set = false; }
		bool IsSet() const { return m_set; }
		Quat Apply(const Quat& qg) const { return GamePadToHandler(qg, m_set ? m_offset : 0.0f); }

	private:
		float m_offset = 0;
		bool m_set = false;
	};

	// The same recentre on a handler quaternion (the gyro-integrating path, SDL/DSU): turns it about
	// the world vertical so the pad's "away" direction (top edge - screen normal; body (0, 1, 1))
	// points away from the player (-Y). Tilt is unchanged.
	inline Quat RecentreHandlerYaw(const Quat& qm)
	{
		const Vec a = Rotate(qm, {0, 1, 1});
		if (a.x * a.x + a.y * a.y < 1e-6f)
			return qm;
		const float phi = std::atan2(a.y, a.x);
		return Normalized(Mul(AxisAngle(-kPi / 2 - phi, 0, 0, 1), qm));
	}

	// Angle (radians) between the true and estimated down directions in the body: the tilt error.
	inline float TiltError(const Quat& truth, const Quat& est)
	{
		const Vec a = Rotate(Conj(truth), {0, 0, 1}), b = Rotate(Conj(est), {0, 0, 1});
		const float d = a.x * b.x + a.y * b.y + a.z * b.z;
		return std::acos(std::fmin(1.0f, std::fmax(-1.0f, d)));
	}

	// Heading difference (radians, -pi..pi) of the pad's "away" direction in the handler world.
	inline float YawError(const Quat& truth, const Quat& est)
	{
		const Vec a = Rotate(truth, {0, 1, 1}), b = Rotate(est, {0, 1, 1});
		float d = std::atan2(b.y, b.x) - std::atan2(a.y, a.x);
		while (d > kPi)
			d -= 2 * kPi;
		while (d < -kPi)
			d += 2 * kPi;
		return d;
	}
}
