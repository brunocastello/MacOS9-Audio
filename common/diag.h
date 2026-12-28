/* What SoundCheck asks the driver with GetInfo 'iBkD': numbers to judge a run by. */
#define kDiagSelector 'iBkD'
typedef struct {
    long blocks, withSound;             /* DMA blocks filled since the hardware started, and those with sound */
    long switches, plugged;             /* speaker/headphone changes, and where it is now (1 = headphones) */
    long opens;                         /* instances open */
    unsigned long data, sysStart, sysEnd;   /* the driver's variables, and the system heap's bounds */
} Diag;

/* The volume and mute as last set, in the system heap, found through Gestalt: the driver's own variables go
 * whenever nobody has it open. With the latest events, for SoundCheck to list. */
#define kKeptSelector 'iBkV'
#define kKeptEvents 24
enum { kEvLoad = 1, kEvLoadFailed, kEvKept, kEvVolume, kEvMute, kEvSave, kEvSleep, kEvWake, kEvLate };
typedef struct {
    unsigned long size;
    long volume, valid;                 /* valid: 1 = volume and mute are worth having */
    long mute;
    long events;                        /* so far; the latest kKeptEvents are below, in a ring */
    struct { unsigned long ticks; long what, value; } event[kKeptEvents];
} Kept;
