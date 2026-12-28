/* Sound Check: works the "Sound Support" driver hard from an application, so that faults show up here.
 *
 * With the extension installed it tests that one. Without it, it loads an "Sound Support" file from the
 * desktop. Each step is written to "Check Log" on the desktop before it is taken, so after a crash the
 * last line tells where it stopped.
 *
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
#include <Gestalt.h>
#include "../common/diag.h"

#define kLines 16

static short gVRef;
static long gDir;
static FSSpec gLog;
static WindowPtr gWindow;
static char gLines[kLines][130];
static short gLength[kLines];
static int gCount = 0;
static ComponentInstance gAsk = 0;          /* an instance kept for the questions */

static void Draw(void)
{
    int i;
    Diag d;
    SetPort(gWindow);
    EraseRect(&gWindow->portRect);
    for (i = 0; i < gCount; i++) { MoveTo(12, 20 + i * 15); DrawText(gLines[i], 0, gLength[i]); }
    if (gAsk && SoundComponentGetInfo(gAsk, 0, kDiagSelector, &d) == noErr) {
        MoveTo(12, 20 + kLines * 15 + 8);
        DrawString(d.plugged == 1 ? "\pNow playing to: HEADPHONES" : "\pNow playing to: SPEAKERS");
    }
}

static int Put(char *line, int n, const char *text) { while (*text && n < 120) line[n++] = *text++; return n; }
static int PutNum(char *line, int n, long value)
{
    char digits[14];
    int d = 0;
    unsigned long u = value < 0 ? (unsigned long)(-value) : (unsigned long)value;
    line[n++] = ' ';
    if (value < 0) line[n++] = '-';
    do { digits[d++] = (char)('0' + u % 10); u /= 10; } while (u);
    while (d) line[n++] = digits[--d];
    return n;
}

static void Emit(char *line, int n)
{
    short ref;
    long count;
    int i;
    if (gCount == kLines) {
        for (i = 1; i < kLines; i++) { BlockMoveData(gLines[i], gLines[i - 1], 130); gLength[i - 1] = gLength[i]; }
        gCount--;
    }
    BlockMoveData(line, gLines[gCount], n);
    gLength[gCount++] = (short)n;
    Draw();
    line[n++] = '\r';
    if (FSpOpenDF(&gLog, fsWrPerm, &ref) != noErr) return;
    (void)SetFPos(ref, fsFromLEOF, 0);
    count = n;
    (void)FSWrite(ref, &count, line);
    (void)FSClose(ref);
    (void)FlushVol(NULL, gVRef);
}

static void Say(const char *text) { char l[130]; Emit(l, Put(l, 0, text)); }
static void SayN(const char *text, long v) { char l[130]; Emit(l, PutNum(l, Put(l, 0, text), v)); }

static void SayDiag(const char *when)
{
    Diag d;
    char l[130];
    int n;
    ComponentResult err = gAsk ? SoundComponentGetInfo(gAsk, 0, kDiagSelector, &d) : -1;
    if (err != noErr) { SayN("  no answer from the driver, result", err); return; }
    n = Put(l, 0, when);
    n = PutNum(l, Put(l, n, "  blocks"), d.blocks);
    n = PutNum(l, Put(l, n, "  with sound"), d.withSound);
    n = PutNum(l, Put(l, n, "  jack changes"), d.switches);
    n = PutNum(l, Put(l, n, "  opens"), d.opens);
    n = PutNum(l, Put(l, n, "  data in system heap"), d.data >= d.sysStart && d.data < d.sysEnd);
    Emit(l, n);
}

/* what set the volume lately; asked before this program touches the driver */
static void SayKept(void)
{
    static const char *kWhat[] = { "?", "from the file", "FILE NOT READ, result", "from memory", "volume set", "mute set", "saved, result", "going to sleep, users", "awake, codec writes that failed",
                                   "codec set up again, writes that failed" };
    long at = 0, i, from;
    Kept *k;
    char l[130];
    int n, j;
    if (Gestalt(kKeptSelector, &at) != noErr || !at) { Say("no volume kept in memory"); return; }
    k = (Kept *)at;
    if (k->size != sizeof(Kept)) { Say("volume kept by another version"); return; }
    SayN("ticks now", (long)TickCount());
    from = k->events > kKeptEvents ? k->events - kKeptEvents : 0;
    for (i = from; i < k->events; i++) {
        long what = k->event[i % kKeptEvents].what, v = k->event[i % kKeptEvents].value;
        n = PutNum(l, Put(l, 0, "  at"), (long)k->event[i % kKeptEvents].ticks);
        n = Put(l, Put(l, n, "  "), kWhat[what > 0 && what < 10 ? what : 0]);
        if (what == kEvLoad || what == kEvKept || what == kEvVolume) {
            n = Put(l, n, " 0x");
            for (j = 28; j >= 0; j -= 4) l[n++] = "0123456789ABCDEF"[(v >> j) & 15];
        } else n = PutNum(l, n, v);
        Emit(l, n);
    }
}

static void Wait(long ticks)
{
    EventRecord e;
    unsigned long end = TickCount() + ticks;
    while (TickCount() < end) {
        (void)WaitNextEvent(0, &e, 2, NULL);
    }
}

/* ---- sounds, played the way any program plays them ---- */
static SoundHeader *MakeSound(long frames, int period)
{
    SoundHeader *h = (SoundHeader *)NewPtrClear(sizeof(SoundHeader) + frames);
    long i;
    if (!h) return NULL;
    for (i = 0; i < frames; i++) h->sampleArea[i] = (UInt8)((i % period) < period / 2 ? 152 : 104);
    h->length = frames;
    h->sampleRate = 0x56220000UL;               /* 22050 Hz */
    h->loopStart = 0;
    h->loopEnd = frames;
    h->encode = stdSH;
    h->baseFrequency = kMiddleC;
    return h;
}

static OSErr Command(SndChannelPtr channel, unsigned short what, short p1, long p2)
{
    SndCommand c;
    c.cmd = what;
    c.param1 = p1;
    c.param2 = p2;
    return SndDoCommand(channel, &c, false);
}

static SndChannelPtr gTone = 0;
static SoundHeader *gToneSound = 0;

static void ToneOnOff(void)
{
    OSErr err;
    if (gTone) {
        (void)SndDisposeChannel(gTone, true);
        gTone = 0;
        SayDiag("tone off:");
        return;
    }
    if (!gToneSound) gToneSound = MakeSound(11000, 50);
    if (!gToneSound) return;
    err = SndNewChannel(&gTone, sampledSynth, 0, NULL);
    if (err != noErr) { gTone = 0; SayN("no sound channel (choose iBook Speakers in the Sound panel), result", err); return; }
    (void)Command(gTone, soundCmd, 0, (long)gToneSound);
    err = Command(gTone, freqCmd, 0, kMiddleC);             /* a looped sound plays until told to stop */
    SayN("tone on, result", err);
}

static void Channels(void)
{
    static SoundHeader *blip = 0;
    SndChannelPtr many[8];
    long i, made = 0, failed = 0;
    OSErr err;
    if (!blip) blip = MakeSound(1500, 30);
    if (!blip) return;
    Say("open, play on and close 200 channels");
    for (i = 0; i < 200; i++) {
        SndChannelPtr c = 0;
        err = SndNewChannel(&c, sampledSynth, 0, NULL);
        if (err != noErr) { failed++; continue; }
        (void)Command(c, bufferCmd, 0, (long)blip);
        Wait(i % 5);                                        /* close early, late, and in the middle */
        (void)SndDisposeChannel(c, true);
        if (i % 50 == 49) SayN("  channels done", i + 1);
    }
    SayN("  failures", failed);
    Say("8 channels at once");
    for (i = 0; i < 8; i++) {
        many[i] = 0;
        if (SndNewChannel(&many[i], sampledSynth, 0, NULL) == noErr) { made++; (void)Command(many[i], bufferCmd, 0, (long)blip); }
    }
    Wait(60);
    for (i = 0; i < 8; i++) if (many[i]) (void)SndDisposeChannel(many[i], true);
    SayN("  channels made", made);
    SayDiag("after channels:");
}

static void Volumes(void)
{
    long old, i;
    if (GetDefaultOutputVolume(&old) != noErr) { Say("could not read the volume"); return; }
    SayN("volume before", old);
    if (!gTone) ToneOnOff();
    Say("LEFT side only");
    (void)SetDefaultOutputVolume(0x00000100);
    Wait(150);
    Say("RIGHT side only");
    (void)SetDefaultOutputVolume(0x01000000);
    Wait(150);
    Say("200 quick volume changes");
    for (i = 0; i < 200; i++) {
        long v = (i % 9) * 0x20;
        (void)SetDefaultOutputVolume((v << 16) | v);
        Wait(1);
    }
    (void)SetDefaultOutputVolume(old);
    SayN("volume restored, result", 0);
    if (gTone) ToneOnOff();
}

static void Cycles(Component component)
{
    long i, failed = 0;
    ComponentInstance a, b;
    Say("start and stop the hardware 30 times");
    for (i = 0; i < 30; i++) {
        a = OpenComponent(component);
        if (!a) { failed++; continue; }
        if (SoundComponentInitOutputDevice(a, 0) != noErr) failed++;
        Wait(3 + i % 7);
        (void)CloseComponent(a);
        if (i % 10 == 9) SayN("  cycles done", i + 1);
    }
    SayN("  failures", failed);
    Say("two users at once");
    a = OpenComponent(component);
    b = OpenComponent(component);
    if (a && b) {
        SayN("  first starts, result", SoundComponentInitOutputDevice(a, 0));
        SayN("  second starts, result", SoundComponentInitOutputDevice(b, 0));
        SayN("  first leaves, result", CloseComponent(a));
        gAsk = b;
        Wait(30);
        SayDiag("  second still running:");
        gAsk = 0;
        SayN("  second leaves, result", CloseComponent(b));
    } else
        Say("  could not open twice");
}

int main(void)
{
    Rect r;
    EventRecord e;
    FSSpec file;
    ComponentDescription want;
    Component component;
    short resFile = -1;
    int installed;
    unsigned long last = 0;
    OSErr err;

    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(NULL);
    InitCursor();

    SetRect(&r, 20, 46, 620, 340);
    gWindow = NewWindow(NULL, &r, "\pSound Check", true, noGrowDocProc, (WindowPtr)-1L, true, 0);
    SetPort(gWindow);
    TextSize(10);

    if (FindFolder(kOnSystemDisk, kDesktopFolderType, kDontCreateFolder, &gVRef, &gDir) != noErr) return 0;
    (void)FSMakeFSSpec(gVRef, gDir, "\pCheck Log", &gLog);
    (void)FSpCreate(&gLog, 'ttxt', 'TEXT', smSystemScript);     /* kept if there: a crash's trace stays */

    want.componentType = 'sdev';
    want.componentSubType = 'iBkS';
    want.componentManufacturer = 'TPsn';
    want.componentFlags = 0;
    want.componentFlagsMask = 0;
    component = FindNextComponent(0, &want);
    installed = component != 0;
    Say("---- a new run ----");
    SayKept();
    SayN("extension already installed", installed);
    if (!installed) {
        err = FSMakeFSSpec(gVRef, gDir, "\pSound Support", &file);
        SayN("find Sound Support on the desktop, result", err);
        if (err == noErr) resFile = FSpOpenResFile(&file, fsRdPerm);
        if (resFile != -1) {
            Say("register the component");
            SayN("  components registered", RegisterComponentResourceFile(resFile, registerComponentGlobal));
            component = FindNextComponent(0, &want);
        }
    }
    if (component) {
        Cycles(component);
        if (!installed)
            SayN("make it the default output, result",
                 SetDefaultComponent(component, defaultComponentAnyFlagsAnyManufacturerAnySubType));
        gAsk = OpenComponent(component);
        SayDiag("now:");
        Say("Keys:  T tone on/off    C channels    V volume and sides    L log the state    Q quit");
    } else
        Say("no driver found. Press Q to quit.");

    for (;;) {
        if (WaitNextEvent(everyEvent, &e, 10, NULL)) {
            if (e.what == keyDown) {
                char c = e.message & charCodeMask;
                if (c == 'q' || c == 'Q') break;
                if (component && (c == 't' || c == 'T')) ToneOnOff();
                if (component && (c == 'c' || c == 'C')) Channels();
                if (component && (c == 'v' || c == 'V')) Volumes();
                if (component && (c == 'l' || c == 'L')) SayDiag("state:");
            } else if (e.what == updateEvt) {
                BeginUpdate((WindowPtr)e.message);
                Draw();
                EndUpdate((WindowPtr)e.message);
            }
        }
        if (TickCount() - last >= 30) {             /* the jack line, when it changes */
            static long was = -2;
            Diag d;
            last = TickCount();
            if (gAsk && SoundComponentGetInfo(gAsk, 0, kDiagSelector, &d) == noErr && d.plugged != was) {
                was = d.plugged;
                SayN("playing to headphones", was);
            }
        }
    }
    if (gTone) ToneOnOff();
    if (gAsk) { SayDiag("at quit:"); (void)CloseComponent(gAsk); gAsk = 0; }
    if (component && !installed) SayN("unregister, result", UnregisterComponent(component));
    Say("quit cleanly");
    return 0;
}
