// Gives the machine a second screen with two pixels to each point and makes
// it the main one, until the program is ended: for sharp pictures from a
// machine without such a screen. The classes are CoreGraphics' own but in
// none of its headers; only this test tool uses them.
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>

@interface CGVirtualDisplayMode : NSObject
- (instancetype)initWithWidth:(unsigned int)width height:(unsigned int)height refreshRate:(double)rate;
@end
@interface CGVirtualDisplaySettings : NSObject
@property(nonatomic, strong) NSArray<CGVirtualDisplayMode *> *modes;
@property(nonatomic) unsigned int hiDPI;
@end
@interface CGVirtualDisplayDescriptor : NSObject
@property(nonatomic, strong) dispatch_queue_t queue;
@property(nonatomic, strong) NSString *name;
@property(nonatomic) unsigned int maxPixelsWide;
@property(nonatomic) unsigned int maxPixelsHigh;
@property(nonatomic) CGSize sizeInMillimeters;
@property(nonatomic) unsigned int serialNum;
@property(nonatomic) unsigned int productID;
@property(nonatomic) unsigned int vendorID;
@end
@interface CGVirtualDisplay : NSObject
@property(nonatomic, readonly) unsigned int displayID;
- (instancetype)initWithDescriptor:(CGVirtualDisplayDescriptor *)descriptor;
- (BOOL)applySettings:(CGVirtualDisplaySettings *)settings;
@end

int main()
{
    @autoreleasepool
    {
        CGVirtualDisplayDescriptor *descriptor = [[CGVirtualDisplayDescriptor alloc] init];
        descriptor.queue = dispatch_get_main_queue();
        descriptor.name = @"Sharp";
        descriptor.maxPixelsWide = 2560;
        descriptor.maxPixelsHigh = 1800;
        descriptor.sizeInMillimeters = CGSizeMake(300, 210);
        descriptor.serialNum = 1;
        descriptor.productID = 1;
        descriptor.vendorID = 1;
        CGVirtualDisplay *display = [[CGVirtualDisplay alloc] initWithDescriptor:descriptor];
        CGVirtualDisplaySettings *settings = [[CGVirtualDisplaySettings alloc] init];
        settings.hiDPI = 1;
        settings.modes = @[ [[CGVirtualDisplayMode alloc] initWithWidth:1280 height:900 refreshRate:60] ];
        if (display == nil || ![display applySettings:settings])
        {
            printf("no second screen\n");
            return 1;
        }
        [NSThread sleepForTimeInterval:2];
        CGDisplayConfigRef change = nullptr;
        CGBeginDisplayConfiguration(&change);
        const CGDirectDisplayID first = CGMainDisplayID();
        CGConfigureDisplayOrigin(change, display.displayID, 0, 0);
        if (first != display.displayID)
            CGConfigureDisplayOrigin(change, first, 1280, 0);
        printf("main screen: %d\n", CGCompleteDisplayConfiguration(change, kCGConfigureForAppOnly));
        fflush(stdout);
        dispatch_main();
    }
}
