#import <AppKit/AppKit.h>
#include "Interface.hpp"
#include <clocale>

using namespace veil;
using namespace veil::ui;
namespace {
NSString* string(const std::string& s) {
    NSString* text = [[NSString alloc] initWithBytes:s.data() length:s.size() encoding:NSUTF8StringEncoding];
    return text ? text : @"暂时无法显示路径";
}
NSRect rect(ui::Rect r) { return NSMakeRect(r.x, r.y, r.w, r.h); }

NSColor* rgb(Color value) {
    return [NSColor colorWithSRGBRed:((value >> 16) & 255) / 255.0 green:((value >> 8) & 255) / 255.0
                               blue:(value & 255) / 255.0 alpha:1.0];
}

struct MacCanvas : Canvas {
    void box(ui::Rect r, int radius, Color fill, Color stroke, bool dashed) override {
        NSRect frame = rect(r);
        if (stroke) frame = NSInsetRect(frame, .5, .5);
        NSBezierPath* path = [NSBezierPath bezierPathWithRoundedRect:frame xRadius:radius yRadius:radius];
        [rgb(fill) setFill];
        [path fill];
        if (stroke) {
            if (dashed) {
                CGFloat pattern[] = {6, 5};
                [path setLineDash:pattern count:2 phase:0];
                path.lineWidth = 1.3;
            }
            [rgb(stroke) setStroke];
            [path stroke];
        }
    }

    void image(ui::Rect r, const std::string& name) override {
        static NSMutableDictionary<NSString*,NSImage*>* images = [NSMutableDictionary dictionary];
        NSString* key = string(name);
        if (!images[key]) {
            NSString* path = [NSBundle.mainBundle pathForResource:key ofType:@"png" inDirectory:@"art"];
            images[key] = [[NSImage alloc] initWithContentsOfFile:path];
        }
        [images[key] drawInRect:rect(r) fromRect:NSZeroRect operation:NSCompositingOperationSourceOver
                       fraction:1 respectFlipped:YES hints:@{NSImageHintInterpolation:@(NSImageInterpolationHigh)}];
    }

    void text(ui::Rect r, const std::string& value, int size, Color color, bool bold, Align align) override {
        NSFont* font = [NSFont systemFontOfSize:size weight:bold ? NSFontWeightSemibold : NSFontWeightRegular];
        NSMutableParagraphStyle* style = [[NSMutableParagraphStyle alloc] init];
        style.lineBreakMode = NSLineBreakByTruncatingMiddle;
        style.alignment = align == Align::Center ? NSTextAlignmentCenter :
                          align == Align::Right ? NSTextAlignmentRight : NSTextAlignmentLeft;
        NSDictionary* attr = @{NSFontAttributeName:font, NSForegroundColorAttributeName:rgb(color),
                               NSParagraphStyleAttributeName:style};
        NSString* str = string(value);
        CGFloat line = [str sizeWithAttributes:attr].height;
        NSRect frame = rect(r);
        frame.origin.y += round((r.h - line) / 2.0);
        frame.size.height = ceil(line) + 1;
        [str drawInRect:frame withAttributes:attr];
    }
};
} // namespace

@interface VeilButton : NSButton {
@public
    Button spec;
    BOOL hot;
    NSTrackingArea* tracking;
}
@end

@implementation VeilButton
- (BOOL)isFlipped { return YES; }
- (void)updateTrackingAreas {
    if (tracking) [self removeTrackingArea:tracking];
    tracking = [[NSTrackingArea alloc] initWithRect:NSZeroRect
        options:NSTrackingMouseEnteredAndExited | NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect
        owner:self userInfo:nil];
    [self addTrackingArea:tracking];
    [super updateTrackingAreas];
}
- (void)mouseEntered:(NSEvent*)event { hot = YES; self.needsDisplay = YES; }
- (void)mouseExited:(NSEvent*)event { hot = NO; self.needsDisplay = YES; }
- (void)resetCursorRects {
    if (self.enabled) [self addCursorRect:self.bounds cursor:NSCursor.pointingHandCursor];
}
- (void)drawRect:(NSRect)dirty {
    MacCanvas c;
    paintButton(c, spec, hot && self.enabled, self.highlighted);
    if (self.window.firstResponder == self && self.enabled) {
        [rgb(0x60b9ab) setStroke];
        [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(self.bounds, 2, 2) xRadius:8 yRadius:8] stroke];
    }
}
@end

@interface VeilView : NSView <NSTextFieldDelegate, NSDraggingDestination> {
    Session session;
    VeilButton* controls[Count];
    NSSecureTextField* password;
    NSSecureTextField* confirm;
    NSTimer* timer;
    fs::path lastChosenDirectory;
    BOOL dragging;
}
- (void)perform:(Command)command;
- (BOOL)allowClose;
@end

@implementation VeilView
- (BOOL)isFlipped { return YES; }
- (NSSecureTextField*)newField:(NSString*)placeholder {
    NSSecureTextField* field = [[NSSecureTextField alloc] initWithFrame:NSZeroRect];
    field.font = [NSFont systemFontOfSize:14];
    field.textColor = rgb(0x172f39);
    field.placeholderString = placeholder;
    field.accessibilityLabel = placeholder;
    field.focusRingType = NSFocusRingTypeNone;
    field.bordered = NO;
    field.bezeled = NO;
    field.drawsBackground = NO;
    field.delegate = self;
    field.usesSingleLineMode = YES;
    field.target = self;
    field.action = @selector(submit:);
    [self addSubview:field];
    return field;
}

- (instancetype)initWithFrame:(NSRect)frame {
    if ((self = [super initWithFrame:frame])) {
        [self registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
        password = [self newField:@"输入密码"];
        confirm = [self newField:@"再次输入密码"];
        for (int i = 1; i < Count; i++) {
            if (i == PasswordField || i == ConfirmField) continue;
            VeilButton* b = [[VeilButton alloc] initWithFrame:NSZeroRect];
            b.tag = i;
            b.bordered = NO;
            b.focusRingType = NSFocusRingTypeNone;
            b.target = self;
            b.action = @selector(click:);
            controls[i] = b;
            [self addSubview:b];
        }
        [self sync];
    }
    return self;
}

- (void)sync {
    for (VeilButton* b : controls) b.hidden = YES;
    for (const Button& spec : buttons(session)) {
        VeilButton* b = controls[spec.command];
        b->spec = spec;
        b->hot = NO;
        b.title = string(spec.title);
        b.accessibilityLabel = b.title;
        b.frame = rect(spec.rect);
        b.enabled = !session.busy() || (spec.command == Cancel && !session.cancelling);
        b.hidden = NO;
        b.needsDisplay = YES;
    }
    password.hidden = !session.editing();
    password.placeholderString = session.compress() ? @"建议使用随机长密码" : @"请输入原密码";
    password.accessibilityLabel = session.compress() ? @"设置密码（必填）" : @"压缩包密码";
    confirm.hidden = !session.editing() || !session.compress();
    password.frame = NSInsetRect(rect(fieldBox(session.compress(), false)), 12, 11);
    confirm.frame = NSInsetRect(rect(fieldBox(true, true)), 12, 11);
    password.nextKeyView = session.compress() ? confirm : controls[Start];
    confirm.nextKeyView = controls[Start];
    controls[ChangeLocation].toolTip = session.directory.empty() ? @"选择保存位置" : string(session.directory.string());
    self.toolTip = !session.input.empty() ? string(session.input.string()) : nil;
    self.needsDisplay = YES;
}

- (void)drawRect:(NSRect)dirty {
    MacCanvas c;
    Command focus = password.currentEditor ? PasswordField : confirm.currentEditor ? ConfirmField : None;
    paint(c, session, focus, dragging);
}

- (void)controlTextDidBeginEditing:(NSNotification*)notification { self.needsDisplay = YES; }
- (void)controlTextDidEndEditing:(NSNotification*)notification { self.needsDisplay = YES; }
- (void)controlTextDidChange:(NSNotification*)notification {
    session.hint.clear();
    self.needsDisplay = YES;
}

- (void)alert:(NSString*)title text:(NSString*)text {
    NSAlert* alert = [[NSAlert alloc] init];
    alert.messageText = title;
    alert.informativeText = text;
    alert.alertStyle = NSAlertStyleInformational;
    [alert addButtonWithTitle:@"知道了"];
    [alert beginSheetModalForWindow:self.window completionHandler:nil];
}

- (void)clearFields {
    [self.window makeFirstResponder:nil];
    password.stringValue = @"";
    confirm.stringValue = @"";
}

- (void)acceptURL:(NSURL*)url {
    try {
        const bool keep = session.editing() && session.compress();
        session.select(url.fileSystemRepresentation);
        if (!keep) [self clearFields];
        [self sync];
        [self.window makeFirstResponder:password];
    } catch (const std::exception& e) {
        [self alert:@"无法选择" text:string(e.what())];
    }
}

// An open panel grants access to the selected source, not its parent. Let the
// user choose a specific output folder before first writing in protected locations.
- (BOOL)needsDestinationPanel {
    if (session.input.empty() || session.verify() || !session.directory.empty()) return NO;
    const fs::path parent = session.input.parent_path();
    if (parent == lastChosenDirectory) return NO;
    auto inside = [&](const fs::path& root) {
        auto relative = parent.lexically_relative(root);
        return !relative.empty() && *relative.begin() != "..";
    };
    const fs::path home(NSHomeDirectory().fileSystemRepresentation);
    return inside(home / "Documents") || inside(home / "Desktop") || inside(home / "Downloads") ||
           inside(home / "Library/Mobile Documents") || inside("/Volumes");
}

- (void)choose:(Command)what startAfterSelection:(BOOL)startAfter {
    NSOpenPanel* panel = NSOpenPanel.openPanel;
    panel.allowsMultipleSelection = NO;
    panel.resolvesAliases = NO;
    panel.canChooseDirectories = what != ChooseFile;
    panel.canChooseFiles = what == ChooseFile;
    panel.canCreateDirectories = what == ChangeLocation;
    panel.prompt = what == ChangeLocation ? @"保存到这里" : @"选择";
    if (startAfter) panel.message = @"请选择保存位置。默认保存在原件旁，也可以选择其他文件夹。";
    if (what == ChangeLocation && !session.input.empty()) {
        auto dir = session.directory.empty() ? session.input.parent_path() : session.directory;
        panel.directoryURL = [NSURL fileURLWithPath:string(dir.string()) isDirectory:YES];
    }
    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse answer) {
        if (answer != NSModalResponseOK) return;
        if (what == ChangeLocation) {
            self->session.directory = panel.URL.fileSystemRepresentation;
            self->lastChosenDirectory = self->session.directory;
            [self sync];
            if (startAfter) [self perform:Start];
        } else {
            [self acceptURL:panel.URL];
        }
    }];
}

- (void)submit:(id)sender {
    if (sender == password && session.compress() && password.stringValue.length && confirm.stringValue.length == 0) {
        [self.window makeFirstResponder:confirm];
    } else {
        [self perform:Start];
    }
}

- (void)start {
    // Use explicit byte lengths so password equality follows the CLI's UTF-8 rules.
    NSString* p = password.stringValue;
    NSString* q = confirm.stringValue;
    auto bytes = [](NSString* s) {
        return std::string_view(s.UTF8String, [s lengthOfBytesUsingEncoding:NSUTF8StringEncoding]);
    };
    Command invalid = session.start(bytes(p), bytes(q), [self needsDestinationPanel]);
    if (invalid == ChangeLocation) {
        [self choose:ChangeLocation startAfterSelection:YES];
        return;
    }
    if (invalid != None) {
        if (invalid == PasswordField || invalid == ConfirmField)
            [(invalid == PasswordField ? password : confirm) selectText:nil];
        else [self.window makeFirstResponder:controls[ChooseFile]];
        self.needsDisplay = YES;
        return;
    }
    [self clearFields];
    [self sync];
    timer = [NSTimer scheduledTimerWithTimeInterval:1.0/30 target:self selector:@selector(tick:) userInfo:nil repeats:YES];
}

- (void)tick:(NSTimer*)sender {
    if (!session.poll()) {
        [self setNeedsDisplayInRect:NSMakeRect(20, 263, 532, 160)];
        return;
    }
    [timer invalidate];
    timer = nil;
    [self sync];
    if (!session.failure.empty()) [self alert:@"操作未完成" text:string(session.failure)];
    if (!session.success) [self.window makeFirstResponder:password];
}

- (void)click:(NSButton*)sender { [self perform:static_cast<Command>(sender.tag)]; }
- (void)perform:(Command)command {
    if (session.busy() && command != Cancel) return;
    try {
        switch (command) {
        case Compress: case Extract: case Verify: {
            auto action = static_cast<Action>(command - Compress);
            if (session.action == action && !session.success) return;
            session.reset(action, true);
            [self clearFields];
            [self sync];
            if (!session.input.empty()) [self.window makeFirstResponder:password];
            break;
        }
        case Help: [self alert:string(aboutTitle) text:string(helpText)]; break;
        case ChooseFile: case ChooseFolder: case ChangeLocation: [self choose:command startAfterSelection:NO]; break;
        case Again: case Remove:
            session.reset(session.action, false);
            [self clearFields];
            [self sync];
            break;
        case Start: if (session.editing()) [self start]; break;
        case Cancel: session.cancel(); [self sync]; break;
        case Reveal:
            [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:
                @[[NSURL fileURLWithPath:string(session.result.output.string())]]];
            break;
        default: break;
        }
    } catch (const std::exception& e) {
        [self alert:@"操作未完成" text:string(e.what())];
    }
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
    if (session.busy() || self.window.attachedSheet) return NSDragOperationNone;
    dragging = YES;
    self.needsDisplay = YES;
    return NSDragOperationCopy;
}
- (void)draggingExited:(id<NSDraggingInfo>)sender { dragging = NO; self.needsDisplay = YES; }
- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    [self draggingExited:sender];
    NSArray* urls = [sender.draggingPasteboard readObjectsForClasses:@[NSURL.class]
         options:@{NSPasteboardURLReadingFileURLsOnlyKey:@YES}];
    if (urls.count != 1) {
        [self alert:@"一次只能选择一项" text:@"要压缩多个文件，请先把它们放进同一个文件夹。"];
        return NO;
    }
    [self acceptURL:urls.firstObject];
    return YES;
}
- (BOOL)allowClose {
    if (!session.busy()) return YES;
    if (!self.window.attachedSheet) [self alert:@"文件正在处理中" text:@"请等待处理完成，或先取消处理再退出。"];
    return NO;
}
@end

@interface VeilApp : NSObject <NSApplicationDelegate, NSWindowDelegate> {
    NSWindow* window;
    VeilView* view;
}
@end

@implementation VeilApp
- (void)menuAction:(NSMenuItem*)item { [view perform:static_cast<Command>(item.tag)]; }
- (BOOL)windowShouldClose:(NSWindow*)sender { return [view allowClose]; }
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)sender {
    return [view allowClose] ? NSTerminateNow : NSTerminateCancel;
}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)sender { return YES; }

- (void)applicationDidFinishLaunching:(NSNotification*)notification {
    NSMenu* bar = [[NSMenu alloc] init];
    auto menu = [bar](NSString* title) {
        NSMenu* sub = [[NSMenu alloc] initWithTitle:title];
        [bar addItemWithTitle:title action:nil keyEquivalent:@""].submenu = sub;
        return sub;
    };
    NSMenu* app = menu(@"Veilstone");
    [app addItemWithTitle:@"关于 Veilstone" action:@selector(menuAction:) keyEquivalent:@""].tag = Help;
    [app addItem:NSMenuItem.separatorItem];
    [app addItemWithTitle:@"隐藏 Veilstone" action:@selector(hide:) keyEquivalent:@"h"];
    [app addItemWithTitle:@"退出 Veilstone" action:@selector(terminate:) keyEquivalent:@"q"];
    NSMenu* file = menu(@"文件");
    [file addItemWithTitle:@"选择文件…" action:@selector(menuAction:) keyEquivalent:@"o"].tag = ChooseFile;
    [file addItem:NSMenuItem.separatorItem];
    [file addItemWithTitle:@"压缩文件" action:@selector(menuAction:) keyEquivalent:@"1"].tag = Compress;
    [file addItemWithTitle:@"解压文件" action:@selector(menuAction:) keyEquivalent:@"2"].tag = Extract;
    [file addItemWithTitle:@"校验文件" action:@selector(menuAction:) keyEquivalent:@"3"].tag = Verify;
    [file addItemWithTitle:@"关闭" action:@selector(performClose:) keyEquivalent:@"w"];
    NSMenu* edit = menu(@"编辑");
    [edit addItemWithTitle:@"粘贴" action:@selector(paste:) keyEquivalent:@"v"];
    [edit addItemWithTitle:@"全选" action:@selector(selectAll:) keyEquivalent:@"a"];
    NSApp.mainMenu = bar;

    NSRect area = NSMakeRect(0, 0, width, height);
    window = [[NSWindow alloc] initWithContentRect:area styleMask:NSWindowStyleMaskTitled |
        NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable backing:NSBackingStoreBuffered defer:NO];
    window.delegate = self;
    window.releasedWhenClosed = NO;
    window.title = @"Veilstone";
    window.titleVisibility = NSWindowTitleHidden;
    window.titlebarAppearsTransparent = YES;
    window.backgroundColor = NSColor.whiteColor;
    window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameAqua];
    view = [[VeilView alloc] initWithFrame:area];
    window.contentView = view;
    [window center];
    [window makeKeyAndOrderFront:nil];
    [window makeFirstResponder:nil];
    [NSApp activateIgnoringOtherApps:YES];
}
@end

int main() {
    @autoreleasepool {
        if (!std::setlocale(LC_ALL, "en_US.UTF-8")) std::setlocale(LC_ALL, "");
        installSignals();
        if (sodium_init() < 0) return 1;
        NSApplication* app = NSApplication.sharedApplication;
        VeilApp* delegate = [[VeilApp alloc] init];
        app.delegate = delegate;
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        [app run];
        (void)delegate;
    }
    return 0;
}
