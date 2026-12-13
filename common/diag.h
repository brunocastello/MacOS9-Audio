/* What SoundCheck asks the driver with GetInfo 'iBkD': numbers to judge a run by. */
#define kDiagSelector 'iBkD'
typedef struct {
    long blocks, withSound;             /* DMA blocks filled since the hardware started, and those with sound */
    long switches, plugged;             /* speaker/headphone changes, and where it is now (1 = headphones) */
    long opens;                         /* instances open */
    unsigned long data, sysStart, sysEnd;   /* the driver's variables, and the system heap's bounds */
} Diag;
