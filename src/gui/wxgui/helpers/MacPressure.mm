// Trackpad pressure for the Keyboard/Mouse device's "Trackpad Pressure" input (fork addition, see
// INPUT_REWORK.md). An app-wide local event monitor: on a left mouse down it asks AppKit for the
// generic pressure behaviour (one continuous 0..1 stage, no force-click detent), then forwards the
// pressure events' value to MouseState; the click's end (or no stage) is 0. Events are passed on.

#import <AppKit/AppKit.h>

#include "input/MouseState.h"

void MacPressure_Install()
{
	static id s_monitor = nil;
	if (s_monitor)
		return;
	const NSEventMask mask = NSEventMaskPressure | NSEventMaskLeftMouseDown | NSEventMaskLeftMouseUp;
	s_monitor = [NSEvent addLocalMonitorForEventsMatchingMask:mask handler:^NSEvent*(NSEvent* event) {
		switch (event.type)
		{
		case NSEventTypeLeftMouseDown:
		{
			// applies to this click's event sequence: pressure 0..1 in one stage, no detent
			NSPressureConfiguration* config = [[NSPressureConfiguration alloc] initWithPressureBehavior:NSPressureBehaviorPrimaryGeneric];
			[config set];
			break;
		}
		case NSEventTypePressure:
		{
			// stage 0: released; stage 2 (a force click, if the generic behaviour wasn't used): full
			const float value = event.stage <= 0 ? 0.0f : event.stage >= 2 ? 1.0f : event.pressure;
			MouseState::Get().on_pressure(value);
			break;
		}
		case NSEventTypeLeftMouseUp:
			MouseState::Get().on_pressure(0.0f);
			break;
		default:
			break;
		}
		return event;
	}];
}
