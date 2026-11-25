// Standalone test of the binding expressions and the profile bindings (old -> new format).
// Not in CMake (Cemu has no test target). Build and run:
//
//   P=build/vcpkg_installed/arm64-osx
//   clang++ -std=c++20 -Wall -I src -I $P/include src/input/emulated/InputExpressionTest.cpp \
//     src/input/emulated/InputExpression.cpp src/input/emulated/InputProfileBindings.cpp \
//     src/input/emulated/MouseBindings.cpp src/input/emulated/SingleDeviceMigration.cpp \
//     src/input/emulated/BoardGestures.cpp src/input/emulated/BalanceBoardMath.cpp \
//     $P/lib/libpugixml.a -o /tmp/exprtest && /tmp/exprtest

#include "input/emulated/InputExpression.h"
#include "input/emulated/InputProfileBindings.h"
#include "input/emulated/MouseBindings.h"
#include "input/emulated/SingleDeviceMigration.h"
#include "input/emulated/BoardLoad.h"
#include "input/emulated/BoardGestures.h"
#include <deque>
#include "input/emulated/BalanceBoardMath.h"
#include "input/api/Mouse/MouseInputs.h"

#include <pugixml.hpp>

#include <cmath>
#include <cstdio>
#include <map>
#include <sstream>
#include <thread>

using namespace InputExpr;

static int g_failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); g_failures++; } } while (0)
#define CHECK_EQ(a, b) do { const auto _a = (a); const auto _b = (b); if (!(_a == _b)) { std::printf("FAIL %s:%d: %s == %s\n  got:      %s\n  expected: %s\n", __FILE__, __LINE__, #a, #b, to_s(_a).c_str(), to_s(_b).c_str()); g_failures++; } } while (0)

static std::string to_s(const std::string& s) { return s; }
[[maybe_unused]] static std::string to_s(const char* s) { return s; }
[[maybe_unused]] static std::string to_s(bool b) { return b ? "true" : "false"; }
static std::string to_s(size_t v) { return std::to_string(v); }
[[maybe_unused]] static std::string to_s(int v) { return std::to_string(v); }

// three devices like a real setup: the keyboard, an SDL pad, the Remote GamePad
struct FakeDevices : DeviceSet, InputSource
{
	struct Dev
	{
		std::string api, uuid, name;
		std::map<InputId, std::string> inputs;
	};
	std::vector<Dev> devs;
	std::map<std::pair<size_t, InputId>, float> values;
	size_t def = kNoDevice; // the selected device
	size_t default_device() const override { return def; }

	FakeDevices()
	{
		Dev kb{"Keyboard", "keyboard", "Keyboard", {}};
		for (int i = 0; i < 26; i++)
			kb.inputs[i] = std::string(1, (char)('A' + i));
		kb.inputs[49] = "Space";
		kb.inputs[50] = "`"; // the grave key: needs escaping
		Dev sdl{"SDLController", "0_030000005e040000", "Pro Controller", {{0, "a"}, {1, "b"}, {2, "x"}, {3, "y"}, {40, "X-Axis+"}}};
		Dev rgp{"RemoteGamePad", "26770", "Remote GamePad (UDP 26770)", {}};
		for (int i = 0; i < 32; i++)
			rgp.inputs[i] = "Button " + std::to_string(i);
		devs = {kb, sdl, rgp};
	}

	size_t device_count() const override { return devs.size(); }
	std::string device_api(size_t d) const override { return devs[d].api; }
	std::string device_uuid(size_t d) const override { return devs[d].uuid; }
	std::string device_display_name(size_t d) const override { return devs[d].name; }
	std::string input_name(size_t d, InputId id) const override
	{
		const auto it = devs[d].inputs.find(id);
		return it == devs[d].inputs.end() ? "Button " + std::to_string(id) : it->second;
	}
	std::optional<InputId> find_input(size_t d, std::string_view name) const override
	{
		for (const auto& [id, n] : devs[d].inputs)
		{
			if (n.size() == name.size() && std::equal(n.begin(), n.end(), name.begin(), [](char a, char b) { return std::tolower(a) == std::tolower(b); }))
				return id;
		}
		return std::nullopt;
	}
	float value(size_t d, InputId id) const override
	{
		const auto it = values.find({d, id});
		return it == values.end() ? 0.0f : it->second;
	}
	bool active(size_t d, InputId id) const override { return value(d, id) > 0.1f; }

	void set(size_t d, InputId id, float v) { values[{d, id}] = v; }
	void clear() { values.clear(); }
};

static void test_parse_and_print()
{
	FakeDevices dev;
	auto e = Expression::parse("`Keyboard/keyboard:X` | `RemoteGamePad/26770:Button 1`", dev);
	CHECK(e.ok());
	CHECK(e.is_list());
	CHECK_EQ(e.text(), std::string("`Keyboard/keyboard:X` | `RemoteGamePad/26770:Button 1`"));
	CHECK_EQ(e.leaves().size(), (size_t)2);
	CHECK(e.warnings().empty());

	// short device form, case-insensitive names, canonical output
	e = Expression::parse("`keyboard:x`|`SDLController:A`", dev);
	CHECK(e.ok());
	CHECK_EQ(e.text(), std::string("`Keyboard/keyboard:X` | `SDLController/0_030000005e040000:a`"));

	// #id and escaping
	e = Expression::parse("`Keyboard:#50`", dev);
	CHECK(e.ok());
	CHECK_EQ(e.text(), std::string("`Keyboard/keyboard:\\``"));
	auto e2 = Expression::parse(e.text(), dev);
	CHECK(e2.ok());
	CHECK(e2.leaves().size() == 1 && e2.leaves()[0].input == InputId(50));

	// precedence and parentheses
	e = Expression::parse("`Keyboard:A` & `Keyboard:B` | !`Keyboard:C`", dev);
	CHECK(e.ok());
	CHECK(!e.is_list());
	CHECK_EQ(e.text(), std::string("`Keyboard/keyboard:A` & `Keyboard/keyboard:B` | !`Keyboard/keyboard:C`"));
	e = Expression::parse("`Keyboard:A` & (`Keyboard:B` | `Keyboard:C`)", dev);
	CHECK_EQ(e.text(), std::string("`Keyboard/keyboard:A` & (`Keyboard/keyboard:B` | `Keyboard/keyboard:C`)"));
	e = Expression::parse("1 - (0.25 - 0.5)", dev);
	CHECK_EQ(e.text(), std::string("1 - (0.25 - 0.5)"));
	e = Expression::parse("deadzone(`SDLController:X-Axis+`, 0.2) * 2", dev);
	CHECK(e.ok());
	CHECK_EQ(e.text(), std::string("deadzone(`SDLController/0_030000005e040000:X-Axis+`, 0.2) * 2"));

	// empty
	e = Expression::parse("   ", dev);
	CHECK(e.ok());
	CHECK(e.empty());

	// errors keep the text
	for (const char* bad : {"`Keyboard:A` |", "`Keyboard:A", "foo(`Keyboard:A`)", "min(`Keyboard:A`)", "``", "`Keyboard:`", "(`Keyboard:A`", "`Keyboard:A` $ 1", "Keyboard"})
	{
		e = Expression::parse(bad, dev);
		CHECK(!e.ok());
		CHECK(!e.error().empty());
		CHECK(e.value(dev) == 0.0f);
	}
	e = Expression::parse("`Keyboard:A` |", dev);
	CHECK_EQ(e.text(), std::string("`Keyboard:A` |"));

	// unresolved inputs are kept as written, with warnings
	e = Expression::parse("`DSUController/0:Button 1` | `Keyboard:Nope` | `Keyboard:A`", dev);
	CHECK(e.ok());
	CHECK_EQ(e.warnings().size(), (size_t)2);
	CHECK_EQ(e.text(), std::string("`DSUController/0:Button 1` | `Keyboard/keyboard:Nope` | `Keyboard/keyboard:A`"));
}

static void test_eval()
{
	FakeDevices dev;
	auto e = Expression::parse("`Keyboard:X` | `RemoteGamePad:Button 1`", dev);
	CHECK(!e.active(dev));
	dev.set(0, 23, 1); // X
	CHECK(e.active(dev));
	dev.clear();
	dev.set(2, 1, 1);
	CHECK(e.active(dev));
	dev.clear();

	// sticks: the strongest
	e = Expression::parse("`SDLController:X-Axis+` | `Keyboard:D`", dev);
	dev.set(1, 40, 0.4f);
	CHECK(std::abs(e.value(dev) - 0.4f) < 1e-6);
	dev.set(0, 3, 1.0f);
	CHECK(std::abs(e.value(dev) - 1.0f) < 1e-6);
	dev.clear();

	// and / not / xor
	e = Expression::parse("`Keyboard:A` & !`Keyboard:B`", dev);
	dev.set(0, 0, 1);
	CHECK(e.active(dev));
	dev.set(0, 1, 1);
	CHECK(!e.active(dev));
	dev.clear();
	e = Expression::parse("`Keyboard:A` ^ `Keyboard:B`", dev);
	dev.set(0, 0, 1);
	CHECK(e.active(dev));
	dev.set(0, 1, 1);
	CHECK(!e.active(dev));
	dev.clear();

	// arithmetic and functions
	e = Expression::parse("`SDLController:X-Axis+` * 2", dev);
	dev.set(1, 40, 0.3f);
	CHECK(std::abs(e.value(dev) - 0.6f) < 1e-6);
	CHECK(e.active(dev));
	e = Expression::parse("clamp(`SDLController:X-Axis+` * 5, 0, 1)", dev);
	CHECK(std::abs(e.value(dev) - 1.0f) < 1e-6);
	e = Expression::parse("deadzone(`SDLController:X-Axis+`, 0.2)", dev);
	CHECK(std::abs(e.value(dev) - 0.125f) < 1e-5);
	e = Expression::parse("max(0.2, min(0.9, 0.5)) + abs(-1) / 4", dev);
	CHECK(std::abs(e.value(dev) - 0.75f) < 1e-6);
	CHECK(Expression::parse("1 / 0", dev).value(dev) == 0.0f);
	CHECK(Expression::parse("0.3 < 0.4", dev).active(dev));
	dev.clear();

	// toggle
	e = Expression::parse("toggle(`Keyboard:T`)", dev);
	CHECK(!e.active(dev));
	dev.set(0, 19, 1);
	CHECK(e.active(dev));
	CHECK(e.active(dev)); // still held: no new edge
	dev.clear();
	CHECK(e.active(dev));
	dev.set(0, 19, 1);
	CHECK(!e.active(dev));
	dev.clear();

	// hold / pulse
	e = Expression::parse("hold(`Keyboard:H`, 0.05)", dev);
	dev.set(0, 7, 1);
	CHECK(!e.active(dev));
	std::this_thread::sleep_for(std::chrono::milliseconds(70));
	CHECK(e.active(dev));
	dev.clear();
	CHECK(!e.active(dev));
	e = Expression::parse("pulse(`Keyboard:P`, 0.05)", dev);
	dev.set(0, 15, 1);
	CHECK(e.active(dev));
	dev.clear();
	CHECK(e.active(dev)); // released, still within the pulse
	std::this_thread::sleep_for(std::chrono::milliseconds(70));
	CHECK(!e.active(dev));
}

static void test_list_editing()
{
	FakeDevices dev;
	auto e = Expression::append(Expression{}, 0, 23, dev);
	CHECK_EQ(e.text(), std::string("`Keyboard/keyboard:X`"));
	e = Expression::append(e, 2, 1, dev);
	CHECK_EQ(e.text(), std::string("`Keyboard/keyboard:X` | `RemoteGamePad/26770:Button 1`"));
	e = Expression::append(e, 2, 1, dev); // no duplicate
	CHECK_EQ(e.leaves().size(), (size_t)2);
	CHECK(e.references_device(2));
	CHECK(!e.references_device(1));
	// no selected device: every input is written with its device and shown with it
	CHECK_EQ(e.display(dev), std::string("X [Keyboard] | Button 1 [Remote GamePad (UDP 26770)]"));
	CHECK(e.has_qualified_inputs());
	auto r = Expression::remove_device(e, 0, dev);
	CHECK_EQ(r.text(), std::string("`RemoteGamePad/26770:Button 1`"));
	r = Expression::remove_device(r, 2, dev);
	CHECK(r.empty());
	// expressions that aren't lists aren't edited by remove_device; append wraps them
	auto c = Expression::parse("`Keyboard:A` & `Keyboard:B`", dev);
	CHECK_EQ(Expression::remove_device(c, 0, dev).text(), c.text());
	CHECK_EQ(Expression::append(c, 1, 0, dev).text(), std::string("`Keyboard/keyboard:A` & `Keyboard/keyboard:B` | `SDLController/0_030000005e040000:a`"));
}

// an old profile (one input per control, in each device's <mappings>), as Cemu writes it
static const char* kOldProfile = R"(<?xml version="1.0" encoding="UTF-8"?>
<emulated_controller>
	<type>Wii U GamePad</type>
	<controller>
		<api>Keyboard</api>
		<uuid>keyboard</uuid>
		<display_name>Keyboard</display_name>
		<mappings>
			<entry><mapping>1</mapping><button>23</button></entry>
			<entry><mapping>2</mapping><button>24</button></entry>
		</mappings>
	</controller>
	<controller>
		<api>RemoteGamePad</api>
		<uuid>26770</uuid>
		<display_name>Remote GamePad (UDP 26770)</display_name>
		<mappings>
			<entry><mapping>1</mapping><button>1</button></entry>
			<entry><mapping>27</mapping><button>27</button></entry>
		</mappings>
	</controller>
</emulated_controller>
)";

static void test_profile()
{
	FakeDevices dev;
	pugi::xml_document doc;
	CHECK(doc.load_string(kOldProfile));
	auto root = doc.document_element();
	CHECK(!InputProfile::HasBindings(root));

	// load: each device's old entries become one input in the control's list (keyboard device 0,
	// Remote GamePad device 2 in the fake set)
	std::map<uint64_t, Expression> bindings;
	const size_t device_of_node[] = {0, 2};
	size_t n = 0;
	for (auto cnode : root.children("controller"))
	{
		for (const auto& [mapping, button] : InputProfile::ReadLegacyMappings(cnode))
			bindings[mapping] = Expression::append(bindings[mapping], device_of_node[n], button, dev);
		n++;
	}
	CHECK_EQ(bindings.size(), (size_t)3);
	CHECK_EQ(bindings[1].text(), std::string("`Keyboard/keyboard:X` | `RemoteGamePad/26770:Button 1`"));
	CHECK_EQ(bindings[2].text(), std::string("`Keyboard/keyboard:Y`"));
	CHECK_EQ(bindings[27].text(), std::string("`RemoteGamePad/26770:Button 27`"));

	// save in the new format (plus the old one for older builds) and load again
	std::map<uint64_t, std::string> texts;
	for (const auto& [m, e] : bindings)
		texts[m] = e.text();
	pugi::xml_document out;
	auto out_root = out.append_child("emulated_controller");
	auto kb = out_root.append_child("controller");
	InputProfile::WriteLegacyMappings(kb, {{1, 23}, {2, 24}});
	InputProfile::WriteBindings(out_root, texts);
	std::ostringstream xml;
	out.save(xml);

	pugi::xml_document in;
	CHECK(in.load_string(xml.str().c_str()));
	CHECK(InputProfile::HasBindings(in.document_element()));
	const auto reread = InputProfile::ReadBindings(in.document_element());
	CHECK(reread == texts);
	const auto legacy = InputProfile::ReadLegacyMappings(in.document_element().child("controller"));
	CHECK_EQ(legacy.size(), (size_t)2);
	for (const auto& [m, text] : reread)
	{
		const auto e = Expression::parse(text, dev);
		CHECK(e.ok());
		CHECK_EQ(e.text(), text);
	}
	// an expression with characters XML must escape survives
	texts[5] = "`Keyboard/keyboard:A` & !`Keyboard/keyboard:B` | 1 < 2";
	pugi::xml_document out2;
	auto r2 = out2.append_child("emulated_controller");
	InputProfile::WriteBindings(r2, texts);
	std::ostringstream xml2;
	out2.save(xml2);
	pugi::xml_document in2;
	CHECK(in2.load_string(xml2.str().c_str()));
	CHECK(InputProfile::ReadBindings(in2.document_element()) == texts);
}


// the keyboard and the Mouse device (its input names from MouseInputs, as MouseController has them)
struct MouseDevices : DeviceSet, InputSource
{
	std::map<std::pair<size_t, InputId>, float> values;
	size_t device_count() const override { return 2; }
	std::string device_api(size_t d) const override { return d == 0 ? "Keyboard" : "Mouse"; }
	std::string device_uuid(size_t d) const override { return d == 0 ? "keyboard" : "mouse"; }
	std::string device_display_name(size_t d) const override { return d == 0 ? "Keyboard" : "Mouse"; }
	std::string input_name(size_t d, InputId id) const override
	{
		if (d == 1)
			return MouseInputs::Name(id);
		return std::string(1, (char)('A' + id));
	}
	std::optional<InputId> find_input(size_t d, std::string_view name) const override
	{
		if (d == 1)
			return MouseInputs::FromName(name);
		if (name.size() == 1 && name[0] >= 'A' && name[0] <= 'Z')
			return (InputId)(name[0] - 'A');
		return std::nullopt;
	}
	float value(size_t d, InputId id) const override
	{
		const auto it = values.find({d, id});
		return it == values.end() ? 0.0f : it->second;
	}
	// as MouseController: buttons/wheel pressed when set, cursor and motion past half way
	bool active(size_t d, InputId id) const override
	{
		const float v = value(d, id);
		return d == 1 && !MouseInputs::IsPressable(id) ? std::abs(v) > 0.5f : v > 0.1f;
	}
};

static void test_mouse_inputs()
{
	using namespace MouseInputs;
	// names: every input of every window maps back to its id, case-insensitively
	for (const auto id : AllIds())
	{
		CHECK(IsValid(id));
		CHECK(FromName(Name(id)) == std::optional<uint64_t>(id));
	}
	// Trackpad Pressure exists once (no TV/GamePad variants)
	CHECK_EQ(AllIds().size(), (size_t)kWindowCount * (size_t)kInputCount - 2);
	CHECK(IsValid(Id(kAny, kPressure)) && !IsValid(Id(kTV, kPressure)) && !IsValid(Id(kGamePad, kPressure)));
	CHECK(FromCombinedName("trackpad pressure") == std::optional<uint64_t>(KeyboardId(Id(kAny, kPressure))));
	CHECK(!FromCombinedName("TV Trackpad Pressure").has_value());
	CHECK(!IsPressable(Id(kAny, kPressure)));
	CHECK_EQ(Name(Id(kGamePad, kLeft)), std::string("GamePad Left"));
	CHECK_EQ(Name(Id(kTV, kCursorYN)), std::string("TV Cursor Y-"));
	CHECK_EQ(Name(Id(kAny, kWheelUp)), std::string("Wheel Up"));
	CHECK(FromName("gamepad cursor x+") == std::optional<uint64_t>(Id(kGamePad, kCursorXP)));
	CHECK(!FromName("Cursor Z").has_value());
	CHECK(IsPressable(Id(kTV, kRight)) && IsPressable(Id(kAny, kWheelDown)));
	CHECK(!IsPressable(Id(kTV, kCursorX)) && !IsPressable(Id(kAny, kMoveXP)));
	// ids stay below the expression code's name scan limit and the old profile format's range
	CHECK(AllIds().back() < 0x200);

	MouseDevices dev;
	// parse and print: the window prefix and the +/- are part of the name
	auto e = Expression::parse("`Mouse:GamePad Cursor X+` | `Mouse/mouse:wheel up`", dev);
	CHECK(e.ok());
	CHECK(e.warnings().empty());
	CHECK_EQ(e.text(), std::string("`Mouse/mouse:GamePad Cursor X+` | `Mouse/mouse:Wheel Up`"));
	CHECK_EQ(e.display(dev), std::string("GamePad Cursor X+ [Mouse] | Wheel Up [Mouse]"));
	CHECK(!Expression::parse("`Mouse:Cursor W`", dev).warnings().empty());

	// analogue values: a half axis gives the deflection, the full axis is signed
	dev.values[{1, Id(kGamePad, kCursorXP)}] = 0.4f;
	CHECK(std::abs(e.value(dev) - 0.4f) < 1e-5f);
	CHECK(!e.active(dev));
	dev.values[{1, Id(kGamePad, kCursorXP)}] = 0.8f;
	CHECK(e.active(dev));
	dev.values[{1, Id(kTV, kCursorX)}] = -0.75f;
	auto full = Expression::parse("`Mouse:TV Cursor X`", dev);
	CHECK(std::abs(full.value(dev) + 0.75f) < 1e-5f);
	// keyboard keys and the cursor combine like any inputs: a key steers, the mouse adds
	auto mixed = Expression::parse("`Keyboard:D` | `Mouse:TV Cursor X+` * 0.5", dev);
	CHECK(mixed.ok());
	dev.values[{1, Id(kTV, kCursorXP)}] = 1.0f;
	CHECK(std::abs(mixed.value(dev) - 0.5f) < 1e-5f);
	dev.values[{0, 3}] = 1.0f;
	CHECK(std::abs(mixed.value(dev) - 1.0f) < 1e-5f);
	// relative motion only while a button is held
	auto drag = Expression::parse("`Mouse:Move X+` & `Mouse:Right`", dev);
	dev.values[{1, Id(kAny, kMoveXP)}] = 0.6f;
	CHECK(!drag.active(dev));
	CHECK(drag.value(dev) == 0.0f);
	dev.values[{1, Id(kAny, kRight)}] = 1.0f;
	CHECK(std::abs(drag.value(dev) - 0.6f) < 1e-5f);
	// clicks and the wheel are buttons
	auto click = Expression::parse("`Mouse:GamePad Left`", dev);
	CHECK(!click.active(dev));
	dev.values[{1, Id(kGamePad, kLeft)}] = 1.0f;
	CHECK(click.active(dev));
}

// a GamePad profile written by the input rework before the mouse groups: <bindings> without a
// version, keyboard buttons, nothing for touch or motion
static const char* kReworkProfile = R"(<?xml version="1.0" encoding="UTF-8"?>
<emulated_controller>
	<type>Wii U GamePad</type>
	<controller><api>Keyboard</api><uuid>keyboard</uuid><display_name>Keyboard</display_name></controller>
	<bindings>
		<binding id="1">`Keyboard/keyboard:X`</binding>
	</bindings>
</emulated_controller>
)";

static void test_mouse_conversion()
{
	using namespace MouseBindings;
	MouseDevices dev;

	// version: old format 0, rework 1, explicit mouse 2
	{
		pugi::xml_document old_doc, rework;
		CHECK(old_doc.load_string(kOldProfile));
		CHECK(rework.load_string(kReworkProfile));
		CHECK_EQ(InputProfile::BindingsVersion(old_doc.document_element()), 0);
		CHECK_EQ(InputProfile::BindingsVersion(rework.document_element()), 1);
		pugi::xml_document out;
		auto root = out.append_child("emulated_controller");
		InputProfile::WriteBindings(root, {{1, "`Keyboard/keyboard:X`"}});
		CHECK_EQ(InputProfile::BindingsVersion(root), kBindingsVersion);
	}

	// GamePad: the implicit touch and right-drag tilt become Mouse bindings
	pugi::xml_document doc;
	CHECK(doc.load_string(kReworkProfile));
	auto bindings = InputProfile::ReadBindings(doc.document_element());
	auto added = ImplicitMouseBindings(kTypeGamePad, bindings, false);
	CHECK_EQ(added.size(), (size_t)12);
	CHECK_EQ(added[kTouchPress], std::string("`Mouse/mouse:GamePad Left`"));
	CHECK_EQ(added[kTouchLeft], std::string("`Mouse/mouse:GamePad Cursor X-`"));
	CHECK_EQ(added[kTouchDown], std::string("`Mouse/mouse:GamePad Cursor Y+`"));
	CHECK_EQ(added[kTiltHold], std::string("`Mouse/mouse:Right`"));
	CHECK_EQ(added[kTiltUp], std::string("`Mouse/mouse:Cursor Y-`"));
	CHECK_EQ(added[kTurnLeft], std::string("`Mouse/mouse:Wheel Up`"));
	CHECK(!added.contains(1));
	// they parse against a device list with the mouse, with no warnings
	for (const auto& [control, text] : added)
	{
		const auto e = Expression::parse(text, dev);
		CHECK(e.ok());
		CHECK(e.warnings().empty());
		CHECK_EQ(e.text(), text);
	}
	// what they do: touching with the left button in the GamePad window, at the cursor
	{
		const auto press = Expression::parse(added[kTouchPress], dev);
		const auto right = Expression::parse(added[kTouchRight], dev);
		dev.values[{1, MouseInputs::Id(MouseInputs::kGamePad, MouseInputs::kCursorXP)}] = 0.5f;
		CHECK(!press.active(dev));
		dev.values[{1, MouseInputs::Id(MouseInputs::kGamePad, MouseInputs::kLeft)}] = 1.0f;
		CHECK(press.active(dev));
		CHECK(std::abs(right.value(dev) - 0.5f) < 1e-5f);
	}

	// a group that is already bound (by the user) is left alone; the other one is still added
	bindings[kTouchPress] = "`Keyboard/keyboard:T`";
	added = ImplicitMouseBindings(kTypeGamePad, bindings, false);
	CHECK_EQ(added.size(), (size_t)7);
	CHECK(!added.contains(kTouchPress) && added.contains(kTiltHold));

	// Balance Board: the cursor over the TV is the centre of balance, unless the balance is bound or
	// a real board (Wiimote API device) is assigned
	added = ImplicitMouseBindings(kTypeBoard, {{1, "`Keyboard/keyboard:P`"}}, false);
	CHECK_EQ(added.size(), (size_t)4);
	CHECK_EQ(added[kBalanceUp], std::string("`Mouse/mouse:TV Cursor Y-`"));
	CHECK_EQ(added[kBalanceRight], std::string("`Mouse/mouse:TV Cursor X+`"));
	CHECK(ImplicitMouseBindings(kTypeBoard, {}, true).empty());
	CHECK(ImplicitMouseBindings(kTypeBoard, {{kBalanceLeft, "`Keyboard/keyboard:A`"}}, false).empty());

	// the mouse did nothing for the Wii Remote, Pro and Classic controllers
	CHECK(ImplicitMouseBindings(kTypeWiimote, {}, false).empty());
	CHECK(ImplicitMouseBindings("Wii U Pro Controller", {}, false).empty());

	// the Mouse device's defaults: touch + tilt on the GamePad, pointer + A/B on the Wii Remote
	CHECK_EQ(MouseDefaults(kTypeGamePad).size(), (size_t)12);
	CHECK_EQ(MouseDefaults(kTypeWiimote).size(), (size_t)6);
	CHECK_EQ(MouseDefaults(kTypeBoard).size(), (size_t)4);

	// after conversion the profile is saved as version 2 and isn't converted again
	pugi::xml_document out;
	auto root = out.append_child("emulated_controller");
	InputProfile::WriteBindings(root, bindings);
	std::ostringstream xml;
	out.save(xml);
	pugi::xml_document in;
	CHECK(in.load_string(xml.str().c_str()));
	CHECK(InputProfile::BindingsVersion(in.document_element()) >= kBindingsVersion);
}

// one selected device per emulated controller: unqualified inputs are that device's
static void test_default_device()
{
	FakeDevices dev;
	dev.def = 2; // the Remote GamePad is the controller's device
	auto e = Expression::parse("`Button 1` | `Keyboard/keyboard:X`", dev);
	CHECK(e.ok());
	CHECK(e.warnings().empty());
	CHECK_EQ(e.leaves().size(), (size_t)2);
	CHECK(!e.leaves()[0].qualified && e.leaves()[0].device == 2 && e.leaves()[0].input == InputId(1));
	CHECK(e.leaves()[1].qualified && e.leaves()[1].device == 0 && e.leaves()[1].input == InputId(23));
	CHECK_EQ(e.text(), std::string("`Button 1` | `Keyboard/keyboard:X`"));
	CHECK_EQ(e.display(dev), std::string("Button 1 | X [Keyboard]"));
	CHECK(e.has_qualified_inputs());
	CHECK(!Expression::parse("`Button 1` | `button 2`", dev).has_qualified_inputs());
	CHECK_EQ(Expression::parse("`button 2`", dev).text(), std::string("`Button 2`"));

	// a qualifier naming the selected device stays as written (explicit)
	e = Expression::parse("`RemoteGamePad:Button 2`", dev);
	CHECK_EQ(e.text(), std::string("`RemoteGamePad/26770:Button 2`"));
	CHECK_EQ(e.display(dev), std::string("Button 2 [Remote GamePad (UDP 26770)]"));

	// evaluation: unqualified inputs read the selected device, qualified ones their own device
	e = Expression::parse("`Button 1` | `Keyboard/keyboard:X`", dev);
	CHECK(!e.active(dev));
	dev.set(2, 1, 1);
	CHECK(e.active(dev));
	dev.clear();
	dev.set(0, 23, 1);
	CHECK(e.active(dev));
	dev.clear();
	dev.set(0, 1, 1); // the keyboard's "B": not this binding's Button 1
	CHECK(!e.active(dev));
	dev.clear();

	// the same text against another selected device: `X` follows the device (Dolphin's model)
	dev.def = 0;
	e = Expression::parse("`X`", dev);
	CHECK(e.warnings().empty() && e.leaves()[0].device == 0 && e.leaves()[0].input == InputId(23));
	dev.def = 2;
	e = Expression::parse("`X`", dev);
	CHECK_EQ(e.warnings().size(), (size_t)1); // the Remote GamePad has no X
	CHECK_EQ(e.display(dev), std::string("X (?)"));
	CHECK_EQ(e.text(), std::string("`X`"));
	dev.def = kNoDevice;
	e = Expression::parse("`X`", dev);
	CHECK_EQ(e.warnings().size(), (size_t)1);
	CHECK(e.warnings()[0].find("no device selected") != std::string::npos);

	// #id on the selected device prints as its name
	dev.def = 0;
	CHECK_EQ(Expression::parse("`#15`", dev).text(), std::string("`P`"));

	// a text before ':' that isn't a device name is part of the input name
	e = Expression::parse("`1:2`", dev);
	CHECK(e.ok() && !e.leaves()[0].qualified);
	CHECK_EQ(e.leaves()[0].input_text, std::string("1:2"));
	CHECK(looks_like_device("Keyboard") && looks_like_device("RemoteGamePad/26770") && looks_like_device("SDLController/0_03ab"));
	CHECK(!looks_like_device("1") && !looks_like_device("Key board") && !looks_like_device("Keyboard/") && !looks_like_device(""));

	// list editing writes the selected device's inputs without a device, others with one
	dev.def = 2;
	auto l = Expression::append(Expression{}, 2, 3, dev);
	CHECK_EQ(l.text(), std::string("`Button 3`"));
	l = Expression::append(l, 0, 23, dev);
	CHECK_EQ(l.text(), std::string("`Button 3` | `Keyboard/keyboard:X`"));
	CHECK_EQ(Expression::from_input(2, 4, dev).text(), std::string("`Button 4`"));
	CHECK_EQ(Expression::remove_device(l, 0, dev).text(), std::string("`Button 3`"));
	size_t dropped = 0;
	CHECK(Expression::remove_leaves(l, [](const Leaf&) { return true; }, dev, &dropped).empty());
	CHECK_EQ(dropped, (size_t)2);

	// operators and functions work the same with unqualified inputs
	e = Expression::parse("toggle(`Button 5`) & !`Keyboard/keyboard:Space`", dev);
	CHECK(e.ok());
	CHECK_EQ(e.text(), std::string("toggle(`Button 5`) & !`Keyboard/keyboard:Space`"));
}

static void test_keyboard_mouse_names()
{
	using namespace MouseInputs;
	for (const auto id : AllIds())
	{
		const auto kid = KeyboardId(id);
		CHECK(IsKeyboardMouseId(kid));
		CHECK(MouseIdOf(kid) == id);
		CHECK(FromCombinedName(CombinedName(id)) == std::optional<uint64_t>(kid));
	}
	CHECK_EQ(CombinedName(Id(kGamePad, kLeft)), std::string("GamePad Mouse Left"));
	CHECK_EQ(CombinedName(Id(kAny, kRight)), std::string("Mouse Right"));
	CHECK_EQ(CombinedName(Id(kTV, kCursorYN)), std::string("TV Cursor Y-"));
	CHECK_EQ(CombinedName(Id(kAny, kWheelUp)), std::string("Wheel Up"));
	// key names don't collide: no "Left"/"Right" for the mouse buttons (arrow keys have those)
	CHECK(!FromCombinedName("Left").has_value() && !FromCombinedName("Right").has_value());
	CHECK(FromCombinedName("gamepad mouse left") == std::optional<uint64_t>(KeyboardId(Id(kGamePad, kLeft))));
	// key codes stay below the mouse range (GDK key values < 0x11000000)
	CHECK(!IsKeyboardMouseId(0x1008FFFF) && !IsKeyboardMouseId(49));
	CHECK_EQ(MouseBindings::CombinedInputText(Id(kGamePad, kLeft)), std::string("`GamePad Mouse Left`"));
	CHECK_EQ(MouseBindings::QualifiedMouseText(Id(kTV, kCursorXP)), std::string("`Keyboard/keyboard:TV Cursor X+`"));
}

using SingleDeviceMigration::ProfileDevice;

static std::map<uint64_t, std::string> with_implicit_mouse(std::string_view type, std::map<uint64_t, std::string> bindings, bool has_wii_device, std::vector<ProfileDevice>& devices)
{
	const auto added = MouseBindings::ImplicitMouseBindings(type, bindings, has_wii_device);
	if (!added.empty())
		devices.push_back({"Mouse", "mouse", "Mouse"});
	for (const auto& [id, text] : added)
		bindings[id] = text;
	return bindings;
}

static void test_migration()
{
	using namespace SingleDeviceMigration;
	using namespace MouseBindings;
	const ProfileDevice keyboard{"Keyboard", "keyboard", "Keyboard"};
	const ProfileDevice remote{"RemoteGamePad", "26770", "Remote GamePad (UDP 26770)"};
	const ProfileDevice wiimote{"Wiimote", "0", "Controller 1"};
	const ProfileDevice sdl{"SDLController", "0_030000005e040000", "Xbox Controller"};
	const ProfileDevice dsu{"DSUController", "0", "Controller 1"};

	// the user's controller0: Keyboard (no bindings) + Remote GamePad (version 1 bindings) + the
	// mouse's implicit touch and tilt -> the Remote GamePad, the mouse's 12 bindings dropped
	{
		std::vector<ProfileDevice> devices{keyboard, remote};
		std::map<uint64_t, std::string> bindings{{1, "`RemoteGamePad/26770:A`"}, {17, "`RemoteGamePad/26770:Y-Axis+`"}, {27, "`RemoteGamePad/26770:Home`"}};
		bindings = with_implicit_mouse(kTypeGamePad, bindings, false, devices);
		CHECK_EQ(devices.size(), (size_t)3);
		CHECK_EQ(bindings.size(), (size_t)15);
		CHECK(ChooseDevice(devices, bindings) == std::optional<size_t>(1));
		const auto r = Migrate(devices, bindings);
		CHECK(r.device.has_value() && r.device->api == "RemoteGamePad" && r.device->uuid == "26770");
		CHECK_EQ(r.bindings.size(), (size_t)3);
		CHECK_EQ(r.bindings.at(1), std::string("`A`"));
		CHECK_EQ(r.bindings.at(17), std::string("`Y-Axis+`"));
		CHECK(!r.bindings.contains(kTouchPress) && !r.bindings.contains(kTiltHold));
		CHECK_EQ(r.dropped.size(), (size_t)1);
		CHECK_EQ(r.dropped[0].device, std::string("Keyboard/Mouse"));
		CHECK_EQ(r.dropped[0].inputs, (size_t)12);
		CHECK_EQ(r.dropped_inputs(), (size_t)12);
		CHECK_EQ(Note(r), std::string("Bindings from Keyboard/Mouse (12) were removed: one device per controller."));
		// the result loads against the real devices without warnings
		FakeDevices dev;
		dev.devs[2].inputs = {{0, "A"}, {10, "Home"}, {40, "Y-Axis+"}};
		dev.def = 2;
		for (const auto& [id, text] : r.bindings)
		{
			const auto e = Expression::parse(text, dev);
			CHECK(e.ok() && e.warnings().empty() && !e.has_qualified_inputs());
		}
	}

	// a Wii Remote controller with Keyboard + a real Wii Remote: the Wii Remote, Space dropped
	{
		const std::vector<ProfileDevice> devices{keyboard, wiimote};
		const std::map<uint64_t, std::string> bindings{{17, "`Keyboard/keyboard:Space`"}, {1, "`Wiimote/0:A` | `Keyboard/keyboard:X`"}};
		const auto r = Migrate(devices, bindings);
		CHECK(r.device && r.device->api == "Wiimote");
		CHECK_EQ(r.bindings.size(), (size_t)1);
		CHECK_EQ(r.bindings.at(1), std::string("`A`"));
		CHECK_EQ(r.dropped_inputs(), (size_t)2);
		CHECK_EQ(Note(r), std::string("Bindings from Keyboard/Mouse (2) were removed: one device per controller."));
	}

	// the Balance Board with Keyboard (P, 6) + a Wii Remote (the white-screen case): the Wii device
	// is kept (the board panel then warns that it isn't a board), the keys are dropped
	{
		std::vector<ProfileDevice> devices{keyboard, wiimote};
		std::map<uint64_t, std::string> bindings{{1, "`Keyboard/keyboard:P` | `Wiimote/0:A`"}, {6, "`Keyboard/keyboard:6`"}};
		bindings = with_implicit_mouse(kTypeBoard, bindings, true, devices); // a Wii device: no mouse balance
		CHECK_EQ(devices.size(), (size_t)2);
		const auto r = Migrate(devices, bindings);
		CHECK(r.device && r.device->api == "Wiimote" && r.device->uuid == "0");
		CHECK_EQ(r.bindings.size(), (size_t)1);
		CHECK_EQ(r.bindings.at(1), std::string("`A`"));
		CHECK_EQ(r.dropped_inputs(), (size_t)2);
	}

	// single device profiles convert 1:1: the keyboard alone, and the keyboard + the mouse (one
	// device now: the mouse's names change, nothing is dropped)
	{
		std::vector<ProfileDevice> devices{keyboard};
		std::map<uint64_t, std::string> bindings{{1, "`Keyboard/keyboard:P`"}, {6, "`Keyboard/keyboard:#22`"}};
		bindings = with_implicit_mouse(kTypeBoard, bindings, false, devices);
		CHECK_EQ(devices.size(), (size_t)2);
		const auto r = Migrate(devices, bindings);
		CHECK(r.device && r.device->api == "Keyboard" && r.device->display_name == "Keyboard/Mouse");
		CHECK_EQ(r.bindings.size(), (size_t)6);
		CHECK_EQ(r.bindings.at(1), std::string("`P`"));
		CHECK_EQ(r.bindings.at(6), std::string("`#22`"));
		CHECK_EQ(r.bindings.at(kBalanceUp), std::string("`TV Cursor Y-`"));
		CHECK(r.dropped.empty());
		CHECK(Note(r).empty());
		// `#22` becomes the key's name against the real keyboard
		FakeDevices dev;
		dev.def = 0;
		CHECK_EQ(Expression::parse(r.bindings.at(6), dev).text(), std::string("`W`"));
	}
	{
		const std::vector<ProfileDevice> devices{remote};
		const auto r = Migrate(devices, {{1, "`RemoteGamePad/26770:A`"}});
		CHECK(r.device && r.device->api == "RemoteGamePad");
		CHECK_EQ(r.bindings.at(1), std::string("`A`"));
		CHECK(r.dropped.empty());
	}
	// a version 2 profile with the separate Mouse device: GamePad window clicks become Keyboard/Mouse
	// inputs; the mouse alone is Keyboard/Mouse too
	{
		const std::vector<ProfileDevice> devices{{"Mouse", "mouse", "Mouse"}};
		const auto r = Migrate(devices, {{kTouchPress, "`Mouse/mouse:GamePad Left`"}, {kTiltHold, "`Mouse/mouse:#1`"}});
		CHECK(r.device && r.device->api == "Keyboard" && r.device->uuid == "keyboard");
		CHECK_EQ(r.bindings.at(kTouchPress), std::string("`GamePad Mouse Left`"));
		CHECK_EQ(r.bindings.at(kTiltHold), std::string("`Mouse Right`"));
	}

	// the main device: the non-keyboard device with the most inputs, then Remote GamePad > Wii > others
	{
		const std::vector<ProfileDevice> devices{keyboard, sdl, dsu};
		const std::map<uint64_t, std::string> bindings{{1, "`Keyboard/keyboard:X` | `DSUController/0:a`"}, {2, "`Keyboard/keyboard:Z`"}};
		CHECK(ChooseDevice(devices, bindings) == std::optional<size_t>(2));
		CHECK(ChooseDevice({keyboard, sdl, remote}, {}) == std::optional<size_t>(2));
		CHECK(ChooseDevice({keyboard, sdl}, {{1, "`Keyboard/keyboard:X`"}}) == std::optional<size_t>(1)); // a pad without bindings still wins over the keyboard
		CHECK(ChooseDevice({keyboard, {"Mouse", "mouse", "Mouse"}}, {}) == std::optional<size_t>(0));
		CHECK(!ChooseDevice({}, {}).has_value());
		const auto r = Migrate(devices, bindings);
		CHECK(r.device && r.device->api == "DSUController");
		CHECK_EQ(r.bindings.at(1), std::string("`a`"));
		CHECK(!r.bindings.contains(2));
		CHECK_EQ(r.dropped.size(), (size_t)2); // Keyboard/Mouse (2), the SDL pad (0)
		CHECK_EQ(Note(r), std::string("Bindings from Keyboard/Mouse (2) were removed: one device per controller."));
	}

	// advanced expressions are kept whole: other devices stay explicit, the mouse becomes Keyboard/Mouse
	{
		const std::vector<ProfileDevice> devices{keyboard, remote, {"Mouse", "mouse", "Mouse"}};
		const std::map<uint64_t, std::string> bindings{
			{1, "`Keyboard/keyboard:A` & `RemoteGamePad/26770:B`"},
			{kTouchPress, "`Mouse/mouse:GamePad Left` & !`RemoteGamePad/26770:ZL`"},
			{2, "toggle(`RemoteGamePad/26770:X`)"},
			{3, "`Keyboard/keyboard:A` |"}, // doesn't parse: kept as text
		};
		const auto r = Migrate(devices, bindings);
		CHECK(r.device && r.device->api == "RemoteGamePad");
		CHECK_EQ(r.bindings.at(1), std::string("`Keyboard/keyboard:A` & `B`"));
		CHECK_EQ(r.bindings.at(kTouchPress), std::string("`Keyboard/keyboard:GamePad Mouse Left` & !`ZL`"));
		CHECK_EQ(r.bindings.at(2), std::string("toggle(`X`)"));
		CHECK_EQ(r.bindings.at(3), std::string("`Keyboard/keyboard:A` |"));
		CHECK_EQ(r.advanced_kept, (size_t)2);
		CHECK_EQ(r.dropped_inputs(), (size_t)0);
		CHECK(Note(r).empty());
	}

	// inputs of a device that isn't in the profile are dropped from lists too
	{
		const auto r = Migrate({remote}, {{1, "`RemoteGamePad/26770:A` | `SDLController/9_ff:b`"}});
		CHECK_EQ(r.bindings.at(1), std::string("`A`"));
		CHECK_EQ(r.dropped_inputs(), (size_t)1);
	}
}

static bool near_f(double a, double b, double eps = 1e-4) { return std::abs(a - b) < eps; }

// the board's Weight group: Load expressions (constants, arithmetic, the presets over time), the
// load cells they give, the profile round trip
static void test_board_load()
{
	FakeDevices dev;
	dev.def = 0; // Keyboard/Mouse
	constexpr InputId kSpace = 49, kB = 1, kU = 20, kJ = 9;
	// the controller's rule: unbound (or not parsing) = 1
	const auto load_of = [&](const Expression& e) -> double {
		if (e.empty() || !e.ok())
			return 1.0;
		return e.value(dev);
	};

	// numeric constants and arithmetic
	{
		auto e = Expression::parse("1 - 0.4*`Space`", dev);
		CHECK(e.ok());
		CHECK_EQ(e.text(), std::string("1 - 0.4 * `Space`"));
		CHECK(near_f(load_of(e), 1.0));
		dev.set(0, kSpace, 1);
		CHECK(near_f(load_of(e), 0.6));
		dev.clear();
		e = Expression::parse("1 - 0.4*`Space` + 0.5*`B`", dev);
		CHECK(e.ok());
		dev.set(0, kB, 1);
		CHECK(near_f(load_of(e), 1.5));
		dev.set(0, kSpace, 1);
		CHECK(near_f(load_of(e), 1.1));
		dev.clear();
		e = Expression::parse(".5 * 3 / 2 - -0.25", dev); // leading dot, unary minus
		CHECK(e.ok());
		CHECK(near_f(e.value(dev), 1.0));
		e = Expression::parse("1 - `J`", dev);
		dev.set(0, kJ, 1);
		CHECK(near_f(load_of(e), 0.0));
		dev.clear();
		// unbound and broken bindings keep the full weight
		CHECK(near_f(load_of(Expression()), 1.0));
		e = Expression::parse("1 - 0.4 *", dev);
		CHECK(!e.ok());
		CHECK(near_f(load_of(e), 1.0));
	}

	// the total on the board: weight x Load + offset, clamped to 0..250 kg, 0 when stepped off
	{
		using namespace BalanceBoardMath;
		CHECK(near_f(LoadedWeight(60, 1.0, 0, false), 60));
		CHECK(near_f(LoadedWeight(60, 0.6, 0, false), 36));
		CHECK(near_f(LoadedWeight(60, 1.5, 0, false), 90));
		CHECK(near_f(LoadedWeight(60, -0.4, 0, false), 0));
		CHECK(near_f(LoadedWeight(200, 2.0, 0, false), kMaxWeight));
		CHECK(near_f(LoadedWeight(60, 1.0, 10, false), 70));
		CHECK(near_f(LoadedWeight(60, 1.0, -80, false), 0));
		CHECK(near_f(LoadedWeight(60, 0.6, 0, true), 0));
		CHECK(near_f(LoadedWeight(60, std::nan(""), 0, false), 60));
	}

	// load cells: the total follows the Load, the centre of balance stays where it is
	{
		using namespace BalanceBoardMath;
		const double x = 0.3, y = -0.2;
		for (const double load : {1.0, 0.6, 1.5, 0.1})
		{
			const double total = LoadedWeight(60, load, 0, false);
			const auto raw = EmulatedSensorsRaw(x, y, total);
			std::array<double, kSensorCount> kg{};
			double sum = 0;
			for (int i = 0; i < kSensorCount; i++)
				sum += kg[i] = RawToKg(raw[i]);
			CHECK(near_f(sum, 60 * load, 0.05)); // 10 g per raw unit and cell
			double cx, cy;
			SensorsToCenterOfBalance(kg, cx, cy);
			CHECK(near_f(cx, x, 0.01));
			CHECK(near_f(cy, y, 0.01));
		}
		const auto off = EmulatedSensorsRaw(x, y, LoadedWeight(60, 1.0, 0, true));
		for (int i = 0; i < kSensorCount; i++)
			CHECK(off[i] == kCal0Kg);
	}

	// a pulse over time (the expression engine's own functions, with the test clock)
	{
		auto e = Expression::parse("1 + 0.8 * pulse(`U`, 0.1)", dev);
		CHECK(e.ok());
		set_test_time(100.0);
		CHECK(near_f(load_of(e), 1.0));
		dev.set(0, kU, 1);
		CHECK(near_f(load_of(e), 1.8));
		dev.clear();
		set_test_time(100.05);
		CHECK(near_f(load_of(e), 1.8));
		set_test_time(100.11);
		CHECK(near_f(load_of(e), 1.0));
		set_test_time(std::nullopt);
	}

	// profile round trip: Load is a binding like the others; an older profile has none (= 1)
	{
		const auto load_text = Expression::parse("0.1 + 0.5 * `Space`", dev).text();
		pugi::xml_document doc;
		auto root = doc.append_child("emulated_controller");
		InputProfile::WriteBindings(root, {{1, "`P`"}, {BoardLoad::kLoad, load_text}, {BoardLoad::kLoadOffset, "10 * `K`"},
			{BoardGestures::Id(BoardGestures::kJump), "`U`"}, {BoardGestures::Id(BoardGestures::kRock), "`5`"}});
		std::ostringstream xml;
		doc.save(xml);
		pugi::xml_document back;
		CHECK(back.load_string(xml.str().c_str()));
		const auto bindings = InputProfile::ReadBindings(back.child("emulated_controller"));
		CHECK_EQ(bindings.size(), (size_t)5);
		CHECK_EQ(bindings.at(130), std::string("`U`"));
		CHECK_EQ(bindings.at(141), std::string("`5`"));
		CHECK_EQ(bindings.at(BoardLoad::kLoad), load_text);
		CHECK_EQ(bindings.at(BoardLoad::kLoadOffset), std::string("10 * `K`"));
		CHECK_EQ(Expression::parse(bindings.at(BoardLoad::kLoad), dev).text(), load_text);

		pugi::xml_document old;
		CHECK(old.load_string("<emulated_controller><bindings version=\"3\"><binding id=\"1\">`P`</binding><binding id=\"6\">`6`</binding></bindings></emulated_controller>"));
		const auto old_bindings = InputProfile::ReadBindings(old.child("emulated_controller"));
		CHECK(!old_bindings.contains(BoardLoad::kLoad));
		CHECK(std::none_of(old_bindings.begin(), old_bindings.end(), [](const auto& b) { return b.first >= BoardGestures::kFirstId; }));
		CHECK(near_f(load_of(Expression()), 1.0));
	}
}

// ---- the board's Gestures against the game's own detectors (BOARD_INPUT_AUDIT.md) ----

namespace
{
	using namespace BoardGestures;

	// one frame as the game sees it
	struct Frame
	{
		double raw = 0;        // GetPltWeight / body weight (unsmoothed)
		double ratio4 = 0;     // 4-frame mean (GetWeightRation)
		double gx = 0, gy = 0; // CalcRatio: 4-frame cells, (R-L)/body x 1.65
		double bwx = 0, bwy = 0; // balanceWeight: (R-L)/body, unsmoothed
		double kg = 0;
		double load = 1, x = 0, y = 0; // the emulator's composed values
		uint32_t active = 0;
	};

	// the engine at 60 Hz through the real load-cell path (EmulatedSensorsRaw -> RawToKg), with the
	// game's smoothing on top
	struct BoardSim
	{
		static constexpr double kBody = 60.0;
		Engine engine;
		Params params; // default 27 cm feet
		int frame = 0;
		double binding_load = 1.0; // the Load binding
		double base_x = 0, base_y = 0; // the Balance bindings (board units)
		std::deque<std::array<double, 4>> cells;
		std::vector<Frame> frames;

		Frame step(std::array<bool, kCount> down)
		{
			const double t = 1000.0 + frame / kFrameRate;
			frame++;
			const auto g = engine.update(t, down, params);
			const auto c = Compose(binding_load, base_x, base_y, g);
			const double total = BalanceBoardMath::LoadedWeight(kBody, c.load, 0, false);
			const auto raw = BalanceBoardMath::EmulatedSensorsRaw(c.x, c.y, total);
			std::array<double, 4> kg{};
			for (int i = 0; i < 4; i++)
				kg[i] = BalanceBoardMath::RawToKg(raw[i]);
			cells.push_back(kg);
			if (cells.size() > 4)
				cells.pop_front();
			std::array<double, 4> avg{};
			for (const auto& k : cells)
				for (int i = 0; i < 4; i++)
					avg[i] += k[i] / cells.size();
			using namespace BalanceBoardMath;
			Frame f;
			f.kg = kg[0] + kg[1] + kg[2] + kg[3];
			f.raw = f.kg / kBody;
			f.ratio4 = (avg[0] + avg[1] + avg[2] + avg[3]) / kBody;
			f.gx = ((avg[kTopRight] + avg[kBottomRight]) - (avg[kTopLeft] + avg[kBottomLeft])) / kBody * kGameCobScale;
			f.gy = ((avg[kTopRight] + avg[kTopLeft]) - (avg[kBottomRight] + avg[kBottomLeft])) / kBody * kGameCobScale;
			f.bwx = ((kg[kTopRight] + kg[kBottomRight]) - (kg[kTopLeft] + kg[kBottomLeft])) / kBody;
			f.bwy = ((kg[kTopRight] + kg[kTopLeft]) - (kg[kBottomRight] + kg[kBottomLeft])) / kBody;
			f.load = c.load;
			f.x = c.x;
			f.y = c.y;
			f.active = g.active;
			frames.push_back(f);
			return f;
		}
		// hold the given gestures for n frames
		void run(int n, std::initializer_list<Gesture> held = {})
		{
			std::array<bool, kCount> down{};
			for (auto g : held)
				down[g] = true;
			for (int i = 0; i < n; i++)
				step(down);
		}
		// frames [from, end)
		std::vector<Frame> since(size_t from) const { return {frames.begin() + from, frames.end()}; }
	};

	// Trampoline (RPStepTrampolineBBJump::movement): raw > 1.35, then raw < 0.85 within 60 frames
	bool trampoline_jump(const std::vector<Frame>& f)
	{
		for (size_t i = 0; i < f.size(); i++)
		{
			if (f[i].raw <= 1.35)
				continue;
			for (size_t j = i + 1; j < f.size() && j <= i + 60; j++)
			{
				if (f[j].raw < 0.85)
					return true;
			}
		}
		return false;
	}
	// longest run of frames with pred
	template<typename P>
	int longest_run(const std::vector<Frame>& f, P pred)
	{
		int best = 0, run = 0;
		for (const auto& x : f)
		{
			run = pred(x) ? run + 1 : 0;
			best = std::max(best, run);
		}
		return best;
	}
	// Obstacle Course chkJump: 4f ratio / max(1, 80-frame mean) > 1.5 with |COB x| <= 0.75
	bool obstacle_jump(const std::vector<Frame>& f)
	{
		for (size_t i = 1; i < f.size(); i++)
		{
			double mean = 0;
			const size_t n = std::min<size_t>(80, i);
			for (size_t j = i - n; j < i; j++)
				mean += f[j].ratio4 / n;
			if (f[i].ratio4 / std::max(1.0, mean) > 1.5 && std::abs(f[i].gx) <= 0.75)
				return true;
		}
		return false;
	}
	// Rhythm Kung Fu knee bend (checkBoard), on the 4f ratio: a fall of >= 0.02/f for >= 4 frames to
	// a bottom < 0.85, then (after <= 3 flat frames) a rise of >= 0.005/f for >= 2 frames. Counts them.
	int kungfu_bends(const std::vector<Frame>& f)
	{
		int count = 0;
		size_t i = 1;
		while (i < f.size())
		{
			size_t j = i;
			while (j < f.size() && f[j - 1].ratio4 - f[j].ratio4 >= 0.02)
				j++;
			const size_t fall = j - i;
			if (fall >= 4 && f[j - 1].ratio4 < 0.85)
			{
				size_t k = j, flat = 0;
				while (k < f.size() && f[k].ratio4 - f[k - 1].ratio4 < 0.005 && flat <= 3)
				{
					k++;
					flat++;
				}
				size_t rise = 0;
				while (k < f.size() && f[k].ratio4 - f[k - 1].ratio4 >= 0.005)
				{
					k++;
					rise++;
				}
				if (flat <= 3 && rise >= 2)
					count++;
				i = std::max(k, j + 1);
			}
			else
				i = j + 1;
		}
		return count;
	}
	// steps: COB x alternating past +-threshold for >= hold frames (Obstacle CalcPitch); returns
	// the frames between alternations
	std::vector<int> alternations(const std::vector<Frame>& f, double threshold, int hold)
	{
		std::vector<int> periods;
		int side = 0, run = 0, run_side = 0, last = -1;
		for (size_t i = 0; i < f.size(); i++)
		{
			const int s = f[i].gx > threshold ? 1 : f[i].gx < -threshold ? -1 : 0;
			run = (s != 0 && s == run_side) ? run + 1 : 1;
			run_side = s;
			if (s != 0 && s != side && run >= hold)
			{
				if (last >= 0)
					periods.push_back((int)i - last);
				last = (int)i;
				side = s;
			}
		}
		return periods;
	}
	// Island Cycling (RPHpBikeInputPedal): COB x smoothed x0.5 a frame swinging +-0.2 past its
	// running average; the step periods
	std::vector<int> bike_steps(const std::vector<Frame>& f)
	{
		std::vector<int> periods;
		double s = 0, avg = 0;
		int side = 0, last = -1;
		for (size_t i = 0; i < f.size(); i++)
		{
			s += 0.5 * (f[i].gx - s);
			avg += (f[i].gx - avg) / 60.0;
			const int now = s > avg + 0.2 ? 1 : s < avg - 0.2 ? -1 : 0;
			if (now != 0 && now != side)
			{
				if (last >= 0)
					periods.push_back((int)i - last);
				last = (int)i;
				side = now;
			}
		}
		return periods;
	}
	double median(std::vector<int> v)
	{
		if (v.empty())
			return 0;
		std::sort(v.begin(), v.end());
		return v[v.size() / 2];
	}
	bool idle_exact(const Frame& f, double load = 1.0, double x = 0, double y = 0)
	{
		return f.load == load && f.x == x && f.y == y && f.active == 0;
	}
}

static void test_board_gestures()
{
	// the detectors reject standing still and the earlier guessed shapes (negative controls)
	{
		BoardSim sim;
		sim.run(120);
		CHECK(!trampoline_jump(sim.frames) && !obstacle_jump(sim.frames) && kungfu_bends(sim.frames) == 0);
		// the old Jump preset: 0 for 0.3 s, then 150% for 0.15 s
		BoardSim old;
		old.run(60);
		old.binding_load = 0;
		old.run(18);
		old.binding_load = 1.5;
		old.run(9);
		old.binding_load = 1;
		old.run(60);
		CHECK(!trampoline_jump(old.frames));
		CHECK(longest_run(old.frames, [](const Frame& x) { return x.raw <= 0.05; }) >= 8); // Obstacle quits
		CHECK(!obstacle_jump(old.frames));
		// the old Bob: a 60..100% triangle at 1.5 Hz falls at exactly 0.02/f
		BoardSim tri;
		for (int i = 0; i < 180; i++)
		{
			const double phase = std::fmod(i / 40.0, 1.0);
			tri.binding_load = 1 - 0.4 * (1 - std::abs(2 * phase - 1)); // 1 -> 0.6 -> 1 over 40 f
			tri.run(1);
		}
		CHECK(kungfu_bends(tri.frames) == 0);
		CHECK(std::none_of(tri.frames.begin(), tri.frames.end(), [](const Frame& x) { return x.raw > 1.0 + 1e-6; }));
	}

	// Jump: 1.8 for 6 f, 0.4 for 8 f, back over 4 f
	{
		BoardSim sim;
		sim.run(30);
		const size_t from = sim.frames.size();
		sim.run(3, {kJump}); // a tap
		sim.run(60);
		const auto f = sim.since(from);
		CHECK(near_f(f[0].load, 1.8) && near_f(f[5].load, 1.8) && near_f(f[6].load, 0.4) && near_f(f[13].load, 0.4));
		CHECK(near_f(f[18].load, 1.0, 0.01) && f[19].load == 1.0);
		CHECK(trampoline_jump(f));                                                        // > 1.35 then < 0.85
		CHECK(longest_run(f, [](const Frame& x) { return x.ratio4 < 0.05; }) == 0);        // Trampoline air warning
		CHECK(std::any_of(f.begin(), f.end(), [](const Frame& x) { return x.ratio4 >= 1.4; })); // Ski Jump take-off
		CHECK(longest_run(f, [](const Frame& x) { return x.ratio4 <= 0.01; }) < 5);        // Ski Jump foul
		CHECK(obstacle_jump(sim.frames));                                                  // Obstacle Course
		CHECK(longest_run(f, [](const Frame& x) { return x.raw <= 0.05; }) < 8);           // Obstacle quit
		CHECK(std::any_of(f.begin(), f.end(), [](const Frame& x) { return x.raw > 1.6; })); // Climbing, Diving
		CHECK(std::any_of(f.begin(), f.end(), [](const Frame& x) { return x.raw > 1.1; })); // Dance load slot
		CHECK(idle_exact(f.back()));
		// a held key jumps once
		const size_t held = sim.frames.size();
		sim.run(60, {kJump});
		CHECK(trampoline_jump(sim.since(held)));
		CHECK(idle_exact(sim.frames.back(), 1.0));
	}

	// Squat: a tap is a knee bend (Kung Fu), a hold a squat (Dance load < 0.7, N-Back 0.5-0.8)
	{
		BoardSim sim;
		sim.run(30);
		size_t from = sim.frames.size();
		sim.run(6, {kSquat}); // ~100 ms tap
		sim.run(40);
		auto f = sim.since(from);
		CHECK_EQ(kungfu_bends(f), 1);
		CHECK(std::all_of(f.begin(), f.end(), [](const Frame& x) { return x.raw < 1.2; })); // Island Flyer peak < 1.3
		CHECK(idle_exact(f.back()));
		from = sim.frames.size();
		sim.run(40, {kSquat});
		f = sim.since(from);
		CHECK(near_f(f.back().load, 0.6));
		CHECK(longest_run(f, [](const Frame& x) { return x.raw < 0.7; }) >= 10);
		CHECK(std::any_of(f.begin(), f.end(), [](const Frame& x) { return x.ratio4 >= 0.5 && x.ratio4 <= 0.8; }));
		from = sim.frames.size();
		sim.run(40);
		f = sim.since(from);
		CHECK(std::any_of(f.begin(), f.end(), [](const Frame& x) { return near_f(x.load, 1.15); })); // overshoot
		CHECK(idle_exact(f.back()));
	}

	// Bob: a Kung Fu bend each cycle, above 1.1 each cycle (Dance), dips under 0.985 (Island Flyer)
	{
		BoardSim sim;
		sim.run(30);
		const size_t from = sim.frames.size();
		sim.run(180, {kBob}); // 3 s = 4.5 cycles
		const size_t released = sim.frames.size();
		sim.run(60);
		const auto f = sim.since(from);
		const auto held = std::vector<Frame>(f.begin(), f.begin() + 180);
		CHECK(kungfu_bends(held) >= 4);
		int peaks = 0, dips = 0;
		for (size_t i = 1; i < held.size(); i++)
		{
			peaks += held[i].raw > 1.1 && held[i - 1].raw <= 1.1;
			dips += held[i].ratio4 < 0.985 && held[i - 1].ratio4 >= 0.985;
		}
		CHECK(peaks >= 4);
		CHECK(dips >= 4);
		CHECK(std::all_of(f.begin(), f.end(), [](const Frame& x) { return x.raw < 1.3 && x.raw > 0.55; }));
		// the cycle in progress finishes, then exactly 1
		CHECK(idle_exact(sim.frames.back()));
		CHECK(released > 0);
	}

	// Feet (Basic Step poses, 4f): left, both, right, off; Lift = knee up
	{
		BoardSim sim;
		sim.run(10);
		const auto pose = [&](std::initializer_list<Gesture> held) { sim.run(20, held); return sim.frames.back(); };
		auto f = pose({kLeftFoot});
		CHECK(f.gx < -0.01 && f.ratio4 >= 0.25 && f.ratio4 <= 0.75);
		CHECK(near_f(f.gx, -0.52, 0.02)); // about -0.5 (audit)
		f = pose({kLeftFoot, kRightFoot});
		CHECK(std::abs(f.gx) <= 0.7 && f.ratio4 >= 0.95);
		f = pose({kRightFoot});
		CHECK(f.gx > 0.01 && f.ratio4 >= 0.25 && f.ratio4 <= 0.75);
		f = pose({kRightFoot, kLift});
		CHECK(f.ratio4 >= 1.0 && f.gx > -0.3); // knee up, not past 0.3 on the wrong side
		f = pose({});
		CHECK(f.kg < 2.0 && std::abs(f.gx) < 0.05); // off
		sim.run(2 * 60);                              // after 2 s with no foot: standing again
		CHECK(idle_exact(sim.frames.back()));
	}

	// March / Sprint: Obstacle running (+-0.5 for >= 4 f, alternating), Island Cycling pace
	{
		BoardSim sim;
		sim.run(30);
		size_t from = sim.frames.size();
		sim.run(10 * 24, {kMarch});
		auto f = sim.since(from);
		auto p = alternations(f, 0.5, 4);
		CHECK(p.size() >= 8);
		CHECK(median(p) == 24);
		CHECK(std::all_of(f.begin(), f.end(), [](const Frame& x) { return x.ratio4 > 0.5; }));
		auto bike = bike_steps(f);
		CHECK(median(bike) == 24); // mid pace (22..40)
		sim.run(10);
		CHECK(idle_exact(sim.frames.back()));
		from = sim.frames.size();
		sim.run(20 * 11, {kSprint});
		f = sim.since(from);
		bike = bike_steps(f);
		CHECK(bike.size() >= 10);
		CHECK(median(bike) < 13); // sprint
		CHECK(median(alternations(f, 0.5, 4)) == 11);
		// Walking test: crossing +-0.35 with ratio >= 0.5
		CHECK(alternations(f, 0.35, 1).size() >= 10);
	}

	// Circle: Hula (after a 0.1 dead zone the stick is > 0.15 long and turns > 2 deg/f in its direction)
	for (const auto dir : {kCircleCW, kCircleCCW})
	{
		BoardSim sim;
		sim.run(10);
		const size_t from = sim.frames.size();
		sim.run(120, {dir});
		const auto f = sim.since(from);
		int good = 0;
		for (size_t i = 5; i < f.size(); i++)
		{
			const double len = std::hypot(f[i].gx, f[i].gy) - 0.1;
			double d = (std::atan2(f[i].gy, f[i].gx) - std::atan2(f[i - 1].gy, f[i - 1].gx)) * 180.0 / 3.14159265358979;
			while (d > 180) d -= 360;
			while (d < -180) d += 360;
			const double along = dir == kCircleCW ? -d : d; // clockwise seen from above: the angle falls
			good += len > 0.15 && along > 2.0 && along < 25.0;
		}
		CHECK(good >= (int)(f.size() - 5) * 95 / 100);
		CHECK(near_f(std::hypot(f.back().gx, f.back().gy), 0.6, 0.05));
		sim.run(5);
		CHECK(idle_exact(sim.frames.back()));
	}

	// Sit: the Luge start gate (ratio 0.1..0.9, change <= 0.3 kg and COB average <= 0.1 over 10 f)
	{
		const auto luge_gate = [](const std::vector<Frame>& f) {
			if (f.size() < 10)
				return false;
			double lo = 1e9, hi = -1e9, cob = 0;
			for (size_t i = f.size() - 10; i < f.size(); i++)
			{
				if (f[i].ratio4 < 0.1 || f[i].ratio4 > 0.9)
					return false;
				lo = std::min(lo, f[i].kg);
				hi = std::max(hi, f[i].kg);
				cob += f[i].bwx / 10;
			}
			return hi - lo <= 0.3 && std::abs(cob) <= 0.1;
		};
		BoardSim sim;
		sim.run(30);
		CHECK(!luge_gate(sim.frames)); // standing doesn't pass
		sim.run(1, {kSit});            // toggle on
		sim.run(20);
		CHECK(luge_gate(sim.frames));
		CHECK(near_f(sim.frames.back().load, 0.8));
		// Rock: 0.7..0.95, and the COB y goes 0.05 behind its IIR average on each push
		const size_t from = sim.frames.size();
		sim.run(10 * 60, {kRock});
		const auto f = sim.since(from);
		CHECK(std::all_of(f.begin(), f.end(), [](const Frame& x) { return x.raw > 0.69 && x.raw < 0.96; }));
		double ave = 0;
		int pushes = 0;
		bool in_push = false;
		for (size_t i = 0; i < f.size(); i++)
		{
			ave = (179 * ave + f[i].bwy) / 180;
			const bool push = f[i].bwy < ave - 0.05;
			if (push && !in_push && i >= 3 * 60)
				pushes++;
			in_push = push;
		}
		CHECK(pushes >= 6); // one a second over the last 7 s
		sim.run(10);
		CHECK(near_f(sim.frames.back().load, 0.8)); // still sitting
		sim.run(1, {kSit});                          // toggle off
		CHECK(idle_exact(sim.frames.back()));
	}

	// idle: no gesture leaves anything behind; the re-weigh (60-frame mean within 0.3 kg) passes
	{
		BoardSim sim;
		sim.run(5, {kJump});
		sim.run(5, {kSquat});
		sim.run(30, {kBob});
		sim.run(30, {kMarch, kCircleCW});
		sim.run(120);
		const auto f = sim.since(sim.frames.size() - 60);
		CHECK(std::all_of(f.begin(), f.end(), [](const Frame& x) { return idle_exact(x) && x.raw == 1.0; }));
		double lo = 1e9, hi = -1e9;
		for (const auto& x : f)
		{
			lo = std::min(lo, x.kg);
			hi = std::max(hi, x.kg);
		}
		CHECK(hi - lo <= 0.3);
	}

	// composition
	{
		// the rule
		Output g;
		g.load_add = 0.8;
		g.load_scale = 0.5;
		g.x = 0.3;
		auto c = Compose(0.6, 0.9, -0.2, g);
		CHECK(near_f(c.load, 0.7) && near_f(c.x, 1.0) && near_f(c.y, -0.2)); // (0.6 + 0.8) x 0.5; x clamped
		c = Compose(0.37, 0.1, 0.2, Output{});
		CHECK(c.load == 0.37 && c.x == 0.1 && c.y == 0.2); // nothing active: the bindings exactly

		// March with a mouse lean: the steps alternate around the lean (Island Cycling still steps)
		BoardSim sim;
		sim.base_x = 0.3 * 27.0 / 43.0; // the mouse at 30% right
		sim.run(30);
		size_t from = sim.frames.size();
		sim.run(10 * 24, {kMarch});
		auto f = sim.since(from);
		CHECK(median(bike_steps(f)) == 24);
		double mean = 0;
		for (const auto& x : f)
			mean += x.bwx / f.size();
		CHECK(near_f(mean, 0.3 * 27.0 / 43.0, 0.05));
		sim.run(10);
		CHECK(idle_exact(sim.frames.back(), 1.0, 0.3 * 27.0 / 43.0, 0));

		// Jump during March: the jump fires and the steps go on
		sim.base_x = 0;
		from = sim.frames.size();
		sim.run(48, {kMarch});
		sim.run(4, {kMarch, kJump});
		sim.run(48, {kMarch});
		f = sim.since(from);
		CHECK(trampoline_jump(f));
		CHECK(alternations(f, 0.5, 4).size() >= 3);

		// a Load binding (Water Gun resting foot) with a Squat on top: additive
		BoardSim wg;
		wg.binding_load = 0.1;
		wg.run(10);
		CHECK(wg.frames.back().load == 0.1);
		wg.run(20, {kSquat});
		CHECK(near_f(wg.frames.back().load, -0.3)); // 0.1 + (0.6 - 1): the total clamps at 0 kg
		CHECK(wg.frames.back().kg == 0.0);

		// one foot + Squat: half the (dipped) weight on that foot
		BoardSim fs;
		fs.run(20, {kLeftFoot, kSquat});
		CHECK(near_f(fs.frames.back().load, 0.3));
		CHECK(fs.frames.back().x < 0);
	}
}

int main()
{
	test_parse_and_print();
	test_eval();
	test_list_editing();
	test_profile();
	test_mouse_inputs();
	test_mouse_conversion();
	test_default_device();
	test_keyboard_mouse_names();
	test_migration();
	test_board_load();
	test_board_gestures();
	if (g_failures)
	{
		std::printf("%d failure(s)\n", g_failures);
		return 1;
	}
	std::printf("all input expression tests passed\n");
	return 0;
}
