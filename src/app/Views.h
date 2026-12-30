#pragma once
#import "Localization.h"
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include "Model.h"
#include "Theme.h"
#include "HeadroomCache.h"

// The editor has a single window. All view colors are applied on the main thread.
static heq::themes::Theme theme;

static NSColor *rgb(unsigned color) {
    return [NSColor colorWithSRGBRed:((color>>16)&255)/255.0 green:((color>>8)&255)/255.0 blue:(color&255)/255.0 alpha:1];
}
static NSColor *accent(){return rgb(theme.accent);}
static NSColor *muted(){return rgb(theme.muted);}
static NSFont *font(CGFloat size,CGFloat weight=NSFontWeightRegular) {return [NSFont systemFontOfSize:size weight:weight];}
static NSFont *digits(CGFloat size) {return [NSFont monospacedDigitSystemFontOfSize:size weight:NSFontWeightMedium];}

@interface HEQCatalogRow : NSTableRowView
@end
@implementation HEQCatalogRow
- (void)drawSelectionInRect:(NSRect)dirtyRect {
    [rgb(theme.selection) setFill];NSRectFill(self.bounds);
    [accent() setFill];NSRectFill(NSMakeRect(0,3,3,NSHeight(self.bounds)-6));
}
@end

@interface HEQPane : NSView
@property(copy) void (^onLayout)(void);
@property(copy) void (^onFile)(NSURL *);
@end
@implementation HEQPane
- (BOOL)isFlipped { return YES; }
- (void)layout { [super layout]; if(self.onLayout) self.onLayout(); }
- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
    return self.onFile && [sender.draggingPasteboard canReadObjectForClasses:@[NSURL.class]
            options:@{NSPasteboardURLReadingFileURLsOnlyKey:@YES}] ? NSDragOperationCopy : NSDragOperationNone;
}
- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    NSURL *url=[sender.draggingPasteboard readObjectsForClasses:@[NSURL.class]
       options:@{NSPasteboardURLReadingFileURLsOnlyKey:@YES}].firstObject;
    if (!url || !self.onFile) return NO;
    self.onFile(url);
    return YES;
}
@end
static HEQPane *pane(NSView *parent,unsigned color,CGFloat radius=0) {
    HEQPane *v=[[HEQPane alloc] initWithFrame:NSZeroRect];
    v.wantsLayer=YES; v.layer.backgroundColor=rgb(color).CGColor; v.layer.cornerRadius=radius;
    if (parent) [parent addSubview:v];
    return v;
}
static NSTextField *label(NSView *parent,NSString *text,CGFloat size,NSColor *color=nil,CGFloat weight=NSFontWeightRegular) {
    NSTextField *v=[NSTextField labelWithString:text];
    v.font=font(size,weight); v.textColor=color?:rgb(theme.foreground);
    v.lineBreakMode=NSLineBreakByTruncatingTail; v.maximumNumberOfLines=1;
    [parent addSubview:v];return v;
}
static NSButton *button(NSView *parent,NSString *text,id target,SEL action,NSString *icon=nil) {
    NSButton *b=[NSButton buttonWithTitle:text target:target action:action];
    b.bezelStyle=NSBezelStyleRounded; b.font=font(12,NSFontWeightMedium);
    if (icon) {
        b.image=[NSImage imageWithSystemSymbolName:icon accessibilityDescription:text.length?text:nil];
        b.imagePosition=text.length?NSImageLeft:NSImageOnly;
        if (!text.length) { b.bordered=NO; b.contentTintColor=muted(); }
    }
    [parent addSubview:b];return b;
}
static NSTextField *field(NSView *parent,id target,SEL action) {
    NSTextField *f=[[NSTextField alloc] initWithFrame:NSZeroRect];
    f.target=target; f.action=action; f.font=digits(13);
    f.alignment=NSTextAlignmentRight;f.bezelStyle=NSTextFieldRoundedBezel;
    f.cell.sendsActionOnEndEditing=YES;
    [parent addSubview:f];return f;
}
static NSPopUpButton *popup(NSView *parent,NSArray *items,id target,SEL action) {
    NSPopUpButton *b=[[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO];
    [b addItemsWithTitles:items]; b.target=target; b.action=action; b.font=font(12);
    [parent addSubview:b];return b;
}
static NSScrollView *scroll(NSView *parent) {
    NSScrollView *v=[[NSScrollView alloc] initWithFrame:NSZeroRect];
    v.hasVerticalScroller=YES; v.autohidesScrollers=YES; v.drawsBackground=NO;
    v.borderType=NSNoBorder; [parent addSubview:v]; return v;
}

// AppKit can send several drag actions without a separate mouse-up action.
// Finish the undo group once tracking returns, including a click on the track.
@interface HEQSlider : NSSlider
@property BOOL trackingGain;
@end
@implementation HEQSlider
- (void)mouseDown:(NSEvent *)event {
    if(!self.enabled)return;
    self.trackingGain=YES;[super mouseDown:event];self.trackingGain=NO;
    [self sendAction:self.action to:self.target];
}
@end
static HEQSlider *gainSlider(NSView *parent,id target,SEL action,double lo,double hi) {
    HEQSlider *slider=[[HEQSlider alloc]initWithFrame:NSMakeRect(0,0,130,22)];
    slider.minValue=lo;slider.maxValue=hi;slider.doubleValue=0;
    slider.target=target;slider.action=action;slider.continuous=YES;slider.trackFillColor=accent();
    [parent addSubview:slider];return slider;
}

@interface HEQGraph : NSView {
    EQConfig curve;
    NSInteger chosen, drag;
    double extent, dragExtent;
    double responseDBs[2][601];
    BOOL hasResponse, separate, moved;
}
@property(readonly) BOOL draggingBand;
- (void)cancelDrag;
@property(copy) void (^onSelect)(NSInteger);
@property(copy) void (^onMove)(NSInteger,double,double,BOOL);
@property(copy) void (^onAdd)(double,double);
- (void)show:(const EQConfig&)c active:(NSInteger)index;
@end
@implementation HEQGraph
- (BOOL)draggingBand {return drag>=0;}
- (void)cancelDrag {drag=-1;moved=NO;}
- (BOOL)isFlipped { return YES; }
- (instancetype)initWithFrame:(NSRect)frame {
    if ((self=[super initWithFrame:frame])) {
        drag=chosen=-1; extent=12; self.wantsLayer=YES; self.layer.cornerRadius=12;
        self.layer.masksToBounds=YES; self.layer.backgroundColor=rgb(theme.plot).CGColor;
        self.toolTip=OT(@"Двойной щелчок добавляет полосу. Перетаскивайте точки, чтобы изменять частоту и усиление.");
    }return self;
}
- (double)x:(double)hz {return 46+std::log(hz/5)/std::log(4400.)*(self.bounds.size.width-68);}
- (double)y:(double)db {return 16+(1-db/extent)*0.5*(self.bounds.size.height-46);}
- (double)frequency:(double)x {return std::clamp(5*std::pow(4400.,(x-46)/(self.bounds.size.width-68)),5.,22000.);}
- (double)gain:(double)y {return std::clamp(extent*(1-2*(y-16)/(self.bounds.size.height-46)),-24.,24.);}
- (void)show:(const EQConfig&)c active:(NSInteger)index {
    const BOOL changed=!heq::studio::sameBands(curve,c);
    if(changed)hasResponse=NO;
    const BOOL selectionChanged=chosen!=index;
    double previousExtent=extent;
    curve=c; chosen=index;
    double high=12;
    for (int i=0;i<curve.count;i++) high=std::max(high,std::abs(curve.bands[i].db)+1);
    extent=drag>=0?dragExtent:std::ceil(high/6)*6;
    if(changed || selectionChanged || previousExtent!=extent || !hasResponse)self.needsDisplay=YES;
}
// Cache dB, not pixels. Resize, selection, theme and preamp changes never
// require another 601-point DSP evaluation. Hidden windows do no work.
- (void)sampleResponse {
    if(hasResponse)return;
    separate=NO;
    for(int i=0;i<curve.count;i++)if(curve.bands[i].channel && curve.bands[i].enabled)separate=YES;
    EQConfig shape=curve;shape.preamp=0;
    EQResponse response(shape);
    for(int i=0;i<=600;i++){
        const double hz=5*std::pow(4400.,i/600.);
        responseDBs[0][i]=response.db(hz,1);
        if(separate)responseDBs[1][i]=response.db(hz,2);
    }
    hasResponse=YES;
}
- (void)drawRect:(NSRect)dirty {
    [super drawRect:dirty];
    CGFloat w=NSWidth(self.bounds),h=NSHeight(self.bounds);
    if (w<200 || h<90) return;
    NSDictionary *style=@{NSFontAttributeName:digits(10), NSForegroundColorAttributeName:muted()};
    for (int hz : {10,20,50,100,200,500,1000,2000,5000,10000,20000}) {
        double x=std::round([self x:hz]);
        [rgb(theme.grid) setFill];NSRectFill(NSMakeRect(x,16,0.5,h-46));
        NSString *s=hz>=1000?[NSString stringWithFormat:@"%dk",hz/1000]:@(hz).stringValue;
        [s drawAtPoint:NSMakePoint(x-[s sizeWithAttributes:style].width/2,h-21) withAttributes:style];
    }
    double step=extent>18?12:6;
    for (int i=-int(extent/step);i<=int(extent/step);i++) {
        double y=std::round([self y:i*step]);
        [rgb(i?theme.gridY:theme.zero) setFill];NSRectFill(NSMakeRect(46,y,w-68,i?0.5:1));
        [[NSString stringWithFormat:@"%+.0f",i*step] drawAtPoint:NSMakePoint(12,y-7) withAttributes:style];
    }
    [self sampleResponse];
    [NSGraphicsContext saveGraphicsState];
    NSRectClip(NSMakeRect(45,9,w-65,h-32));
    for (int ch=separate?2:1;ch>=1;--ch) {
        NSColor *color=ch==1?accent():rgb(theme.right);
        NSBezierPath *path=[NSBezierPath bezierPath];
        for(int i=0;i<=600;i++) {
            double db=std::clamp(responseDBs[ch-1][i],-2*extent,2*extent);
            NSPoint pt=NSMakePoint(46+(w-68)*i/600.,[self y:db]);
            if(i==0)[path moveToPoint:pt]; else [path lineToPoint:pt];
        }
        NSBezierPath *area=[path copy];
        [area lineToPoint:NSMakePoint(w-22,[self y:0])];
        [area lineToPoint:NSMakePoint(46,[self y:0])];[area closePath];
        [[color colorWithAlphaComponent:0.09] setFill];[area fill];
        if(ch==2) {
            CGFloat dash[]={6,4};
            [path setLineDash:dash count:2 phase:0];
        }
        [color setStroke];path.lineWidth=2.1;[path stroke];
    }
    [NSGraphicsContext restoreGraphicsState];
    for (int pass=0;pass<2;pass++) for (int i=0;i<curve.count;i++) {
        if ((i==chosen)!=(pass==1)) continue;
        auto b=curve.bands[i];
        double x=[self x:b.hz], y=[self y:b.type<3?b.db:0];
        NSColor *c=b.enabled?(b.channel==2?rgb(theme.right):accent()):rgb(theme.inactive);
        NSBezierPath *node=[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(x-9,y-9,18,18)];
        [(i==chosen?c:rgb(theme.node)) setFill];[node fill];
        [c setStroke];node.lineWidth=1.4;[node stroke];
        NSString *s=@(i+1).stringValue;
        NSDictionary *a=@{NSFontAttributeName:font(10,NSFontWeightSemibold),NSForegroundColorAttributeName:i==chosen?rgb(theme.onAccent):c};
        auto size=[s sizeWithAttributes:a]; [s drawAtPoint:NSMakePoint(x-size.width/2,y-size.height/2) withAttributes:a];
    }
}
- (void)mouseDown:(NSEvent *)e {
    [self.window makeFirstResponder:nil];
    NSPoint p=[self convertPoint:e.locationInWindow fromView:nil];double nearest=16;
    [self cancelDrag];
    for(int i=0;i<curve.count;i++) {
        auto b=curve.bands[i];
        double dist=std::hypot([self x:b.hz]-p.x,[self y:b.type<3?b.db:0]-p.y);
        if (dist<nearest) {nearest=dist;drag=i;}
    }
    if (drag>=0) {dragExtent=extent;if(self.onSelect)self.onSelect(drag);}
    else if(e.clickCount==2 && self.onAdd)self.onAdd([self frequency:p.x],[self gain:p.y]);
}
- (void)mouseDragged:(NSEvent *)e {
    if(drag<0 || drag>=curve.count || !self.onMove)return;
    moved=YES;
    NSPoint p=[self convertPoint:e.locationInWindow fromView:nil];
    self.onMove(drag,[self frequency:p.x],[self gain:p.y],NO);
}
- (void)mouseUp:(NSEvent *)e {
    NSInteger i=drag;
    BOOL commit=moved;
    [self cancelDrag];
    if(commit && i>=0 && i<curve.count && self.onMove) self.onMove(i,curve.bands[i].hz,curve.bands[i].db,YES);
}
@end
