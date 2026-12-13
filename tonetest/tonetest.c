/* Sound Test: plays a steady tone straight through the audio hardware of the 12" iBook G4 mid 2005
 * (PowerBook6,7) under Mac OS 9 and lets you try the four settings of the two mute lines.
 *
 * Hardware facts and sequences: docs/TECHNICAL.md (measured on this machine); register meanings from
 * Linux sound/ppc/tumbler.c. Only for this model. The codec's reset line is read, never written.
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
#include <NameRegistry.h>
#include <DriverServices.h>

/* offsets from the start of mac-io */
#define kFcr1       0x003C
#define kGpio       0x0050
#define kHpDetect   (kGpio + 0x17)
#define kHpMute     (kGpio + 0x1F)
#define kAmpMute    (kGpio + 0x20)
#define kHwReset    (kGpio + 0x25)
#define kDmaOut     0x8000
#define kI2S        0x10000
#define kI2C        0x18000

#define kCodec      0x6A                /* 8 bit write address */

/* DBDMA channel registers */
#define kDmaControl 0x00
#define kDmaStatus  0x04
#define kDmaCmdHi   0x08
#define kDmaCmdLo   0x0C
#define kRun        0x8000UL
#define kPause      0x4000UL
#define kFlush      0x2000UL
#define kWake       0x1000UL
#define kActive     0x0400UL

#define kRate       44100
#define kFrames     4400                /* whole periods of both tones, so the loop has no click */
#define kBytes      (kFrames * 4)
#define kCmdOffset  20480
#define kAllocSize  24576
#define kPages      8

typedef struct { UInt16 reqCount, command; UInt32 address, dependent; UInt16 resCount, status; } Dbdma;

static volatile UInt8 *gBase = 0;
static UInt8 *gBuffer = 0;
static volatile Dbdma *gCmd = 0;
static IOPreparationTable gPrep;
static PhysicalAddress gPhys[kPages];
static int gPrepared = 0, gPlaying = 0;
static UInt8 gHpWas, gAmpWas;
static int gSetting = 0;                /* 0 = as found, 1..4 = the four combinations */
static int gSilent = 0, gHigh = 0;
static int gEars = 0;                   /* 0 both, 1 left, 2 right, 3 opposite phase */
static int gHpPin = 0;                  /* what H last set: 0 nothing, else 1..3 */
static char gCodecResult[200] = "";
static char gMessage[120] = "";

/* ---- register access: memory mapped, little endian, in order ---- */
static void Sync(void) { __asm__ volatile("eieio"); }
static UInt8 Read8(UInt32 at) { UInt8 v = gBase[at]; Sync(); return v; }
static void Write8(UInt32 at, UInt8 v) { gBase[at] = v; Sync(); }
static UInt32 Read32LE(UInt32 at)
{
    UInt32 v;
    __asm__ volatile("lwbrx %0,0,%1" : "=r"(v) : "r"(gBase + at));
    Sync();
    return v;
}
static void Write32LE(UInt32 at, UInt32 v)
{
    __asm__ volatile("stwbrx %0,0,%1" : : "r"(v), "r"(gBase + at) : "memory");
    Sync();
}
static UInt32 Swap32(UInt32 v) { return (v >> 24) | ((v >> 8) & 0xFF00) | ((v << 8) & 0xFF0000) | (v << 24); }
static UInt16 Swap16(UInt16 v) { return (UInt16)((v >> 8) | (v << 8)); }

/* ---- text ---- */
static char gLine[240];
static int gLen = 0;
static void Put(const char *s) { while (*s && gLen < 230) gLine[gLen++] = *s++; }
static void PutHex(UInt32 v, int digits)
{
    static const char h[] = "0123456789ABCDEF";
    while (digits-- && gLen < 230) gLine[gLen++] = h[(v >> (digits * 4)) & 15];
}

/* ---- the codec, over the Keywest I2C controller (registers 0x10 apart) ---- */
enum { kMode = 0x00, kCtl = 0x10, kStat = 0x20, kIsr = 0x30, kIer = 0x40, kAddr = 0x50, kSub = 0x60, kData = 0x70 };

static int WaitIsr(UInt8 bit)
{
    long n;
    for (n = 0; n < 400000; n++)
        if (Read8(kI2C + kIsr) & bit) return 1;
    return 0;
}

static void Stop(void)
{
    Write8(kI2C + kCtl, 0x04);
    (void)WaitIsr(0x04);
    Write8(kI2C + kIsr, 0x0F);
}

static int CodecWrite(UInt8 reg, const UInt8 *data, int count)
{
    long n;
    int i;
    Write8(kI2C + kIsr, 0x0F);
    for (n = 0; n < 400000 && (Read8(kI2C + kStat) & 0x01); n++) {}
    if (n == 400000) return 0;
    Write8(kI2C + kMode, 0x08);             /* address, register, data: all by the controller */
    Write8(kI2C + kIer, 0);
    Write8(kI2C + kIsr, 0x0F);
    Write8(kI2C + kAddr, kCodec);
    Write8(kI2C + kSub, reg);
    Write8(kI2C + kCtl, 0x02);
    if (!WaitIsr(0x02) || !(Read8(kI2C + kStat) & 0x02)) { Stop(); return 0; }
    Write8(kI2C + kIsr, 0x02);
    for (i = 0; i < count; i++) {
        Write8(kI2C + kData, data[i]);
        if (!WaitIsr(0x01)) { Stop(); return 0; }
        Write8(kI2C + kIsr, 0x01);
    }
    Stop();
    return 1;
}

/* Normal operation, unity volume, only the computer's sound in the mix. */
static void SetUpCodec(void)
{
    static const UInt8 mcs[1] = { 0x60 }, mcs2[1] = { 0x02 }, acs[1] = { 0x00 }, tone[1] = { 0x72 };
    static const UInt8 drc[6] = { 0x51, 0x02, 0x00, 0xB0, 0x60, 0xA0 };
    static const UInt8 volume[6] = { 0x01, 0x00, 0x00, 0x01, 0x00, 0x00 };
    static const UInt8 mix[9] = { 0x10, 0, 0, 0, 0, 0, 0, 0, 0 };
    static const struct { UInt8 reg; const UInt8 *data; int count; } kWrites[] = {
        { 0x01, mcs, 1 }, { 0x43, mcs2, 1 }, { 0x40, acs, 1 }, { 0x02, drc, 6 }, { 0x04, volume, 6 },
        { 0x05, tone, 1 }, { 0x06, tone, 1 }, { 0x07, mix, 9 }, { 0x08, mix, 9 }};
    int i;
    gLen = 0;
    Put("codec registers written:");
    for (i = 0; i < 9; i++) {
        Put(" "); PutHex(kWrites[i].reg, 2);
        Put(CodecWrite(kWrites[i].reg, kWrites[i].data, kWrites[i].count) ? "=ok" : "=FAIL");
    }
    gLine[gLen] = 0;
    for (i = 0; i <= gLen && i < 199; i++) gCodecResult[i] = gLine[i];
    gLen = 0;
}

/* ---- the tone ---- */
/* A triangle wave, about a fifth of full scale, the same in both ears; samples are big endian.
 * 441 Hz, or an octave higher; or silence. */
static void FillTone(void)
{
    SInt16 *sample = (SInt16 *)gBuffer;
    long i, period = gHigh ? 50 : 100;
    for (i = 0; i < kFrames; i++) {
        long k = i % period, v = (k < period / 2 ? k : period - k) * (100 / period);
        SInt16 s = gSilent ? 0 : (SInt16)((v - 25) * 260);
        sample[2 * i] = gEars == 2 ? 0 : s;
        sample[2 * i + 1] = gEars == 1 ? 0 : gEars == 3 ? (SInt16)-s : s;
    }
    (void)FlushProcessorCache(kCurrentAddressSpaceID, gBuffer, kBytes);
}

static int StartTone(void)
{
    UInt32 cmdPhys;
    long n;

    gBuffer = (UInt8 *)MemAllocatePhysicallyContiguous(kAllocSize, true);
    if (!gBuffer) return 0;
    gPrep.options = kIOLogicalRanges | kIOIsOutput;
    gPrep.addressSpace = kCurrentAddressSpaceID;
    gPrep.mappingEntryCount = kPages;
    gPrep.physicalMapping = gPhys;
    gPrep.rangeInfo.range.base = gBuffer;
    gPrep.rangeInfo.range.length = kAllocSize;
    if (PrepareMemoryForIO(&gPrep) != noErr) return 0;
    gPrepared = 1;
    if (gPrep.lengthPrepared < kAllocSize) return 0;

    FillTone();

    cmdPhys = (UInt32)gPhys[0] + kCmdOffset;
    gCmd = (volatile Dbdma *)(gBuffer + kCmdOffset);
    gCmd[0].reqCount = Swap16(kBytes);
    gCmd[0].command = Swap16(0x0000);                   /* OUTPUT_MORE */
    gCmd[0].address = Swap32((UInt32)gPhys[0]);
    gCmd[0].dependent = 0;
    gCmd[0].resCount = 0;
    gCmd[0].status = 0;
    gCmd[1].reqCount = 0;
    gCmd[1].command = Swap16(0x600C);                   /* NOP, branch always: loop */
    gCmd[1].address = 0;
    gCmd[1].dependent = Swap32(cmdPhys);
    gCmd[1].resCount = 0;
    gCmd[1].status = 0;
    (void)FlushProcessorCache(kCurrentAddressSpaceID, gBuffer, kAllocSize);

    Write32LE(kDmaOut + kDmaControl, ((kRun | kPause) << 16) | kPause);
    for (n = 0; n < 400000 && (Read32LE(kDmaOut + kDmaStatus) & kActive); n++) {}
    Write32LE(kDmaOut + kDmaControl, (kRun | kPause | kFlush | kWake) << 16);
    Write32LE(kDmaOut + kDmaCmdHi, 0);
    Write32LE(kDmaOut + kDmaCmdLo, cmdPhys);
    Write32LE(kDmaOut + kDmaControl, ((kRun | kWake) << 16) | (kRun | kWake));
    gPlaying = 1;
    return 1;
}

static void StopTone(void)
{
    long n;
    if (gPlaying) {
        Write32LE(kDmaOut + kDmaControl, (kRun | kPause | kFlush | kWake) << 16);
        for (n = 0; n < 400000 && (Read32LE(kDmaOut + kDmaStatus) & kActive); n++) {}
        gPlaying = 0;
    }
    if (gPrepared) (void)CheckpointIO(gPrep.preparationID, kNilOptions);
    if (gBuffer) (void)MemDeallocatePhysicallyContiguous(gBuffer);
    gBuffer = 0;
}

/* ---- the machine ---- */
static int FindMacIO(void)
{
    RegEntryIter cookie;
    RegEntryID entry;
    Boolean done = false;
    UInt32 address = 0;
    RegPropertyValueSize size = sizeof(address);
    int found = 0;
    if (RegistryEntryIDInit(&entry) != noErr || RegistryEntryIterateCreate(&cookie) != noErr) return 0;
    if (RegistryEntrySearch(&cookie, kRegIterSubTrees, &entry, &done, "name", "mac-io", 7) == noErr && !done &&
        RegistryPropertyGet(&entry, "AAPL,address", &address, &size) == noErr)
        found = address == 0x80000000UL;            /* where it is on the machine this was measured on */
    (void)RegistryEntryIterateDispose(&cookie);
    if (found) gBase = (volatile UInt8 *)address;
    return found;
}

/* headphone line, speaker amplifier line: 0x05 drives the pin high, 0x04 low */
static const UInt8 kCombos[4][2] = { { 0x05, 0x04 }, { 0x05, 0x05 }, { 0x04, 0x04 }, { 0x04, 0x05 } };

static void SetMutes(int setting)
{
    gSetting = setting;
    gHpPin = 0;
    Write8(kHpMute, setting ? kCombos[setting - 1][0] : gHpWas);
    Write8(kAmpMute, setting ? kCombos[setting - 1][1] : gAmpWas);
}

/* The headphone line alone: driven high, driven low, or not driven at all. */
static void NextHpPin(void)
{
    static const UInt8 kStates[3] = { 0x05, 0x04, 0x00 };
    Write8(kHpMute, kStates[gHpPin % 3]);
    gHpPin = gHpPin % 3 + 1;
}

/* ---- the window and the log ---- */
static int BuildLine(int i)
{
    gLen = 0;
    switch (i) {
    case 0: Put("Sound Test 3: find the headphones. They matter here, not the speakers."); break;
    case 1: Put("1 to 4 = mute lines (0 = as found)    H = headphone line alone: high, low, released"); break;
    case 2: Put("T = tone in: both ears, left, right, opposite      P = pitch    SPACE = off / on"); break;
    case 3:
        Put(gSilent ? "Tone: OFF" : gHigh ? "Tone: high" : "Tone: low");
        Put(gEars == 1 ? ", LEFT only" : gEars == 2 ? ", RIGHT only" : gEars == 3 ? ", OPPOSITE phase" : ", both ears");
        if (gHpPin) Put(gHpPin == 1 ? "    H: high" : gHpPin == 2 ? "    H: low" : "    H: released");
        break;
    case 4:
        Put("Setting now: "); gLine[gLen++] = (char)('0' + gSetting);
        Put(gSetting ? "" : " (as found)");
        break;
    case 5:
        Put("headphone line "); PutHex(Read8(kHpMute), 2); Put("   speaker line "); PutHex(Read8(kAmpMute), 2);
        Put("   reset line "); PutHex(Read8(kHwReset), 2);
        Put("   jack "); PutHex(Read8(kHpDetect), 2);
        Put((Read8(kHpDetect) & 2) ? " (empty)" : " (plugged)");
        break;
    case 6: Put(gCodecResult); break;
    case 7:
        Put("dma status "); PutHex(Read32LE(kDmaOut + kDmaStatus), 8);
        if (gCmd) { Put("   left "); PutHex(Swap16(gCmd[0].resCount), 4); Put(" done "); PutHex(Swap16(gCmd[0].status), 4); }
        break;
    case 8:
        Put("i2s format "); PutHex(Read32LE(kI2S + 0x10), 8); Put("   word sizes "); PutHex(Read32LE(kI2S + 0x60), 8);
        Put("   fcr1 "); PutHex(Read32LE(kFcr1), 8);
        break;
    case 9: Put(""); break;
    case 10: Put("S = save the log to the desktop      Q = quit (restores the lines)"); break;
    case 11: Put(gMessage); break;
    default: return 0;
    }
    return 1;
}

static void Draw(WindowPtr w)
{
    int i;
    SetPort(w);
    EraseRect(&w->portRect);
    TextSize(12);
    if (!gBase) {
        MoveTo(16, 30); DrawString("\pThis is not the iBook G4 this test was made for. Nothing was touched.");
        return;
    }
    for (i = 0; BuildLine(i); i++) {
        MoveTo(16, 24 + i * 16);
        DrawText(gLine, 0, gLen);
    }
}

static void Save(void)
{
    short vRef, ref;
    long dir, n;
    FSSpec spec;
    int i;
    const char *result = "Could not write the file.";
    if (FindFolder(kOnSystemDisk, kDesktopFolderType, kDontCreateFolder, &vRef, &dir) == noErr) {
        (void)FSMakeFSSpec(vRef, dir, "\pSound Log", &spec);
        (void)FSpDelete(&spec);
        if (FSpCreate(&spec, 'ttxt', 'TEXT', smSystemScript) == noErr && FSpOpenDF(&spec, fsWrPerm, &ref) == noErr) {
            for (i = 3; i <= 8; i++) {
                (void)BuildLine(i);
                gLine[gLen++] = '\r';
                n = gLen;
                (void)FSWrite(ref, &n, gLine);
            }
            (void)FSClose(ref);
            (void)FlushVol(NULL, vRef);
            result = "Saved: Sound Log, on the desktop.";
        }
    }
    for (i = 0; result[i] && i < 119; i++) gMessage[i] = result[i];
    gMessage[i] = 0;
}

int main(void)
{
    Rect r;
    WindowPtr w;
    EventRecord e;
    Boolean done = false;
    unsigned long last = 0;

    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(NULL);
    InitCursor();

    SetRect(&r, 20, 50, 620, 270);
    w = NewWindow(NULL, &r, "\pSound Test", true, noGrowDocProc, (WindowPtr)-1L, true, 0);

    if (FindMacIO()) {
        gHpWas = Read8(kHpMute);
        gAmpWas = Read8(kAmpMute);
        SetUpCodec();
        if (!StartTone()) {
            const char *s = "Could not set up the memory for the tone.";
            int i;
            for (i = 0; s[i]; i++) gMessage[i] = s[i];
        }
    }

    while (!done) {
        if (WaitNextEvent(everyEvent, &e, 10, NULL)) {
            if (e.what == updateEvt) {
                BeginUpdate((WindowPtr)e.message);
                Draw((WindowPtr)e.message);
                EndUpdate((WindowPtr)e.message);
            } else if (e.what == keyDown) {
                char c = e.message & charCodeMask;
                if (c == 'q' || c == 'Q') done = true;
                else if (gBase && c >= '0' && c <= '4') SetMutes(c - '0');
                else if (gPlaying && c == ' ') { gSilent = !gSilent; FillTone(); }
                else if (gPlaying && (c == 'p' || c == 'P')) { gHigh = !gHigh; FillTone(); }
                else if (gPlaying && (c == 't' || c == 'T')) { gEars = (gEars + 1) % 4; FillTone(); }
                else if (gBase && (c == 'h' || c == 'H')) NextHpPin();
                else if (gBase && (c == 's' || c == 'S')) Save();
                Draw(w);
            } else if (e.what == mouseDown) {
                WindowPtr hit;
                short part = FindWindow(e.where, &hit);
                if (part == inGoAway && TrackGoAway(hit, e.where)) done = true;
                else if (part == inDrag) DragWindow(hit, e.where, &qd.screenBits.bounds);
            }
        }
        if (gBase && TickCount() - last >= 30) {
            last = TickCount();
            Draw(w);
        }
    }
    if (gBase) {
        StopTone();
        SetMutes(0);
    }
    return 0;
}
