/* "Sound Support" (until 1.0 "iBook Sound"): a sound output for the 12" iBook G4 mid 2005 under Mac OS 9.
 *
 * A Component Manager file (type 'thng') for the Extensions folder. It holds one 'sdev' component in
 * PowerPC code. The Sound Manager does the mixing with Apple's mixer; this plays the result through the
 * TAS3004 codec, and switches between speakers and headphones.
 *
 * The component may be unloaded whenever nobody has it open, so nothing is kept from one opening to the
 * next: everything is set up in InitOutputDevice and undone at the last close. Volume and mute are kept
 * as a sound preference. Holding Shift at startup leaves the file out.
 *
 * Written with the help of Claude (Anthropic). */
#include <Memory.h>
#include <Timer.h>
#include <Components.h>
#include <Sound.h>
#include <NameRegistry.h>
#include <DriverServices.h>
#include <MixedMode.h>
#include <ShutDown.h>
#include <Power.h>
#include <Gestalt.h>
#include <Events.h>
#include "../common/hardware.h"
#include "../common/diag.h"

#define kBlockFrames 1024                       /* 23 ms; one memory page */
#define kBlockBytes  (kBlockFrames * 4)
#define kBlocks      4
#define kAllocSize   ((kBlocks + 1) * 4096L)    /* the blocks, then the DMA commands */
#define kRate44100   0xAC440000UL
/* volumes: right in the high word, left in the low; 0x100 = full */
#define kCarefulVolume 0x00400040L              /* while the volume that was set is not known */
#define kPrefType    'iBkS'

typedef struct { UInt16 reqCount, command; UInt32 address, dependent; UInt16 resCount, status; } Dbdma;
typedef struct { long volume; short mute; } Settings;

static int gOpenCount = 0;
static ComponentInstance gMixer = 0;
static SoundComponentData gFormat;              /* what we ask the mixer for */
static SoundComponentData *gSource = 0;
static const UInt8 *gFrom;
static long gLeft = 0;
static UInt8 *gBuffer = 0;
static IOPreparationTable gPrep;
static PhysicalAddress gPhys[kBlocks + 1];
static int gPrepared = 0;
static volatile Dbdma *gCmd = 0;
static UInt32 gCmdPhys;
static int gNextFill = 0;
static TMTask gTimer;
static TimerUPP gTimerUPP = 0;
static UInt8 gOldHp, gOldAmp;
static int gPlugged = -1;
static long gVolume = kCarefulVolume;
static int gKnown = 0;                          /* gVolume is the one that was set, not a guess */
static short gMute = 0;
static int gDirty = 0;                          /* volume or mute changed and not yet saved */
static int gSeen = -1, gSeenFor = 0;            /* the jack as last read, and for how many ticks */
static int gShutdownInstalled = 0;
static long gBlocks = 0, gWithSound = 0, gSwitches = 0;

/* ---- is this the machine? ---- */
static int IsOurMachine(void)
{
#ifdef SOUND_EMULATOR                           /* for the settings only: there is no such hardware */
    return 1;
#else
    RegEntryIter cookie;
    RegEntryID entry;
    Boolean done = false;
    UInt32 layout = 0;
    RegPropertyValueSize size = sizeof(layout);
    int found = 0;
    if (!FindMacIO()) return 0;
    if (RegistryEntryIDInit(&entry) != noErr || RegistryEntryIterateCreate(&cookie) != noErr) return 0;
    if (RegistryEntrySearch(&cookie, kRegIterSubTrees, &entry, &done, "name", "sound", 6) == noErr && !done &&
        RegistryPropertyGet(&entry, "layout-id", &layout, &size) == noErr)
        found = layout == 80;
    (void)RegistryEntryIterateDispose(&cookie);
    return found;
#endif
}

/* ---- settings ---- */
static Kept *gKept = 0;

static void Note(long what, long value)         /* any level */
{
    long i;
    if (!gKept) return;
    i = gKept->events++ % kKeptEvents;
    gKept->event[i].ticks = TickCount();
    gKept->event[i].what = what;
    gKept->event[i].value = value;
}

static void FindKept(void)
{
    long at = 0;
    Kept *k;
    if (gKept) return;
    if (Gestalt(kKeptSelector, &at) == noErr) {
        if (at && ((Kept *)at)->size == sizeof(Kept)) gKept = (Kept *)at;
        return;
    }
    k = (Kept *)NewPtrSysClear(sizeof(Kept));
    if (!k) return;
    k->size = sizeof(Kept);
    if (NewGestaltValue(kKeptSelector, (long)k) == noErr) gKept = k;
    else DisposePtr((Ptr)k);
}

static void Keep(void)                          /* any level */
{
    if (!gKept || !gKnown) return;
    gKept->volume = gVolume;
    gKept->mute = gMute;
    gKept->valid = 1;
}

/* From the file once, while the Mac starts, from memory after that. It used to be read when something first
 * played, and full volume was used if that failed. While it is not known: a low volume, never saved, and every open tries again. */
/* The preference keeps the extension's old name, so that nobody's volume is lost. */
static void LoadSettings(void)
{
    Handle h;
    OSErr err = memFullErr;
    FindKept();
    if (gKept && gKept->valid) {
        gVolume = gKept->volume;
        gMute = (short)gKept->mute;
        gKnown = 1;
        Note(kEvKept, gVolume);
        return;
    }
    h = NewHandle(sizeof(Settings));
    gKnown = 0;
    if (h) {
        err = GetSoundPreference(kPrefType, (StringPtr)"\piBook Sound", h);
        if (err == noErr && GetHandleSize(h) >= (Size)sizeof(Settings)) {
            gVolume = ((Settings *)*h)->volume;
            gMute = ((Settings *)*h)->mute;
            gKnown = 1;
            Keep();
            Note(kEvLoad, gVolume);
            DisposeHandle(h);
            return;
        }
        DisposeHandle(h);
    }
    gVolume = kCarefulVolume;
    Note(kEvLoadFailed, err);
}

/* Allocates and writes a file: only from calls that can never come at interrupt time (the last close and
 * the shutdown procedure), which SetInfo is not promised to be. */
static void SaveSettings(void)
{
    Handle h;
    if (!gDirty || !gKnown) return;
    gDirty = 0;
    h = NewHandle(sizeof(Settings));
    if (!h) return;
    ((Settings *)*h)->volume = gVolume;
    ((Settings *)*h)->mute = gMute;
    Note(kEvSave, SetSoundPreference(kPrefType, (StringPtr)"\piBook Sound", h));
    DisposeHandle(h);
}

/* ---- at interrupt time: fill the DMA ring, watch the headphone jack ---- */
static void CopyFrames(SInt16 *out, long frames)
{
    long i, l = gMute ? 0 : gVolume & 0xFFFF, r = gMute ? 0 : (gVolume >> 16) & 0xFFFF;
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
            gSource = 0;
            if (SoundComponentGetSourceData(gMixer, &gSource) != noErr) break;
            if (!gSource || gSource->sampleCount <= 0 || !gSource->buffer) break;
            gFrom = gSource->buffer;
            gLeft = gSource->sampleCount;
        }
        n = kBlockFrames - done < gLeft ? kBlockFrames - done : gLeft;
        CopyFrames(out + 2 * done, n);
        done += n;
        gLeft -= n;
    }
    gBlocks++;
    if (done) gWithSound++;
    for (i = 2 * done; i < 2 * kBlockFrames; i++) out[i] = 0;
    (void)FlushProcessorCache(kCurrentAddressSpaceID, out, kBlockBytes);
}

/* headphones in: their line on, speakers off; otherwise the other way round (both lines: high = on) */
static void Route(void)
{
    int now = !(Read8(kHpDetect) & 2);
    if (now != gSeen) { gSeen = now; gSeenFor = 0; }
    else if (gSeenFor < 1000) gSeenFor++;
    /* at once after starting; later only when the jack has held still for some 50 ms */
    if (now == gPlugged || (gPlugged != -1 && gSeenFor < 10)) return;
    if (gPlugged != -1) gSwitches++;
    gPlugged = now;
    Write8(kHpMute, now ? 0x05 : 0x04);
    Write8(kAmpMute, now ? 0x04 : 0x05);
}

/* From the first block: the channel stopped, its command pointer set, and running again. */
static void RunDma(void)
{
    long n;
    gNextFill = 0;
    Write32LE(kDmaOut + kDmaControl, ((kRun | kPause) << 16) | kPause);
    for (n = 0; n < 400000 && (Read32LE(kDmaOut + kDmaStatus) & kActive); n++) {}
    Write32LE(kDmaOut + kDmaControl, (kRun | kPause | kFlush | kWake) << 16);
    Write32LE(kDmaOut + kDmaCmdHi, 0);
    Write32LE(kDmaOut + kDmaCmdLo, gCmdPhys);
    Write32LE(kDmaOut + kDmaControl, ((kRun | kWake) << 16) | (kRun | kWake));
}

/* Set up once more some time after a wake: at the wake itself it was not always enough, and only opening the device again
 * helped. A setup takes a few ms on the I2C bus; gBusy keeps this one out of another. */
static volatile int gBusy = 0;
static int gCodecLost = 0;
static UInt32 gAwakeAt = 0;                     /* 0: nothing left to do */
static int gLate = 0;
static void RenewLater(void)
{
    static const UInt16 kWhen[] = { 60, 240, 720 };     /* ticks after the wake */
    long failed;
    if (!gAwakeAt || gBusy || (SInt32)(TickCount() - gAwakeAt) < (SInt32)kWhen[gLate]) return;
    gBusy = 1;
    failed = SetUpCodec();
    RunDma();
    gBusy = 0;
    gCodecLost = failed != 0;
    gPlugged = -1;                              /* Route sets the lines again */
    Note(kEvLate, failed);
    if (++gLate == 3) gAwakeAt = 0;
}

static pascal void Tick(TMTaskPtr task)
{
    int playing;
    if (gAwakeAt) RenewLater();
    playing = (int)((Read32LE(kDmaOut + kDmaCmdLo) - gCmdPhys) / sizeof(Dbdma));
    if (playing >= kBlocks) playing = 0;
    while (gNextFill != playing) {              /* every block the hardware has finished with */
        FillBlock(gNextFill);
        gNextFill = (gNextFill + 1) % kBlocks;
    }
    Route();
    PrimeTime((QElemPtr)task, 5);
}

/* ---- starting and stopping the hardware, at task time ---- */

/* Restart and power off do not close the device: stop the timer and the DMA before the system goes. */
static pascal void OnShutDown(short stage)
{
    long n;
    (void)stage;
    gMixer = 0;
    if (gTimerUPP) RmvTime((QElemPtr)&gTimer);
    if (gCmd) {
        Write32LE(kDmaOut + kDmaControl, (kRun | kPause | kFlush | kWake) << 16);
        for (n = 0; n < 400000 && (Read32LE(kDmaOut + kDmaStatus) & kActive); n++) {}
        Write8(kHpMute, gOldHp);
        Write8(kAmpMute, gOldAmp);
    }
    SaveSettings();
}
static RoutineDescriptor gShutDownRD = BUILD_ROUTINE_DESCRIPTOR(uppShutDwnProcInfo, OnShutDown);

/* The Sound Manager may keep the device open through a sleep. The codec loses its registers there and the DMA goes on
 * afterwards, so the sound came back loud until the last user had left and the codec was set up anew. */
static int gSleepInstalled = 0;
static void RenewCodec(void)
{
#ifdef SOUND_EMULATOR
    long failed = 0;
#else
    long failed;
    gBusy = 1;
    failed = SetUpCodec();
    if (failed) failed = SetUpCodec();
    gBusy = 0;
#endif
    gCodecLost = failed != 0;
    gPlugged = -1;                              /* the timer sets the speaker and headphone lines again */
    Note(kEvWake, failed);
}
static pascal long OnSleep(long message, SleepQRecPtr record)
{
    (void)record;
    if ((short)message == sleepDemand) Note(kEvSleep, gOpenCount);
    if ((short)message == sleepWakeUp) {
        gAwakeAt = 0;
        RenewCodec();
        gLate = 0;
        gAwakeAt = TickCount() | 1;
    }
    return 0;
}
static RoutineDescriptor gSleepRD = BUILD_ROUTINE_DESCRIPTOR(uppSleepQProcInfo, OnSleep);
static SleepQRec gSleepQueue;
static void WatchSleep(int on)
{
    if (on == gSleepInstalled) return;
    gSleepInstalled = on;
    if (!on) { SleepQRemove(&gSleepQueue); return; }
    gSleepQueue.sleepQLink = 0;
    gSleepQueue.sleepQType = slpQType;
    gSleepQueue.sleepQProc = (SleepQUPP)&gSleepRD;
    gSleepQueue.sleepQFlags = 0;
    SleepQInstall(&gSleepQueue);
}

static void StopHardware(void)
{
    long n;
    WatchSleep(0);
    gCodecLost = 0;
    gAwakeAt = 0;
    if (gShutdownInstalled) { ShutDwnRemove((ShutDwnUPP)&gShutDownRD); gShutdownInstalled = 0; }
    if (gTimerUPP) {
        RmvTime((QElemPtr)&gTimer);
        DisposeTimerUPP(gTimerUPP);
        gTimerUPP = 0;
    }
    if (gCmd) {
        Write32LE(kDmaOut + kDmaControl, (kRun | kPause | kFlush | kWake) << 16);
        for (n = 0; n < 400000 && (Read32LE(kDmaOut + kDmaStatus) & kActive); n++) {}
        Write8(kHpMute, gOldHp);
        Write8(kAmpMute, gOldAmp);
        gCmd = 0;
    }
    if (gPrepared) { (void)CheckpointIO(gPrep.preparationID, kNilOptions); gPrepared = 0; }
    if (gBuffer) { (void)MemDeallocatePhysicallyContiguous(gBuffer); gBuffer = 0; }
}

static int StartHardware(void)
{
    THz zone;
    int i;

#ifdef SOUND_EMULATOR
    return 0;
#endif
    gBuffer = (UInt8 *)MemAllocatePhysicallyContiguous(kAllocSize, true);
    if (!gBuffer) return 0;
    gPrep.options = kIOLogicalRanges | kIOIsOutput;
    gPrep.addressSpace = kCurrentAddressSpaceID;
    gPrep.mappingEntryCount = kBlocks + 1;
    gPrep.physicalMapping = gPhys;
    gPrep.rangeInfo.range.base = gBuffer;
    gPrep.rangeInfo.range.length = kAllocSize;
    if (PrepareMemoryForIO(&gPrep) != noErr) return 0;
    gPrepared = 1;
    if (gPrep.lengthPrepared < kAllocSize) return 0;
    if (SetUpCodec() != 0) return 0;

    gOldHp = Read8(kHpMute);
    gOldAmp = Read8(kAmpMute);
    gCmd = (volatile Dbdma *)(gBuffer + kBlocks * 4096L);
    gCmdPhys = (UInt32)gPhys[0] + kBlocks * 4096UL;
    for (i = 0; i < kBlocks; i++) {
        gCmd[i].reqCount = Swap16(kBlockBytes);
        gCmd[i].command = Swap16(0x0000);               /* OUTPUT_MORE */
        gCmd[i].address = Swap32((UInt32)gPhys[0] + i * 4096UL);
    }
    gCmd[kBlocks].command = Swap16(0x600C);             /* NOP, branch always: loop */
    gCmd[kBlocks].dependent = Swap32(gCmdPhys);
    (void)FlushProcessorCache(kCurrentAddressSpaceID, gBuffer, kAllocSize);

    gLeft = 0;
    RunDma();
    gPlugged = gSeen = -1;
    gBlocks = gWithSound = gSwitches = 0;
    Route();

    zone = GetZone();                                   /* the descriptor must outlive any application */
    SetZone(SystemZone());
    gTimerUPP = NewTimerUPP(Tick);
    SetZone(zone);
    if (!gTimerUPP) return 0;
    gTimer.tmAddr = gTimerUPP;
    gTimer.tmWakeUp = 0;
    gTimer.tmReserved = 0;
    InsXTime((QElemPtr)&gTimer);
    PrimeTime((QElemPtr)&gTimer, 5);
    ShutDwnInstall((ShutDwnUPP)&gShutDownRD, sdOnUnmount);
    gShutdownInstalled = 1;
    WatchSleep(1);
    return 1;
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
    case siHardwareFormat:          BlockMoveData(&gFormat, p, sizeof(gFormat)); return noErr;
    case kDiagSelector: {
        Diag *d = (Diag *)p;
        d->blocks = gBlocks;
        d->withSound = gWithSound;
        d->switches = gSwitches;
        d->plugged = gPlugged;
        d->opens = gOpenCount;
        d->data = (unsigned long)&gOpenCount;
        d->sysStart = (unsigned long)SystemZone();
        d->sysEnd = (unsigned long)SystemZone()->bkLim;
        return noErr;
    }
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
    case siHardwareVolume:  gVolume = (long)p; gKnown = gDirty = 1; Keep(); Note(kEvVolume, gVolume); return noErr;
    case siSpeakerMute:
    case siHardwareMute:    gMute = (short)(long)p; gDirty = 1; Keep(); Note(kEvMute, gMute); return noErr;
    default:
        return gMixer ? SoundComponentSetInfo(gMixer, source, selector, p) : siUnknownInfoType;
    }
}

static ComponentResult InitOutputDevice(void)
{
    ComponentResult err;
    if (gMixer) return noErr;
    if (!IsOurMachine()) return noHardwareErr;
    gFormat.flags = 0;
    gFormat.format = 'twos';
    gFormat.numChannels = 2;
    gFormat.sampleSize = 16;
    gFormat.sampleRate = kRate44100;
    gFormat.sampleCount = kBlockFrames;
    gFormat.buffer = 0;
    gFormat.reserved = 0;
    if (!StartHardware()) { StopHardware(); return noHardwareErr; }
    err = OpenMixerSoundComponent(&gFormat, 0, &gMixer);
    if (err != noErr) { gMixer = 0; StopHardware(); }
    return err;
}

static pascal ComponentResult Dispatch(ComponentParameters *cp, Handle storage)
{
    short what = cp->what;
    (void)storage;

    switch (what) {
    case kComponentRegisterSelect:              /* 0 = register me */
        if (!IsOurMachine()) return 1;
        LoadSettings();
#ifdef SOUND_EMULATOR                           /* that the notice gets through, both ways */
        WatchSleep(1);
        (void)CallUniversalProc((UniversalProcPtr)gSleepQueue.sleepQProc, uppSleepQProcInfo, (long)sleepDemand, &gSleepQueue);
        (void)CallUniversalProc((UniversalProcPtr)gSleepQueue.sleepQProc, uppSleepQProcInfo, (long)sleepWakeUp, &gSleepQueue);
        WatchSleep(0);
#endif
        return 0;
    case kComponentOpenSelect:
        if (gOpenCount++ == 0 || !gKnown) LoadSettings();
        if (gCodecLost) RenewCodec();
        return noErr;
    case kComponentCloseSelect:
        if (gOpenCount > 0) gOpenCount--;
        if (gOpenCount == 0) {
            if (gMixer) {
                ComponentInstance mixer = gMixer;
                gMixer = 0;                     /* the timer stops asking first */
                StopHardware();
                SaveSettings();
                return CloseMixerSoundComponent(mixer);
            }
            StopHardware();
            SaveSettings();
        }
        return noErr;
    case kComponentCanDoSelect: {
        short s = *(short *)&cp->params[0];
        return (s >= kComponentRegisterSelect && s <= kComponentOpenSelect) ||
               s == kSoundComponentInitOutputDeviceSelect || s == kSoundComponentGetSourceSelect ||
               (s >= 0x0101 && s <= 0x0108);
    }
    case kComponentVersionSelect:
        return 0x00020000;
    case kSoundComponentInitOutputDeviceSelect:
        return InitOutputDevice();
    case kSoundComponentGetSourceSelect:
        *(ComponentInstance *)cp->params[0] = gMixer;
        return noErr;
    case 0x0103:                                /* GetInfo(source, selector, pointer), last one first */
        return GetInfo((SoundSource)cp->params[2], (OSType)cp->params[1], (void *)cp->params[0]);
    case 0x0104:                                /* SetInfo */
        return SetInfo((SoundSource)cp->params[2], (OSType)cp->params[1], (void *)cp->params[0]);
    default:
        if (what >= 0x0100 && gMixer) return DelegateComponentCall(cp, gMixer);
        return badComponentSelector;
    }
}

/* The entry point of the code resource. The Component Manager calls it as a universal procedure pointer,
 * so it has to be a routine descriptor, not the PowerPC function itself (Apple TN 1004). Calling the
 * function directly is what hung the first version at startup. */
RoutineDescriptor MainRD = BUILD_ROUTINE_DESCRIPTOR(uppComponentRoutineProcInfo, Dispatch);
