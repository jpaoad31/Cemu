#pragma once
#include "Mahony.h"
#include "MotionAttitude.h"
#include "MotionSample.h"

// utility class to translate external motion input (DSU, SDL GamePad sensors) into the values expected by VPAD API (and maybe others in the future)
class WiiUMotionHandler
{
public:
	// gyro is in radians/sec
	void processMotionSample(
		float deltaTime,
		float gx, float gy, float gz,
		float accx, float accy, float accz)
	{
		m_gyro[0] = gx;
		m_gyro[1] = gy;
		m_gyro[2] = gz;
		m_prevAcc[0] = m_acc[0];
		m_prevAcc[1] = m_acc[1];
		m_prevAcc[2] = m_acc[2];
		m_acc[0] = accx;
		m_acc[1] = accy;
		m_acc[2] = accz;
		// integrate acc and gyro samples into IMU
		m_attitudeMode = false;
		m_imu.updateIMU(deltaTime, gx, gy, gz, accx, accy, accz);
		updateOrientation();
	}

	// fork: a device that measures its own gravity-anchored attitude (Remote GamePad). The
	// orientation (VPAD angle and dir) is that attitude, q = handler body -> handler world (see
	// MotionAttitude.h), not the integrated gyro, so it cannot drift; gyro and accel are reported
	// as given (the device's bias-corrected rate), without Mahony's bias estimate.
	void processAttitudeSample(
		float gx, float gy, float gz,
		float accx, float accy, float accz,
		const MotionAttitude::Quat& q)
	{
		m_gyro[0] = gx;
		m_gyro[1] = gy;
		m_gyro[2] = gz;
		m_prevAcc[0] = m_acc[0];
		m_prevAcc[1] = m_acc[1];
		m_prevAcc[2] = m_acc[2];
		m_acc[0] = accx;
		m_acc[1] = accy;
		m_acc[2] = accz;
		m_attitudeMode = true;
		m_imu.setQuaternion(q.w, q.x, q.y, q.z);
		updateOrientation();
	}

	// fork: recentre the heading of the integrated orientation (the gyro path): the pad's current
	// direction becomes straight ahead, tilt unchanged. (Attitude devices recentre at the source.)
	void recentreYaw()
	{
		float q[4];
		m_imu.getQuaternion(q);
		const auto r = MotionAttitude::RecentreHandlerYaw({q[0], q[1], q[2], q[3]});
		m_imu.setQuaternion(r.w, r.x, r.y, r.z, true);
		updateOrientation();
	}

	bool isAttitudeMode() const { return m_attitudeMode; }

	MotionSample getMotionSample()
	{
		float q[4];
		m_imu.getQuaternion(q);
		float gBias[3]{};
		if (!m_attitudeMode)
			m_imu.getGyroBias(gBias);
		float gyroDebiased[3];
		gyroDebiased[0] = m_gyro[0] - gBias[0];
		gyroDebiased[1] = m_gyro[1] - gBias[1];
		gyroDebiased[2] = m_gyro[2] - gBias[2];
		return MotionSample(m_acc, MotionSample::calculateAccAcceleration(m_prevAcc, m_acc), gyroDebiased, m_orientation, q);
	}
private:
	void updateOrientation()
	{
		// get orientation from IMU
		m_orientation[0] = _radToOrientation(-m_imu.getYawRadians()) - 0.50f;
		m_orientation[1] = _radToOrientation(-m_imu.getPitchRadians()) - 0.50f;
		m_orientation[2] = _radToOrientation(m_imu.getRollRadians());
	}

	// VPAD orientation unit is 1.0 = one revolution around the axis
	float _radToOrientation(float rad)
	{
		return rad / (2.0f * 3.14159265f);
	}

	MahonySensorFusion m_imu;
	// state
	float m_gyro[3]{};
	float m_acc[3]{};
	float m_prevAcc[3]{};
	bool m_attitudeMode = false;
	// calculated values
	float m_orientation[3]{};
};