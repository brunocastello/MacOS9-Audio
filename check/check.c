/* Sound Check: tries the "iBook Sound" extension from an application, so that a fault shows up here and not
 * during startup. Put "iBook Sound" on the desktop (NOT in Extensions) and run this. Each step is written
 * to "Check Log" on the desktop before it is taken, so the last line tells where it stopped.
 * Written with the help of Claude (Anthropic). */
#include <Quickdraw.h>
#include <Fonts.h>
#include <Windows.h>
#include <Menus.h>
#include <TextEdit.h>
#include <Dialogs.h>
#include <Events.h>
#include <Files.h>
#include <Folders.h>
#include <Script.h>
#include <Resources.h>
#include <Components.h>
#include <Sound.h>

static short gVRef;
static long gDir;
static FSSpec gLog;
static int gLine = 0;

static void Say(const char *text, long value)
{
    char line[160];
    char digits[14];
    short ref;
    long n = 0, count;
    int d = 0;
    unsigned long u = value < 0 ? (unsigned long)(-value) : (unsigned long)value;

    while (*text && n < 130) line[n++] = *text++;
    line[n++] = ' ';
    if (value < 0) line[n++] = '-';
    do { digits[d++] = (char)('0' + u % 10); u /= 10; } while (u);
    while (d) line[n++] = digits[--d];

    MoveTo(16, 24 + gLine * 16);
    DrawText(line, 0, (short)n);
    gLine++;

    line[n++] = '\r';
    if (FSpOpenDF(&gLog, fsWrPerm, &ref) != noErr) return;
    (void)SetFPos(ref, fsFromLEOF, 0);
    count = n;
    (void)FSWrite(ref, &count, line);
    (void)FSClose(ref);
    (void)FlushVol(NULL, gVRef);
}

static void Wait(long ticks)
{
    EventRecord e;
    unsigned long end = TickCount() + ticks;
    while (TickCount() < end) (void)WaitNextEvent(0, &e, 5, NULL);
}

int main(void)
{
    Rect r;
    WindowPtr w;
    EventRecord e;
    FSSpec file;
    ComponentDescription want;
    Component component = 0;
    ComponentInstance instance = 0;
    short resFile = -1;
    long count;
    OSErr err;

    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(NULL);
    InitCursor();

    SetRect(&r, 20, 50, 620, 290);
    w = NewWindow(NULL, &r, "\pSound Check", true, noGrowDocProc, (WindowPtr)-1L, true, 0);
    SetPort(w);
    TextSize(12);

    if (FindFolder(kOnSystemDisk, kDesktopFolderType, kDontCreateFolder, &gVRef, &gDir) != noErr) return 0;
    (void)FSMakeFSSpec(gVRef, gDir, "\pCheck Log", &gLog);
    (void)FSpDelete(&gLog);
    (void)FSpCreate(&gLog, 'ttxt', 'TEXT', smSystemScript);

    err = FSMakeFSSpec(gVRef, gDir, "\piBook Sound", &file);
    Say("find iBook Sound on the desktop, result", err);
    if (err == noErr) {
        Say("open its resources", 0);
        resFile = FSpOpenResFile(&file, fsRdPerm);
        Say("  result", ResError());
    }
    if (resFile != -1) {
        Say("register the component", 0);
        count = RegisterComponentResourceFile(resFile, registerComponentGlobal);
        Say("  components registered", count);
        want.componentType = 'sdev';
        want.componentSubType = 'iBkS';
        want.componentManufacturer = 'TPsn';
        want.componentFlags = 0;
        want.componentFlagsMask = 0;
        component = FindNextComponent(0, &want);
        Say("  found", component != 0);
    }
    if (component) {
        Say("open it", 0);
        instance = OpenComponent(component);
        Say("  opened", instance != 0);
    }
    if (instance) {
        Say("start the hardware", 0);
        Say("  result", SoundComponentInitOutputDevice(instance, 0));
        Wait(60);
        Say("close it", 0);
        Say("  result", CloseComponent(instance));
        Say("make it the default output, result", SetDefaultComponent(component, defaultComponentAnyFlagsAnyManufacturerAnySubType));
        Say("done. Now try the Sound control panel. Click here and press Q to quit.", 0);
    } else
        Say("stopped early. Press Q to quit.", 0);

    for (;;) {
        if (WaitNextEvent(everyEvent, &e, 10, NULL)) {
            if (e.what == keyDown && ((e.message & charCodeMask) == 'q' || (e.message & charCodeMask) == 'Q')) break;
            if (e.what == updateEvt) { BeginUpdate((WindowPtr)e.message); EndUpdate((WindowPtr)e.message); }
        }
    }
    if (component) Say("unregister, result", UnregisterComponent(component));
    return 0;
}
