#include "Cafe/HW/Latte/Renderer/MetalView.h"

@implementation MetalView

-(BOOL) wantsUpdateLayer { return YES; }

// Fork: invisible to mouse hit-testing, so the wx canvas underneath is the hit view. wxWidgets
// (osx/cocoa/window.mm, mouseEvent) drops a mouseMoved: unless the hit view is its own view, so with
// this view on top the canvas only saw moves while a button was held (drags aren't filtered): the
// Keyboard/Mouse cursor inputs followed the mouse only during clicks. Clicks reach the canvas directly.
-(NSView*) hitTest: (NSPoint)point { return nil; }

+(Class) layerClass { return [CAMetalLayer class]; }

// copied from https://github.com/KhronosGroup/MoltenVK/blob/master/Demos/Cube/macOS/DemoViewController.m

-(CALayer*) makeBackingLayer
{
	CALayer* layer = [self.class.layerClass layer];
	CGSize viewScale = [self convertSizeToBacking: CGSizeMake(1.0, 1.0)];
	layer.contentsScale = MIN(viewScale.width, viewScale.height);
	return layer;
}

-(BOOL) layer: (CALayer *)layer shouldInheritContentsScale: (CGFloat)newScale fromWindow: (NSWindow *)window
{
	if (newScale == layer.contentsScale) { return NO; }

	layer.contentsScale = newScale;
	return YES;
}
@end
