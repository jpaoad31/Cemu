#pragma once

#include "wxgui/input/panels/InputPanel.h"
#include "input/emulated/BalanceBoardController.h"

class wxGridBagSizer;
class wxPointerBox;
class wxSlider;
class wxStaticText;
class wxButton;
class wxTimer;
class wxTimerEvent;
class wxCheckBox;
class wxTextCtrl;
class wxGauge;

class BalanceBoardInputPanel : public InputPanel
{
public:
	BalanceBoardInputPanel(wxWindow* parent);
	~BalanceBoardInputPanel() override;

	void on_timer(const EmulatedControllerPtr& emulated_controller, const ControllerPtr& controller) override;
	void load_controller(const EmulatedControllerPtr& emulated_controller) override;

private:
	void add_button_row(sint32 row, sint32 column, BalanceBoardController::ButtonId button_id);
	wxSlider* add_setting_row(sint32 row, sint32 column, const wxString& name, int min, int max, wxStaticText*& value_text);

	void on_setting_changed(wxCommandEvent& event);
	void update_setting_texts();

	wxGridBagSizer* m_item_sizer;
	wxPointerBox* m_draw; // centre of balance
	void show_balance(bool has_point, float x, float y); // x right, y front, -1..1

	wxSlider* m_weight;
	wxSlider* m_foot_separation;
	wxSlider* m_foot_length;
	wxSlider* m_battery;
	wxStaticText* m_weight_text;
	wxStaticText* m_foot_separation_text;
	wxStaticText* m_foot_length_text;
	wxStaticText* m_battery_text;

	wxStaticText* m_status;

	// the Weight group (Load, Load offset) and the Gestures group
	void add_weight_group(wxSizer* sizer);
	void on_mapping_action(MappingControl* control, MappingControl::Action action) override;
	wxGauge* m_load_gauge;
	wxStaticText* m_load_text;
	wxStaticText* m_gesture_text;

#ifdef HAS_IOBLUETOOTH
	// macOS: connect a real board over IOBluetooth (no pairing)
	void on_bt_connect(wxCommandEvent& event);
	void on_bt_cancel(wxCommandEvent& event);
	void on_bt_timer(wxTimerEvent& event);
	wxButton* m_bt_connect = nullptr;
	wxButton* m_bt_cancel = nullptr;
	wxStaticText* m_bt_status = nullptr;
	wxTimer* m_bt_timer = nullptr;
#endif

#ifdef SUPPORTS_WIIMOTE
	// Wii BT Bridge (UDP): a Pico W / Pi that connects real Wii devices for Cemu
#endif

	std::weak_ptr<BalanceBoardController> m_board;
};
