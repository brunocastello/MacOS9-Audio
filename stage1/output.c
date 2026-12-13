/* Sound Output, stage 1: while this program runs, the Sound Manager has an output device for the iBook G4
 * mid 2005. It registers an 'sdev' component that hands the mixing to Apple's mixer and plays the result
 * through the TAS3004 itself. Nothing is installed; restart the Mac when done.
 * Every request the Sound Manager makes is written to "Output Log" on the desktop.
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
#include <Memory.h>
#include <Timer.h>
#include <Components.h>
#include <Sound.h>
#include <NameRegistry.h>
#include <DriverServices.h>
#include "../common/hardware.h"

#define kBlockFrames 1024                       /* 23 ms; one memory page */
#define kBlockBytes  (kBlockFrames * 4)
#define kBlocks      4
#define kAllocSize   ((kBlocks + 1) * 4096L)    /* the blocks, then the DMA commands */
#define kRate44100   0xAC440000UL

typedef struct { UInt16 reqCount, command; UInt32 address, dependent; UInt16 resCount, status; } Dbdma;

/* ---- the log: component requests, repeats counted ---- */
typedef struct { short what; OSType info; long result; long times; } Entry;
#define kEntries 300
static Entry gLog[kEntries];
static volatile int gLogCount = 0;
static volatile int gLogChanged = 0;

static void Note(short what, OSType info, long result)
{
    Entry *e;
    if (gLogCount) {
        e = &gLog[gLogCount - 1];
        if (e->what == what && e->info == info && e->result == result) { e->times++; return; }
    }
    if (gLogCount >= kEntries) return;
    e = &gLog[gLogCount];
    e->what = what; e->info = info; e->result = result; e->times = 1;
    gLogCount++;
    gLogChanged = 1;
}

/* ---- state ---- */
static ComponentInstance gMixer = 0;
static int gOpenCount = 0;
static SoundComponentData gFormat;              /* what we ask the mixer for */
static SoundComponentData *gSource = 0;
static const UInt8 *gFrom;
static long gLeft = 0;
static UInt8 *gBuffer = 0;
static volatile Dbdma *gCmd;
static UInt32 gCmdPhys;
static int gNextFill = 0;
static TMTask gTimer;
static int gTimerOn = 0;
static volatile long gBlocksPlayed = 0, gBlocksWithSound = 0, gSourceErrors = 0;
static long gVolume = 0x01000100;               /* left and right, 0x100 = full */
static short gMute = 0;
static int gCodecFailures = -1;

/* ---- filling the DMA ring, at interrupt time ---- */
static void CopyFrames(SInt16 *out, long frames)
{
    long i, l = gMute ? 0 : (gVolume >> 16) & 0xFFFF, r = gMute ? 0 : gVolume & 0xFFFF;
    int stereo = gSource->numChannels == 2, wide = gSource->sampleSize == 16;
    if (l > 0x100) l = 0x100;
    if (r > 0x100) r = 0x100;
    for (i = 0; i < frames; i++) {
        long a, b;
        if (wide) {
            const SInt16 *s = (const SInt16 *)gFrom;
            a = s[0]; b = stereo ? s[1] : a;
            gFrom += stereo ? 4 : 2;
        } else {                                /* 8 bit offset binary */
            a = ((long)gFrom[0] - 128) << 8; b = stereo ? ((long)gFrom[1] - 128) << 8 : a;
            gFrom += stereo ? 2 : 1;
        }
        out[2 * i] = (SInt16)((a * l) >> 8);
        out[2 * i + 1] = (SInt16)((b * r) >> 8);
    }
}

static void FillBlock(int block)
{
    SInt16 *out = (SInt16 *)(gBuffer + block * 4096L);
    long done = 0, i;
    while (done < kBlockFrames && gMixer) {
        long n;
        if (gLeft <= 0) {
            ComponentResult err;
            gSource = 0;
            err = SoundComponentGetSourceData(gMixer, &gSource);
            if (err != noErr) { gSourceErrors++; break; }
            if (!gSource || gSource->sampleCount <= 0 || !gSource->buffer) break;
            gFrom = gSource->buffer;
            gLeft = gSource->sampleCount;
        }
        n = kBlockFrames - done < gLeft ? kBlockFrames - done : gLeft;
        CopyFrames(out + 2 * done, n);
        done += n;
        gLeft -= n;
    }
    if (done) gBlocksWithSound++;
    for (i = 2 * done; i < 2 * kBlockFrames; i++) out[i] = 0;
    (void)FlushProcessorCache(kCurrentAddressSpaceID, out, kBlockBytes);
}

static pascal void Tick(TMTaskPtr task)
{
    UInt32 at = Read32LE(kDmaOut + kDmaCmdLo) - gCmdPhys;
    int playing = (int)(at / sizeof(Dbdma));
    if (playing >= kBlocks) playing = 0;
    while (gNextFill != playing) {              /* every block the hardware has finished with */
        FillBlock(gNextFill);
        gNextFill = (gNextFill + 1) % kBlocks;
        gBlocksPlayed++;
    }
    PrimeTime((QElemPtr)task, 5);
}

static int StartAudio(void)
{
    static IOPreparationTable prep;
    static PhysicalAddress phys[kBlocks + 1];
    long n;
    int i;

    gBuffer = (UInt8 *)MemAllocatePhysicallyContiguous(kAllocSize, true);
    if (!gBuffer) return 0;
    prep.options = kIOLogicalRanges | kIOIsOutput;
    prep.addressSpace = kCurrentAddressSpaceID;
    prep.mappingEntryCount = kBlocks + 1;
    prep.physicalMapping = phys;
    prep.rangeInfo.range.base = gBuffer;
    prep.rangeInfo.range.length = kAllocSize;
    if (PrepareMemoryForIO(&prep) != noErr || prep.lengthPrepared < kAllocSize) return 0;

    gCmd = (volatile Dbdma *)(gBuffer + kBlocks * 4096L);
    gCmdPhys = (UInt32)phys[0] + kBlocks * 4096UL;
    for (i = 0; i < kBlocks; i++) {
        gCmd[i].reqCount = Swap16(kBlockBytes);
        gCmd[i].command = Swap16(0x0000);               /* OUTPUT_MORE */
        gCmd[i].address = Swap32((UInt32)phys[0] + i * 4096UL);
    }
    gCmd[kBlocks].command = Swap16(0x600C);             /* NOP, branch always: loop */
    gCmd[kBlocks].dependent = Swap32(gCmdPhys);
    (void)FlushProcessorCache(kCurrentAddressSpaceID, gBuffer, kAllocSize);

    Write32LE(kDmaOut + kDmaControl, ((kRun | kPause) << 16) | kPause);
    for (n = 0; n < 400000 && (Read32LE(kDmaOut + kDmaStatus) & kActive); n++) {}
    Write32LE(kDmaOut + kDmaControl, (kRun | kPause | kFlush | kWake) << 16);
    Write32LE(kDmaOut + kDmaCmdHi, 0);
    Write32LE(kDmaOut + kDmaCmdLo, gCmdPhys);
    Write32LE(kDmaOut + kDmaControl, ((kRun | kWake) << 16) | (kRun | kWake));

    gTimer.tmAddr = NewTimerUPP(Tick);
    InsXTime((QElemPtr)&gTimer);
    PrimeTime((QElemPtr)&gTimer, 5);
    gTimerOn = 1;
    return 1;
}

static void StopAudio(void)
{
    long n;
    if (gTimerOn) { RmvTime((QElemPtr)&gTimer); gTimerOn = 0; }
    if (gCmd) {
        Write32LE(kDmaOut + kDmaControl, (kRun | kPause | kFlush | kWake) << 16);
        for (n = 0; n < 400000 && (Read32LE(kDmaOut + kDmaStatus) & kActive); n++) {}
    }
    /* the buffer is left allocated: freeing memory the hardware used buys nothing before a restart */
}

/* ---- the component ---- */
static ComponentResult List(void *infoPtr, const void *values, short count, long each)
{
    SoundInfoList *list = (SoundInfoList *)infoPtr;
    Handle h = NewHandle(count * each);
    if (!h) return memFullErr;
    BlockMoveData(values, *h, count * each);
    list->count = count;
    list->infoHandle = h;
    return noErr;
}

static ComponentResult GetInfo(SoundSource source, OSType selector, void *p)
{
    static const short kSizes[1] = { 16 }, kChannels[1] = { 2 };
    static const UnsignedFixed kRates[1] = { kRate44100 };
    switch (selector) {
    case siSampleSize:              *(short *)p = 16; return noErr;
    case siSampleSizeAvailable:     return List(p, kSizes, 1, sizeof(short));
    case siNumberChannels:          *(short *)p = 2; return noErr;
    case siChannelAvailable:        return List(p, kChannels, 1, sizeof(short));
    case siSampleRate:              *(UnsignedFixed *)p = kRate44100; return noErr;
    case siSampleRateAvailable:     return List(p, kRates, 1, sizeof(UnsignedFixed));
    case siSpeakerVolume:
    case siHardwareVolume:          *(long *)p = gVolume; return noErr;
    case siSpeakerMute:
    case siHardwareMute:            *(short *)p = gMute; return noErr;
    case siHardwareVolumeSteps:     *(short *)p = 7; return noErr;
    case siHardwareBusy:            *(short *)p = 0; return noErr;
    case siHardwareFormat:          *(SoundComponentData *)p = gFormat; return noErr;
    default:
        return gMixer ? SoundComponentGetInfo(gMixer, source, selector, p) : siUnknownInfoType;
    }
}

static ComponentResult SetInfo(SoundSource source, OSType selector, void *p)
{
    switch (selector) {
    case siSampleSize:      return (long)p == 16 ? noErr : siInvalidSampleSize;
    case siNumberChannels:  return (long)p == 2 ? noErr : notEnoughHardwareErr;
    case siSampleRate:      return (UInt32)p == kRate44100 ? noErr : siInvalidSampleRate;
    case siSpeakerVolume:
    case siHardwareVolume:  gVolume = (long)p; return noErr;
    case siSpeakerMute:
    case siHardwareMute:    gMute = (short)(long)p; return noErr;
    default:
        return gMixer ? SoundComponentSetInfo(gMixer, source, selector, p) : siUnknownInfoType;
    }
}

static pascal ComponentResult Dispatch(ComponentParameters *cp, Handle storage)
{
    ComponentResult result = noErr;
    OSType info = 0;
    short what = cp->what;
    (void)storage;

    switch (what) {
    case kComponentOpenSelect:
        gOpenCount++;
        break;
    case kComponentCloseSelect:
        if (gOpenCount > 0) gOpenCount--;
        if (gOpenCount == 0 && gMixer) {
            ComponentInstance mixer = gMixer;
            gMixer = 0;                         /* the timer stops asking first */
            gLeft = 0;
            result = CloseMixerSoundComponent(mixer);
        }
        break;
    case kComponentCanDoSelect: {
        short s = *(short *)&cp->params[0];
        result = (s >= kComponentRegisterSelect && s <= kComponentOpenSelect) ||
                 (s >= kSoundComponentInitOutputDeviceSelect && s <= kSoundComponentGetSourceSelect) ||
                 (s >= 0x0101 && s <= 0x0108);
        info = (UInt16)s;
        break;
    }
    case kComponentVersionSelect:
        result = 0x00010000;
        break;
    case kComponentRegisterSelect:
        break;
    case kSoundComponentInitOutputDeviceSelect:
        if (!gMixer) result = OpenMixerSoundComponent(&gFormat, 0, &gMixer);
        break;
    case kSoundComponentGetSourceSelect:
        *(ComponentInstance *)cp->params[0] = gMixer;
        break;
    case 0x0103:                                /* GetInfo(source, selector, pointer), last one first */
        info = (OSType)cp->params[1];
        result = GetInfo((SoundSource)cp->params[2], info, (void *)cp->params[0]);
        break;
    case 0x0104:                                /* SetInfo */
        info = (OSType)cp->params[1];
        result = SetInfo((SoundSource)cp->params[2], info, (void *)cp->params[0]);
        break;
    default:
        if (what >= 0x0100) result = gMixer ? DelegateComponentCall(cp, gMixer) : badComponentSelector;
        else result = badComponentSelector;
        break;
    }
    Note(what, info, result);
    return result;
}

/* ---- the program ---- */
static char gText[200];
static int gTextLen = 0;
static void Put(const char *s) { while (*s && gTextLen < 190) gText[gTextLen++] = *s++; }
static void PutNum(long v)
{
    char t[14];
    int n = 0;
    unsigned long u = v < 0 ? (unsigned long)(-v) : (unsigned long)v;
    if (v < 0) Put("-");
    do { t[n++] = (char)('0' + u % 10); u /= 10; } while (u);
    while (n && gTextLen < 190) gText[gTextLen++] = t[--n];
}

static ComponentResult gRegisterError = -1;
static long gDefaultError = -1, gBeeps = 0, gPlayError = 0;

static void Describe(int line)
{
    gTextLen = 0;
    if (line == 0) { Put("codec write failures "); PutNum(gCodecFailures); Put("   component registered "); PutNum(gRegisterError == noErr); Put("   made default, result "); PutNum(gDefaultError); }
    else if (line == 1) { Put("open "); PutNum(gOpenCount); Put("   mixer "); PutNum(gMixer != 0); Put("   volume "); PutNum(gVolume >> 16); Put(gMute ? "  MUTED" : ""); }
    else if (line == 2) { Put("blocks played "); PutNum(gBlocksPlayed); Put("   with sound "); PutNum(gBlocksWithSound); Put("   source errors "); PutNum(gSourceErrors); }
    else { Put("beeps "); PutNum(gBeeps); Put("   own sound, last result "); PutNum(gPlayError); }
}

static void SaveLog(void)
{
    short vRef, ref;
    long dir, n;
    FSSpec spec;
    int i, count = gLogCount;
    if (FindFolder(kOnSystemDisk, kDesktopFolderType, kDontCreateFolder, &vRef, &dir) != noErr) return;
    (void)FSMakeFSSpec(vRef, dir, "\pOutput Log", &spec);
    (void)FSpDelete(&spec);
    if (FSpCreate(&spec, 'ttxt', 'TEXT', smSystemScript) != noErr || FSpOpenDF(&spec, fsWrPerm, &ref) != noErr) return;
    for (i = 0; i < 4; i++) { Describe(i); gText[gTextLen++] = '\r'; n = gTextLen; (void)FSWrite(ref, &n, gText); }
    for (i = 0; i < count; i++) {
        const Entry *e = &gLog[i];
        gTextLen = 0;
        Put("what "); PutNum(e->what);
        if (e->info) {
            char four[5];
            Put("  info ");
            if (e->info > 0xFFFFUL) {
                four[0] = (char)(e->info >> 24); four[1] = (char)(e->info >> 16);
                four[2] = (char)(e->info >> 8); four[3] = (char)e->info; four[4] = 0;
                Put(four);
            } else PutNum((short)e->info);
        }
        Put("  result "); PutNum(e->result);
        if (e->times > 1) { Put("  x"); PutNum(e->times); }
        gText[gTextLen++] = '\r'; n = gTextLen; (void)FSWrite(ref, &n, gText);
    }
    (void)FSClose(ref);
    (void)FlushVol(NULL, vRef);
}

/* Half a second of a 440 Hz square-ish tone, played the way any program plays sound. */
static void PlayOwnSound(void)
{
    static struct { SoundHeader header; UInt8 more[11025]; } sound;
    static SndChannelPtr channel = 0;
    SndCommand cmd;
    long i;
    UInt8 *samples = sound.header.sampleArea;
    if (!channel) {
        gPlayError = SndNewChannel(&channel, sampledSynth, 0, NULL);
        if (gPlayError != noErr) { channel = 0; return; }
    }
    for (i = 0; i < 11025; i++) samples[i] = (UInt8)((i % 50) < 25 ? 158 : 98);
    sound.header.samplePtr = NULL;
    sound.header.length = 11025;
    sound.header.sampleRate = 0x56220000UL;             /* 22050 Hz */
    sound.header.loopStart = sound.header.loopEnd = 0;
    sound.header.encode = stdSH;
    sound.header.baseFrequency = kMiddleC;
    cmd.cmd = bufferCmd;
    cmd.param1 = 0;
    cmd.param2 = (long)&sound;
    gPlayError = SndDoCommand(channel, &cmd, false);
}

/* headphones in: their line on, speakers off; otherwise the other way round (both lines: high = on) */
static void Route(void)
{
    static int last = -1;
    int plugged = !(Read8(kHpDetect) & 2);
    if (plugged == last) return;
    last = plugged;
    Write8(kHpMute, plugged ? 0x05 : 0x04);
    Write8(kAmpMute, plugged ? 0x04 : 0x05);
}

static void Draw(WindowPtr w)
{
    static const char *kHelp[] = {
        "While this program is open the iBook should have a sound output.",
        "B = system beep      P = play a tone like any program      S = save the log      Q = quit",
        "Then open the Sound control panel. Restart the Mac after quitting." };
    int i, n;
    SetPort(w);
    EraseRect(&w->portRect);
    TextSize(12);
    for (i = 0; i < 3; i++) { for (n = 0; kHelp[i][n]; n++) {} MoveTo(16, 24 + i * 16); DrawText(kHelp[i], 0, n); }
    for (i = 0; i < 4; i++) { Describe(i); MoveTo(16, 90 + i * 16); DrawText(gText, 0, gTextLen); }
}

int main(void)
{
    Rect r;
    WindowPtr w;
    EventRecord e;
    Boolean done = false;
    unsigned long last = 0, saved = 0;
    ComponentDescription desc;
    Component component = 0;
    Handle name;
    UInt8 oldHp, oldAmp;

    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(NULL);
    InitCursor();

    SetRect(&r, 20, 50, 620, 220);
    w = NewWindow(NULL, &r, "\pSound Output", true, noGrowDocProc, (WindowPtr)-1L, true, 0);
    SetPort(w);
    if (!FindMacIO()) {
        MoveTo(16, 30);
        DrawString("\pThis is not the iBook G4 this was made for. Click to quit.");
        while (!Button()) {}
        return 0;
    }
    oldHp = Read8(kHpMute);
    oldAmp = Read8(kAmpMute);
    gCodecFailures = SetUpCodec();
    gFormat.flags = 0;
    gFormat.format = 'twos';
    gFormat.numChannels = 2;
    gFormat.sampleSize = 16;
    gFormat.sampleRate = kRate44100;
    gFormat.sampleCount = kBlockFrames;
    gFormat.buffer = NULL;
    gFormat.reserved = 0;

    if (StartAudio()) {
        Route();
        desc.componentType = 'sdev';
        desc.componentSubType = 'iBkS';
        desc.componentManufacturer = 'TPsn';
        desc.componentFlags = 0;
        desc.componentFlagsMask = 0;
        name = NewHandle(16);
        if (name) BlockMoveData("\piBook Speakers", *name, 15);
        component = RegisterComponent(&desc, NewComponentRoutineUPP(Dispatch), registerComponentGlobal, name, NULL, NULL);
        gRegisterError = component ? noErr : -1;
        if (component) gDefaultError = SetDefaultComponent(component, defaultComponentAnyFlagsAnyManufacturerAnySubType);
    }
    SaveLog();
    Draw(w);

    while (!done) {
        if (WaitNextEvent(everyEvent, &e, 10, NULL)) {
            if (e.what == updateEvt) {
                BeginUpdate((WindowPtr)e.message);
                Draw((WindowPtr)e.message);
                EndUpdate((WindowPtr)e.message);
            } else if (e.what == keyDown) {
                char c = e.message & charCodeMask;
                if (c == 'q' || c == 'Q') done = true;
                else if (c == 'b' || c == 'B') { gBeeps++; SaveLog(); SysBeep(30); }
                else if (c == 'p' || c == 'P') { SaveLog(); PlayOwnSound(); }
                else if (c == 's' || c == 'S') SaveLog();
                Draw(w);
            } else if (e.what == mouseDown) {
                WindowPtr hit;
                short part = FindWindow(e.where, &hit);
                if (part == inGoAway && TrackGoAway(hit, e.where)) done = true;
                else if (part == inDrag) DragWindow(hit, e.where, &qd.screenBits.bounds);
            }
        }
        Route();
        if (TickCount() - last >= 30) {
            last = TickCount();
            Draw(w);
            if (gLogChanged && TickCount() - saved >= 120) {    /* so that a crash still leaves a log */
                gLogChanged = 0;
                saved = TickCount();
                SaveLog();
            }
        }
    }
    SaveLog();
    StopAudio();
    if (component) (void)UnregisterComponent(component);
    Write8(kHpMute, oldHp);
    Write8(kAmpMute, oldAmp);
    return 0;
}
