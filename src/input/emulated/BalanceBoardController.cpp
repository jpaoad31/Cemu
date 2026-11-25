#include "input/emulated/BalanceBoardController.h"

#include "input/api/Controller.h"
#include "input/InputManager.h"
#include "input/emulated/MouseBindings.h"
#include <chrono>
#ifdef SUPPORTS_WIIMOTE
#include "input/api/Wiimote/NativeWiimoteController.h"
#endif

static_assert((uint64)BalanceBoardController::kButtonId_Balance_Up == (uint64)MouseBindings::kBalanceUp && (uint64)BalanceBoardController::kButtonId_Balance_Right == (uint64)MouseBindings::kBalanceRight,
	"MouseBindings uses BalanceBoardController's Balance ids");

BalanceBoardController::BalanceBoardController(size_t player_index)
	: WPADController(player_index, kDataFormat_BALANCE_CHECKER), m_ext_memory(BalanceBoardMath::BuildExtensionMemory())
{
}

uint32 BalanceBoardController::get_emulated_button_flag(uint32 id) const
{
	// the board's front (power) button is reported as A
	return id == kButtonId_Power ? kWPADButton_A : 0;
}

std::vector<std::pair<uint64, uint64>> BalanceBoardController::get_default_mapping(const std::shared_ptr<ControllerBase>& controller) const
{
	std::vector<std::pair<uint64, uint64>> mapping;
	switch (controller->api())
	{
	case InputAPI::Keyboard:
	{
		// O step off, P power (as Dolphin's emulated board). The balance comes from the Mouse
		// device's defaults or a stick
#if BOOST_OS_WINDOWS
		constexpr uint64 kKeyO = 'O', kKeyP = 'P';
#elif BOOST_OS_MACOS
		// macOS virtual key codes (kVK_ANSI_*)
		constexpr uint64 kKeyO = 0x1F, kKeyP = 0x23;
#else
		// GDK key values
		constexpr uint64 kKeyO = 'o', kKeyP = 'p';
#endif
		mapping =
		{
			{kButtonId_Power, kKeyP},
			{kButtonId_StepOffToggle, kKeyO},
		};
		break;
	}
	case InputAPI::SDLController:
		mapping =
		{
			{kButtonId_Power, kButton0},
			{kButtonId_Balance_Up, kAxisYN},
			{kButtonId_Balance_Down, kAxisYP},
			{kButtonId_Balance_Left, kAxisXN},
			{kButtonId_Balance_Right, kAxisXP},
			{kButtonId_StepOffToggle, kButton3},
		};
		break;
#ifdef SUPPORTS_WIIMOTE
	case InputAPI::Wiimote:
		// a real board: its front (power) button is its A button
		mapping =
		{
			{kButtonId_Power, kWiimoteButton_A},
		};
		break;
#endif
	case InputAPI::XInput:
		mapping =
		{
			{kButtonId_Power, kButton13},
			{kButtonId_Balance_Up, kAxisYP},
			{kButtonId_Balance_Down, kAxisYN},
			{kButtonId_Balance_Left, kAxisXN},
			{kButtonId_Balance_Right, kAxisXP},
			{kButtonId_StepOffToggle, kButton14},
		};
		break;
	default:
		break;
	}

	return mapping;
}

bool BalanceBoardController::is_balance_mapped() const
{
	for (uint64 id = kButtonId_Balance_Up; id <= kButtonId_Balance_Right; id++)
	{
		if (has_mapping(id))
			return true;
	}
	return false;
}

// The centre of balance from the Balance bindings (fork: the mouse no longer drives it implicitly
// when they are unbound; old profiles get the cursor as explicit bindings, see MouseBindings.h)
glm::vec2 BalanceBoardController::get_axis() const
{
	const auto left = get_axis_value(kButtonId_Balance_Left);
	const auto right = get_axis_value(kButtonId_Balance_Right);
	const auto up = get_axis_value(kButtonId_Balance_Up);
	const auto down = get_axis_value(kButtonId_Balance_Down);

	glm::vec2 result;
	result.x = (left > right) ? -left : right;
	result.y = (up > down) ? up : -down;
	// square gate like Dolphin's Balance stick
	result.x = std::clamp(result.x, -1.0f, 1.0f);
	result.y = std::clamp(result.y, -1.0f, 1.0f);
	return result;
}

void BalanceBoardController::update_step_off()
{
	const bool toggle_down = is_mapping_down(kButtonId_StepOffToggle);
	bool expected = !toggle_down;
	// only the caller that sees the key change flips the toggle
	if (m_step_off_toggle_was_down.compare_exchange_strong(expected, toggle_down) && toggle_down)
	{
		const bool off = !m_step_off_toggled.load();
		m_step_off_toggled.store(off);
		cemuLog_log(LogType::InputAPI, "BalanceBoard: step off toggle -> {}", off ? "off the board" : "on the board");
	}
	m_step_off_hold.store(is_mapping_down(kButtonId_StepOffHold));
}

std::array<uint16, BalanceBoardMath::kSensorCount> BalanceBoardController::get_sensor_values()
{
	update_step_off();
	return compute_sensor_values(is_stepped_off());
}

std::array<uint16, BalanceBoardMath::kSensorCount> BalanceBoardController::compute_sensor_values(bool stepped_off) const
{
	const auto state = get_emulated_state(stepped_off);
	return BalanceBoardMath::EmulatedSensorsRaw(state.x, state.y, state.total);
}

double BalanceBoardController::get_load() const
{
	return get_bound_value(kButtonId_Load).value_or(1.0f);
}

double BalanceBoardController::get_load_offset() const
{
	return get_bound_value(kButtonId_LoadOffset).value_or(0.0f);
}

BalanceBoardController::EmulatedState BalanceBoardController::get_emulated_state(bool stepped_off) const
{
	// the gestures' buttons
	std::array<bool, BoardGestures::kCount> down{};
	for (int g = 0; g < BoardGestures::kCount; g++)
		down[g] = is_mapping_down(BoardGestures::Id((BoardGestures::Gesture)g));
	BoardGestures::Params params;
	params.foot_x = m_foot_separation / BalanceBoardMath::kSensorDistanceX;
	const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
	const auto gestures = m_gestures.update(now, down, params);

	// a full stick deflection moves the centre of balance by the foot separation/length,
	// relative to the distance between the load cells
	const auto axis = get_axis();
	const double x = axis.x * (m_foot_separation / BalanceBoardMath::kSensorDistanceX);
	const double y = axis.y * (m_foot_length / BalanceBoardMath::kSensorDistanceY);
	const auto c = BoardGestures::Compose(get_load(), x, y, gestures);

	EmulatedState state;
	state.load = c.load;
	state.x = c.x;
	state.y = c.y;
	state.gestures = gestures.active;
	state.total = stepped_off ? 0.0 : BalanceBoardMath::LoadedWeight(m_weight, c.load, get_load_offset(), false);
	return state;
}

BalanceBoardController::RealBoard BalanceBoardController::get_real_board() const
{
	RealBoard result{};
#ifdef SUPPORTS_WIIMOTE
	// the source follows the selected device: a Wii device -> the real board (with the fallback
	// below when it isn't one or isn't connected), anything else -> the emulated board
	std::shared_ptr<NativeWiimoteController> wiimote;
	{
		std::shared_lock lock(m_mutex);
		if (m_device && m_device->api() == InputAPI::Wiimote)
			wiimote = std::dynamic_pointer_cast<NativeWiimoteController>(m_device);
	}
	if (!wiimote)
		return result;

	result.assigned = true;
	result.device_index = wiimote->get_index();
	result.name = wiimote->display_name();
	result.connected = wiimote->is_connected();
	if (!result.connected)
		return result;
	result.is_board = wiimote->is_balance_board();
	result.status_battery = wiimote->get_battery_level();
	if (const auto data = wiimote->get_balance_board())
	{
		result.data = *data;
		result.calibrated = data->has_calibration();
		result.crc_ok = data->calibration_valid;
		result.has_data = data->has_data();
	}
#endif
	return result;
}

bool BalanceBoardController::is_real_source(const RealBoard& real) const
{
	if (!real.assigned)
		return false;
	if (real.connected && real.is_board)
		return true;
	// it was a working board before (a dropout keeps the real source: the game gets an empty board)
	std::scoped_lock lock(m_real_mutex);
	return m_real_memory.has_value();
}

bool BalanceBoardController::uses_real_board() const
{
	return is_real_source(get_real_board());
}

BalanceBoardController::SourceInfo BalanceBoardController::get_source_info() const
{
	SourceInfo info;
	const auto real = get_real_board();
	const auto name = fmt::format("\"{}\" (Wiimote device {})", real.name, real.device_index);
	if (!real.assigned)
	{
		info.source = Source::Emulated;
		info.text = is_balance_mapped() ? "Emulated board: weight setting, balance from its bindings"
			: "Emulated board: weight setting, balance centred (no balance bindings)";
		if (has_mapping(kButtonId_Load) || has_mapping(kButtonId_LoadOffset))
			info.text = is_balance_mapped() ? "Emulated board: weight setting x Load, balance from its bindings"
				: "Emulated board: weight setting x Load, balance centred (no balance bindings)";
		return info;
	}
	if (!is_real_source(real))
	{
		info.source = Source::EmulatedFallback;
		info.warning = true;
		if (real.connected && !real.is_board)
			info.text = fmt::format("Using the emulated board: {} is not a Balance Board. Choose the board (or Keyboard/Mouse) as this controller's device.", name);
		else
			info.text = fmt::format("Using the emulated board: the real board {} is not connected. It takes over when it connects.", name);
		return info;
	}
	info.source = Source::Real;
	if (real.ready())
		info.text = fmt::format("Real board: {}, connected", name);
	else if (!real.connected)
	{
		info.text = fmt::format("Real board: {}, NOT connected (the game sees an empty board until it's back)", name);
		info.warning = true;
	}
	else
		info.text = fmt::format("Real board: {}, connected, reading its calibration...", name);
	return info;
}

void BalanceBoardController::send_real_command(uint8 command)
{
#ifdef SUPPORTS_WIIMOTE
	std::shared_ptr<NativeWiimoteController> wiimote;
	{
		std::shared_lock lock(m_mutex);
		if (m_device && m_device->api() == InputAPI::Wiimote)
			wiimote = std::dynamic_pointer_cast<NativeWiimoteController>(m_device);
	}
	if (wiimote && wiimote->is_connected())
		wiimote->send_balance_board_command(command);
#endif
}

bool BalanceBoardController::is_real_calibration_pending() const
{
	const auto real = get_real_board();
	if (!is_real_source(real))
		return false;
	if (real.connected && real.calibrated)
		return false;
	std::scoped_lock lock(m_real_mutex);
	return !m_real_memory.has_value();
}

BalanceBoardMath::ExtMemory BalanceBoardController::get_extension_memory() const
{
	const auto real = get_real_board();
	if (!is_real_source(real))
		return m_ext_memory;

	std::scoped_lock lock(m_real_mutex);
	if (real.connected && real.calibrated)
		m_real_memory = real.data.memory;
	if (m_real_memory)
		return *m_real_memory;
	cemuLog_log(LogType::InputAPI, "BalanceBoard: the real board's calibration hasn't been read yet, using the emulated one");
	return m_ext_memory;
}

uint8 BalanceBoardController::get_battery_raw() const
{
	const auto real = get_real_board();
	if (is_real_source(real))
	{
		if (real.ready())
			return real.data.battery;
		std::scoped_lock lock(m_real_mutex);
		return m_real_last ? m_real_last->battery : 0;
	}
	return BalanceBoardMath::BatteryPercentToRaw(m_battery);
}

void BalanceBoardController::fill_balance_status(WPADBLStatus_t& status)
{
	const auto real = get_real_board();
	const bool real_source = is_real_source(real);
	if (m_source_known && real_source != m_last_real_source)
	{
		// the game calibrated against the other source: make it attach the board again, so it
		// reads the new calibration (Wii Fit U runs WBCSetupCalibration on connect)
		cemuLog_log(LogType::InputAPI, "BalanceBoard: source changed to the {} board, reconnecting it for the game", real_source ? "real" : "emulated");
		m_status = ConnectCallbackStatus::ReportDisconnect;
	}
	if (!m_source_known || real_source != m_last_real_source)
	{
		if (real.assigned && !real_source)
			cemuLog_log(LogType::Force, "BalanceBoard: {}", get_source_info().text);
	}
	m_source_known = true;
	m_last_real_source = real_source;
	if (real_source)
	{
		// 0: ready, 1: not connected, 2: not a board, 3: no calibration/data yet
		const int state = real.ready() ? 0 : !real.connected ? 1 : !real.is_board ? 2 : 3;
		std::scoped_lock lock(m_real_mutex);
		if (state != m_real_logged_state)
		{
			static constexpr const char* kStateNames[] = {"ready, the game gets its load cells",
				"not connected", "connected but not a Balance Board", "waiting for its calibration and first report"};
			cemuLog_log(LogType::InputAPI, "BalanceBoard: source is the real board (Wiimote device {}): {}", real.device_index, kStateNames[state]);
			m_real_logged_state = state;
		}
		if (state == 0)
		{
			m_real_last = real.data;
			m_real_memory = real.data.memory;
		}
		if (state == 0)
		{
			// the real board's raw values; the WBC library converts them with its calibration
			for (int i = 0; i < BalanceBoardMath::kSensorCount; i++)
				status.press[i] = real.data.raw[i];
			status.temp = (sint8)real.data.temperature;
			status.battery = real.data.battery;
		}
		else if (m_real_last && m_real_memory)
		{
			// lost the board: report an empty board (its 0 kg points) rather than a frozen weight
			const auto cal = BalanceBoardMath::ParseCalibration(*m_real_memory);
			for (int i = 0; i < BalanceBoardMath::kSensorCount; i++)
				status.press[i] = cal.raw[i][0];
			status.temp = (sint8)m_real_last->temperature;
			status.battery = m_real_last->battery;
		}
		else
		{
			// nothing read yet: no load, no valid temperature
			for (int i = 0; i < BalanceBoardMath::kSensorCount; i++)
				status.press[i] = 0;
			status.temp = 127;
			status.battery = 0;
		}
		return;
	}

	const auto raw = get_sensor_values();
	for (int i = 0; i < BalanceBoardMath::kSensorCount; i++)
		status.press[i] = raw[i];
	status.temp = BalanceBoardMath::kReferenceTemperature;
	status.battery = get_battery_raw();
}

void BalanceBoardController::load(const pugi::xml_node& node)
{
	base_type::load(node);

	if (const auto value = node.child("weight"))
		set_weight(ConvertString<double>(value.child_value()));
	if (const auto value = node.child("foot_separation"))
		set_foot_separation(ConvertString<double>(value.child_value()));
	if (const auto value = node.child("foot_length"))
		set_foot_length(ConvertString<double>(value.child_value()));
	if (const auto value = node.child("battery"))
		set_battery(ConvertString<sint32>(value.child_value()));
}

void BalanceBoardController::save(pugi::xml_node& node)
{
	base_type::save(node);

	node.append_child("weight").append_child(pugi::node_pcdata).set_value(fmt::format("{}", m_weight).c_str());
	node.append_child("foot_separation").append_child(pugi::node_pcdata).set_value(fmt::format("{}", m_foot_separation).c_str());
	node.append_child("foot_length").append_child(pugi::node_pcdata).set_value(fmt::format("{}", m_foot_length).c_str());
	node.append_child("battery").append_child(pugi::node_pcdata).set_value(fmt::format("{}", m_battery).c_str());
}

std::string_view BalanceBoardController::get_button_name(ButtonId id)
{
	switch (id)
	{
	case kButtonId_Power: return TR_NOOP("Power");
	case kButtonId_Balance_Up: return TR_NOOP("front");
	case kButtonId_Balance_Down: return TR_NOOP("back");
	case kButtonId_Balance_Left: return TR_NOOP("left");
	case kButtonId_Balance_Right: return TR_NOOP("right");
	case kButtonId_StepOffToggle: return TR_NOOP("Step off (toggle)");
	case kButtonId_StepOffHold: return TR_NOOP("Step off (hold)");
	case kButtonId_Load: return TR_NOOP("Load");
	case kButtonId_LoadOffset: return TR_NOOP("Load offset (kg)");
	case kButtonId_GestureFirst + BoardGestures::kJump: return TR_NOOP("Jump");
	case kButtonId_GestureFirst + BoardGestures::kSquat: return TR_NOOP("Squat");
	case kButtonId_GestureFirst + BoardGestures::kBob: return TR_NOOP("Bob");
	case kButtonId_GestureFirst + BoardGestures::kLeftFoot: return TR_NOOP("Left foot");
	case kButtonId_GestureFirst + BoardGestures::kRightFoot: return TR_NOOP("Right foot");
	case kButtonId_GestureFirst + BoardGestures::kLift: return TR_NOOP("Lift");
	case kButtonId_GestureFirst + BoardGestures::kMarch: return TR_NOOP("March");
	case kButtonId_GestureFirst + BoardGestures::kSprint: return TR_NOOP("Sprint");
	case kButtonId_GestureFirst + BoardGestures::kCircleCW: return TR_NOOP("Circle (clockwise)");
	case kButtonId_GestureFirst + BoardGestures::kCircleCCW: return TR_NOOP("Circle (counter-clockwise)");
	case kButtonId_GestureFirst + BoardGestures::kSit: return TR_NOOP("Sit (toggle)");
	case kButtonId_GestureFirst + BoardGestures::kRock: return TR_NOOP("Rock");
	default:
		return "";
	}
}
