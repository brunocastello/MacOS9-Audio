/* The audio hardware of the 12" iBook G4 mid 2005: registers, codec, addresses. Tested with tonetest/.
 * See docs/TECHNICAL.md. Include after the Toolbox headers. */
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

static volatile UInt8 *gBase = 0;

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

/* Normal operation, unity volume, only the computer's sound in the mix. Returns how many writes failed. */
static int SetUpCodec(void)
{
    static const UInt8 mcs[1] = { 0x60 }, mcs2[1] = { 0x02 }, acs[1] = { 0x00 }, tone[1] = { 0x72 };
    static const UInt8 drc[6] = { 0x51, 0x02, 0x00, 0xB0, 0x60, 0xA0 };
    static const UInt8 volume[6] = { 0x01, 0x00, 0x00, 0x01, 0x00, 0x00 };
    static const UInt8 mix[9] = { 0x10, 0, 0, 0, 0, 0, 0, 0, 0 };
    static const struct { UInt8 reg; const UInt8 *data; int count; } kWrites[] = {
        { 0x01, mcs, 1 }, { 0x43, mcs2, 1 }, { 0x40, acs, 1 }, { 0x02, drc, 6 }, { 0x04, volume, 6 },
        { 0x05, tone, 1 }, { 0x06, tone, 1 }, { 0x07, mix, 9 }, { 0x08, mix, 9 }};
    int i, failed = 0;
    for (i = 0; i < 9; i++)
        if (!CodecWrite(kWrites[i].reg, kWrites[i].data, kWrites[i].count)) failed++;
    return failed;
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

