#include "input/emulated/BoardLoad.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace BoardLoad
{
	namespace
	{
		std::string number(double v)
		{
			char buf[32];
			std::snprintf(buf, sizeof(buf), "%g", v);
			return buf;
		}

		std::string fraction(int percent)
		{
			return number(std::clamp(percent, 0, 1000) / 100.0);
		}

		std::string_view trim(std::string_view s)
		{
			while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\n'))
				s.remove_prefix(1);
			while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\n'))
				s.remove_suffix(1);
			return s;
		}
	}

	std::string LighterTerm(std::string_view input, int percent)
	{
		return " - " + fraction(percent) + " * " + std::string(input);
	}

	std::string HeavierTerm(std::string_view input, int percent)
	{
		return " + " + fraction(percent) + " * " + std::string(input);
	}

	std::string JumpTerm(std::string_view input)
	{
		const std::string in(input);
		const std::string air = "pulse(" + in + ", " + number(kJumpAirSeconds) + ")";
		const std::string landed = "pulse(" + in + ", " + number(kJumpAirSeconds + kJumpLandingSeconds) + ")";
		return " - " + air + " + " + number(kJumpLandingExtra) + " * (" + landed + " - " + air + ")";
	}

	std::string BobTerm(std::string_view input, int depth_percent, double hz)
	{
		const double period = hz > 0 ? std::round(1000.0 / hz) / 1000.0 : 1.0;
		return " - " + fraction(depth_percent) + " * " + std::string(input) + " * abs(2 * timer(" + number(period) + ") - 1)";
	}

	std::string AddTerm(std::string_view current, std::string_view term)
	{
		current = trim(current);
		if (current.empty())
			return "1" + std::string(term);
		return "(" + std::string(current) + ")" + std::string(term);
	}

	std::string KeyboardDefaultLoad()
	{
		std::string load = AddTerm({}, LighterTerm("`Space`", 40));
		load = AddTerm(load, JumpTerm("`U`"));
		return AddTerm(load, BobTerm("`B`"));
	}
}
