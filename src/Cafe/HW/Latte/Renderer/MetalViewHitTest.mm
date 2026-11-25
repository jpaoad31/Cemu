// Standalone check (not in CMake): the renderer's MetalView over a canvas leaves the canvas as the
// hit view, so wxWidgets delivers hover moves (mouseMoved:) to the canvas. Build and run:
//   clang++ -std=c++20 -fobjc-arc -I src src/Cafe/HW/Latte/Renderer/MetalViewHitTest.mm \
//     src/Cafe/HW/Latte/Renderer/MetalView.mm -framework Cocoa -framework QuartzCore -o /tmp/hittest && /tmp/hittest
#import <Cocoa/Cocoa.h>
#include "Cafe/HW/Latte/Renderer/MetalView.h"
int main()
{
	@autoreleasepool
	{
		[NSApplication sharedApplication];
		NSWindow* w = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 200, 100) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:YES];
		NSView* canvas = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 200, 100)];
		[w.contentView addSubview:canvas];
		MetalView* child = [[MetalView alloc] initWithFrame:canvas.bounds];
		child.wantsLayer = YES;
		[canvas addSubview:child];
		NSView* hit = [w.contentView hitTest:NSMakePoint(50, 50)];
		const bool ok = hit == canvas;
		printf("hit view is %s: %s\n", hit == canvas ? "the canvas" : hit == child ? "the MetalView" : "other", ok ? "ok" : "FAIL");
		return ok ? 0 : 1;
	}
}
