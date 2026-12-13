# Onboard audio on an iBook G4 under Mac OS 9 — technical findings

**Status: unsolved. Audio hardware driven successfully end to end; no sound produced.**

This document is self-contained. It records everything established on real
hardware, every dead end and why it is a dead end, the traps that cost the
most time, and what remains untested. It is written so that someone with no
access to the original repository can pick the work up from here.

Last updated 2026-09-04.

---

## 1. The machine

| | |
|---|---|
| Model | iBook G4 12", 1.33 GHz, mid-2005 — **PowerBook6,7** |
| I/O controller | Apple **Intrepid** mac-io |
| Audio codec | **TAS3004** ("snapper" in Apple/Linux naming), on I2C |
| OS | Mac OS 9.2.2 via the MacOS9Lives unsupported-G4 hack |
| Mac OS ROM | **10.2.1 (Generic)** from the MacOS9Lives CD |

The machine never officially supported Mac OS 9. It boots only with the
community hack, and the audio hardware has no working driver under it.

---

## 2. The problem in one paragraph

Mac OS 9 shows **no output device at all** in Control Panels → Sound. The
Sound Manager never binds a driver, so the I2S cell is never initialised and
nothing is played. This is not a volume or routing problem and not a codec
problem in the first instance — it is a missing driver. Attempting to make
OS 9 load its own I2S driver **hangs the machine at boot**. Driving the
hardware directly from our own code works perfectly at the transport level
but still produces silence, for reasons not yet identified.

---

## 3. Verified hardware facts

Everything in this section was read from the machine's own Open Firmware
device tree or measured on hardware. None of it is inferred.

### 3.1 Address map

| Item | Address | Notes |
|---|---|---|
| mac-io (Intrepid) | `0x80000000` | size `0x00080000` |
| GPIO block | `0x80000050` | mac-io + `0x50` |
| I2S cell (`i2s-a`) | `0x80010000` | size `0x1000` |
| **Output DBDMA channel** | `0x80008000` | size `0x100` |
| Input DBDMA channel | `0x80008100` | size `0x100` |
| `i2s-b` (modem) | `0x80011000` | not audio |
| I2C controller | `0x80018000` | mac-io + `0x18000`, register step `0x10` |
| Feature control FCR0–3 | mac-io + `0x38`/`0x3C`/`0x40`/`0x44` | |

All taken from each node's `AAPL,address` property.

> **The Mac Mini fix's DBDMA offset (`mac-io + 0x8200`) is wrong for this
> machine.** It points at a different device and always reads as zeros.

### 3.2 GPIO map

The `gpio` node sits at mac-io + `0x50`. Each child's `reg` is an offset
**within that block**, so **absolute = `0x50` + reg**.

| Node | reg | Absolute | Observed | Meaning |
|---|---|---|---|---|
| `extint-gpio1` | `0x09` | `0x59` | — | |
| `headphone-detect` | `0x17` | `0x67` | `0x82` | bit 1 set = **no jack inserted** |
| `modem-reset` | `0x1D` | `0x6D` | `0x04` | not audio |
| `gpio4` / `firewirePD-gpio` | `0x1E` | `0x6E` | `0x04` | **FireWire power-down — not audio** |
| `headphone-mute` | `0x1F` | `0x6F` | `0x07` | driven HIGH = muted |
| `amp-mute` | `0x20` | `0x70` | `0x04` | driven LOW = speakers live |
| `hw-reset` | `0x25` | `0x75` | `0x07` | **active-low; firmware leaves it correctly de-asserted** |

That `headphone-detect` lands on `0x67` independently reproduces the pin the
Mac Mini work found by trial and error, which is what confirms the
`0x50 + reg` rule rather than leaving it a guess.

**GPIO byte layout** (standard KeyLargo, *not* the layout in the Mac Mini
notes, which had bits 0 and 2 swapped):

```
0x04  output enable
0x01  output data
0x02  input data (read-only, reflects the pin)

write 0x05 -> drive HIGH    write 0x04 -> drive LOW
readback 0x07 = output enabled, driving high, reading high
```

**Mute polarity is active-high** (1 = muted). At boot with no jack the
machine already has `headphone-mute` HIGH and `amp-mute` LOW — headphones
muted, speakers live, which is correct. **The mute GPIOs need no fixing.**

### 3.3 I2S cell — already configured by firmware

**These registers are LITTLE-ENDIAN on a big-endian CPU.** Reading them with
a normal 32-bit load gives byte-swapped garbage. This single fact invalidated
several days of earlier readings.

Register offsets from the cell base:

```
0x00  intr_ctl        0x40  frame_count
0x10  serial_format   0x50  frame_match
0x20  codec_msg_out   0x60  data_word_sizes
0x30  codec_msg_in    0x70  peak_level_sel
```

Observed `serial_format` = **`0x41190000`**, which decodes as:

| Field | Bits | Value | Meaning |
|---|---|---|---|
| clock source | 31:30 | 1 | 45.1584 MHz |
| MCLK divisor | 28:24 | 1 | ÷4 → 11.2896 MHz = 44100 × 256 |
| SCLK divisor | 23:20 | 1 | ÷4 → 2.8224 MHz = 44100 × 64 |
| SCLK master | 19 | 1 | the cell generates the clocks |
| serial format | 18:16 | 1 | I2S 64× |

**Firmware already configures the cell for 44.1 kHz stereo I2S.** No clock
bring-up is required. `data_word_sizes` reads `0x02000200` = 2 channels in,
2 channels out, 16-bit — also already correct.

Divisor encoding: field value *d* means divisor `(d + 1) × 2`, except the
special encodings `0x14`→1, `0x13`→3, `0x12`→5, `0x0E`→14 for MCLK and
`8`→1, `9`→3 for SCLK.

### 3.4 Feature control

`FCR1` (mac-io + `0x3C`, little-endian) reads **`0x01803440`**:

```
KL1_I2S0_CELL_ENABLE  0x0400  SET
KL1_I2S0_CLK_ENABLE   0x1000  SET
KL1_I2S0_ENABLE       0x2000  SET
```

All three audio gates are on. Clock gating is **not** a problem. (The Mac
Mini's extra FCR1 bits over ours are `0x21`, which on Intrepid is USB2 power
management, not audio.)

### 3.5 I2C controller (Keywest)

At mac-io + `0x18000`, register step `0x10`, so register *N* is at
`base + N × 0x10`.

```
0 mode      1 control    2 status     3 isr
4 ier       5 address    6 subaddress 7 data

mode:     speed 100 kHz = 0x00; dumb 0x00, standard 0x04,
          standardsub 0x08, combined 0x0C; channel in bits 7:4
control:  AAK 0x01, XADDR 0x02, STOP 0x04, START 0x08
status:   BUSY 0x01, LAST_AAK 0x02, LAST_RW 0x04, SDA 0x08, SCL 0x10
isr/ier:  DATA 0x01, ADDR 0x02, STOP 0x04, START 0x08
```

Only one device sits on this bus: the codec. The thermal sensors, fans and
accelerometer are on a **separate** uni-north controller at `0xF8001000`
(`keywest-i2c`), so there is no contention.

### 3.6 The codec

Device tree node:

```
i2c   reg=00018000  compat=mac-io-i2c-control  AAPLaddr=80018000  step=0010
  i2c-bus  reg=00000000
    codec  reg=0000006A  device_type=codec  compatible="tas3004|codec"
```

The address is `reg >> 1` = **7-bit `0x35`** (Linux does exactly this:
`mix->i2c.addr = (*paddr) >> 1`). The 8-bit write address is `0x6A`.
`TAS_I2C_ADDR 0x34` in Linux is only a fallback for nodes with no `reg`.

**Verified on hardware:** writes to `0x35` are acknowledged; writes to `0x36`
are not. Address discrimination works, so a reported success is meaningful.

---

## 4. What works: driving the hardware directly

A PowerPC application successfully plays a DMA stream into the codec. The
transport is proven; only the audible result is missing.

### 4.1 Codec register values

All values verified against Linux `sound/ppc/tumbler.c` and
`tumbler_volume.h` (kernel v6.1 — `sound/aoa` and this driver were removed
from later kernels, so pin to a tag).

| Reg | Bytes | Value | Meaning |
|---|---|---|---|
| `0x01` MCS | 1 | `0x60` | normal operation, SCLK 64fps, I2S, 16-bit |
| `0x43` MCS2 | 1 | `0x02` | all-pass mode |
| `0x40` ACS | 1 | `0x00` | normal output, no de-emphasis, power-up |
| `0x02` DRC | 6 | `51 02 00 B0 60 A0` | compressor **disabled** |
| `0x04` VOL | 6 | two 24-bit BE gains, L then R | |
| `0x05` TREBLE | 1 | `0x72` | flat (index 36 of 73) |
| `0x06` BASS | 1 | `0x72` | flat |
| `0x07` LMIX | 9 | three 24-bit BE gains: PCM, PCM2, ADC | |
| `0x08` RMIX | 9 | same | |

> **The two gain tables are on different scales — 16× apart.** This is easy
> to get wrong and produces a silent-looking result.
>
> ```
> master_volume_table[140] = 0x010000   unity   max 0x07F17B  (+18 dB)
> mixer_volume_table [140] = 0x100000   unity   max 0x7F17AF  (+18 dB)
> ```
>
> Both tables are 177 entries spanning −70 dB to +18 dB in 0.5 dB steps.
> Writing master-scale unity into the mixer costs 24 dB.

`snapper_init_client` in Linux writes only MCS, MCS2 and ACS. DRC and the
tone controls are written elsewhere in that driver; both were tried here.

### 4.2 I2C write transaction (standardsub mode)

The controller drives START, address, sub-address and data itself.

```c
KWWrite(ISR, 0x0F);                    /* clear stale events        */
wait for (status & BUSY) == 0;         /* never start on a busy bus */

KWWrite(MODE, 0x08);                   /* standardsub, 100 kHz, ch 0 */
KWWrite(IER, 0);                       /* poll, no interrupts        */
KWWrite(ISR, 0x0F);
KWWrite(ADDR, 0x6A);                   /* 8-bit write address        */
KWWrite(SUBADDR, reg);
KWWrite(CONTROL, 0x02);                /* XADDR starts the transfer  */

wait for ISR & 0x02 (ADDR);
if (!(status & 0x02 /* LAST_AAK */)) fail;
KWWrite(ISR, 0x02);

for each data byte:
    KWWrite(DATA, byte);
    wait for ISR & 0x01 (DATA);
    KWWrite(ISR, 0x01);

KWWrite(CONTROL, 0x04);                /* STOP */
wait for ISR & 0x04;
KWWrite(ISR, 0x0F);
```

Every wait must be bounded by an iteration count. **Always issue STOP on the
failure paths too**, or one bad transaction poisons every following one.

### 4.3 DBDMA

Registers and descriptors are **little-endian**.

```
Channel registers:  0x00 control   0x04 status   0x08 cmdptr_hi
                    0x0C cmdptr    0x10 intr_sel 0x14 br_sel  0x18 wait_sel

Control is written as (mask << 16) | value — the upper half is a write
enable mask for the lower half.

Status/control bits: RUN 0x8000  PAUSE 0x4000  FLUSH 0x2000  WAKE 0x1000
                     DEAD 0x0800 ACTIVE 0x0400 BT 0x0100

Descriptor, 16 bytes, all little-endian:
    u16 reqCount;  u16 command;  u32 physAddr;
    u32 cmdDep;    u16 resCount; u16 xferStatus;

Opcodes (bits 15:12): OUTPUT_MORE 0x0000  OUTPUT_LAST 0x1000
                      INPUT_MORE  0x2000  INPUT_LAST  0x3000
                      STORE_WORD  0x4000  LOAD_WORD   0x5000
                      NOP         0x6000  STOP        0x7000
Modifiers: INTR_ALWAYS 0x30  BR_ALWAYS 0x0C  WAIT_ALWAYS 0x03
```

A looping tone needs two descriptors:

```c
cmd[0] = OUTPUT_MORE, reqCount = bufBytes, physAddr = bufferPhys
cmd[1] = NOP | BR_ALWAYS, cmdDep = physical address of cmd[0]
```

Start sequence:

```c
/* stop first — the command pointer cannot be loaded while running */
WriteLE32(CONTROL, ((RUN|PAUSE) << 16) | PAUSE);
wait for (status & ACTIVE) == 0;
WriteLE32(CONTROL, ((RUN|PAUSE|FLUSH|WAKE) << 16) | 0);

WriteLE32(CMDPTR_HI, 0);
WriteLE32(CMDPTR, cmdListPhys);
WriteLE32(CONTROL, ((RUN|WAKE) << 16) | (RUN|WAKE));
```

### 4.4 Physical memory

`MemAllocatePhysicallyContiguous` then `PrepareMemoryForIO` with
`kIOLogicalRanges | kIOIsOutput`; the physical address comes back in the
`physicalMapping` table. `FlushProcessorCache` the buffer and the command
list before starting the channel, since the CPU wrote them and DMA reads RAM.

**These calls are CFM-only PowerPC.** Unlike the Name Registry calls, they
carry no 68K inline trap, which is why the probe had to be a PowerPC
application rather than a 68K one.

### 4.5 Proof the transport works

A single-shot `OUTPUT_LAST` of 17,640 bytes (0.1 s of 44.1 kHz stereo 16-bit)
completes in **exactly 6 ticks = 0.1 s**. The looping program sets `BT`
(branch taken), `resCount` reaches `0000`, `xferStatus` reaches `8400`.

**The I2S cell is clocking our data out in real time.** It is not accepting
and discarding. Memory → DBDMA → I2S serial link is fully functional.

---

## 5. What does not work

**With all of the above correct and verified, there is no audible output**,
from speakers or headphones, at any mixer gain from unity to +12 dB.

State at the moment of silence:

- All nine codec registers written, every byte acknowledged
- Codec confirmed present at `0x35`, absent at `0x36`
- `hw-reset` de-asserted (untouched, as firmware left it)
- `amp-mute` LOW, `headphone-mute` HIGH, jack empty — speakers selected
- I2S cell configured for 44.1 kHz stereo, all FCR gates on
- DBDMA looping, transferring at real time

---

## 6. Dead ends, and why

### 6.1 Porting the Mac Mini G4 audio fix

Upstream: `matouspikous/MacLegacyLabs`, `MacMiniAudioFix - max sound`.

Its premise **inverts** on this machine. Its own TECHNICAL.txt says the Mac
Mini has *no* I2C codec — audio is a bare "Toonie" DAC inside Intrepid, so
enabling the amplifier GPIOs is sufficient because nothing else is in the
path. Its failure log records: *"v1: Attempted I2C writes to TAS3004 at
address 0x34/0x35. Result: NACK, no effect. The chip does not exist on Mac
Mini."* The iBook **does** have that chip.

Worse, the ported pin assignments are wrong here: `0x6E` is the FireWire
power-down line, `0x79` is claimed by no node at all, and `0x6F`/`0x70` are
**mute** lines rather than amp enables. The machine already had them set
correctly, so the "fix" was **muting the speakers it was meant to enable**.

Its GPIO bit-layout notes also have bits 0 and 2 swapped relative to the
actual KeyLargo layout.

Do not port this fix. Some of its empirical findings (headphone detect at
`0x67`, readback `0x07` meaning an active output) are still useful.

### 6.2 Making OS 9 load its own I2S driver — hangs the boot

This is the most important negative result in the document.

The MacOS9Lives Open Firmware patch is:

```forth
dev /pci@F2000000/mac-io/i2s/i2s-a
" screamer" encode-string " compatible" property
device-end
```

**That patch is not a way to bind a sound driver. It is what stops the
machine hanging.** Natively, `i2s-a` already has `compatible = i2sbus` and
`AAPL,sndio-frag-name = I2SAudioPlugin`. With those left alone, OS 9 loads
`I2SAudioPlugin`, which **hangs during startup** — progress bar barely
moving, one extension icon shown, then a bomb. Overwriting `compatible` with
`screamer` prevents that plugin from loading, and the machine boots.

Confirmed by experiment:

| Configuration | Result |
|---|---|
| native (`i2sbus` + `I2SAudioPlugin`) | **hang at boot** |
| codec plugin name corrected to `TumblerPlugin` | **hang at boot** |
| `compatible = screamer` on `i2s-a` | boots, no output device |

With `screamer`, OS 9 attaches an AWACS/DAVbus driver instead — its strings
include `davbus`, `:davbus`, `.AppleSoundInput`, `ndrvsond`,
`SndHWUtilitiesLib`, and **no** mention of i2s, snapper, tumbler or tas3004.
It looks for a `davbus` node that does not exist on this machine, so it loads
and then publishes nothing.

This is why no MacOS9Lives machine with an Intrepid controller has working
audio.

### 6.3 OS 9's sound plugin architecture — mapped, but unusable

Worth recording for anyone who wants to attack the driver route.

**Mac OS ROM 10.2.1 (Generic) contains no sound support at all.** Data fork
2.79 MB, resource fork 616 KB. Only sound-related strings are `davbus`,
`awacs`, `HandleSpecialNode: Awacs base address = 0x%08X.` and
`-- Has Awacs Sound Chip.`. Resource map: 66 types, 2 `ndrv`, 1 `snd `, and
**no `sdev`**. The only named driver is `ti1210` (a CardBus controller).
`Intrepid` appears zero times.

**`System Folder:System` is where the sound stack lives.** It has 13 `ndrv`,
39 `thng`, and 5 `sdev` components (`awgc`, `bsnd`, `awac`, `asc`, `sing` —
all legacy). The interesting parts are PowerPC shared libraries stored as
`nlib` resources:

| `nlib` id | Contents |
|---|---|
| −20696 | `TumblerPlugin`, `DacaPlugin`, `BurgundyPlugin`, `GCAwacsPlugin`, `USBAudioPlugin`; matches on `model` / `compatible` |
| −20920 | `I2SAudioPlugin`; matches `compatible` = `davbus` or `i2sbus`; full SndIO/DBDMA API |
| −20919 | `i2s-serial-format`, `mclk-sample-rate-ratio`, `driver-ist` |
| −20990 | `SndHWUtilitiesLib` — `sound-root`, `sound-objects`, `FindCompatibleNode`, `ReadIIC`/`WriteIIC`/`NoIIC`, `LoadEQCoefficientsTable` |

The stack selects plugins by reading two device-tree properties and calling
`GetSharedLibrary` on the names it finds:

```
AAPL,sndio-frag-name    which bus plugin    (natively "I2SAudioPlugin")
AAPL,sndhw-frag-name    which codec plugin
```

Other properties it reads: `sound-objects`, `sound-root`, `hardware-types`,
`sample-precisions`, `device-id`, `vendor-id`, `icon-id`, `port-type`,
`port-connection`, `sub-frame`, `AAPL,output-component`,
`AAPL,input-component`, `AAPL,sndhw-plugin-id`.

Note that this machine's `sound` node ships with
`AAPL,sndhw-frag-name = "I2SAudioPlugin"` — the *bus* plugin in the *codec*
plugin slot, which is almost certainly a bug in Apple's tree that OS X never
noticed because it ignores these properties. Correcting it to
`TumblerPlugin` did not stop the hang.

**There is no snapper (TAS3004) plugin anywhere.** `TumblerPlugin` is
TAS3001. So even if the hang were fixed, the codec plugin would be wrong.

### 6.4 Pulsing the codec's hardware reset — actively harmful

`hw-reset` at `0x75` reads `0x07` (driven HIGH) and is **active-low**;
firmware already leaves it correctly de-asserted.

Driving it LOW takes the codec off the bus entirely (status `0x18`, no
`LAST_AAK`). Pulsing it with guessed timing left the chip in a state where it
**still acknowledges its address but no longer completes data phases** — all
register writes fail. **That state persists across application launches and
is cleared only by a reboot.** It cost two test cycles before being
recognised.

Do not touch this line.

### 6.5 Reading codec registers back — unresolved

The one assumption never verified is whether register writes land where
intended. An I2C read using Keywest **combined** mode (`0x0C`) was attempted:

```
MCS 01  wrote 60  read --  isr 04  stat 19   NO DATA   (all five registers)
```

`isr 04` means only STOP was ever seen — the address phase never completed.
Either the TAS3004 does not support register reads, or the combined-mode
sequence needs ACK handling that was not implemented. **These two cases were
not distinguished.** This is the most promising remaining thread.

Note also: writing to a nonexistent address (the `0x36` control test) leaves
the controller wedged for subsequent transactions in the same run.

---

## 7. Traps that cost the most time

1. **I2S, DBDMA and FCR registers are little-endian.** Every reading taken
   before this was understood was byte-swapped and misinterpreted.
2. **GPIO and codec state persist across application launches.** A run that
   breaks the codec poisons every later run until a reboot. Always
   re-establish a known-good baseline first.
3. **The master and mixer gain tables differ by 16×.**
4. **A failed I2C transaction poisons the next one** unless STOP is issued on
   every failure path.
5. **Put a build tag in the log output.** Three test cycles were lost to logs
   that looked stale but were actually produced by code that compiled fine
   and did nothing, because the new functions were never called.
6. **`resCount`/`xferStatus`/`BT` prove transfer; channel `status` alone does
   not.** A channel stalled on a device that never requests data reads
   identical to one transferring at full speed.
7. **Change one variable per test.** Two cycles were lost to a run that
   changed both the reset line and the codec-programming order.

---

## 8. Build environment

Retro68 (`ghcr.io/autc04/retro68` Docker image), driven from GitHub Actions;
nothing was ever compiled locally. Apple's Universal Interfaces 3.4 are
vendored and installed into the toolchain with
`interfaces-and-libraries.sh`.

Two mutually exclusive products, because they need different toolchains:

| Product | Toolchain | Notes |
|---|---|---|
| `INIT` code resource | `m68k-apple-macos` | flat-linked (`-Wl,--mac-flat`) + Rez `$$read()`, per Retro68's `Samples/SystemExtension`; links `Interface` |
| PowerPC application | `powerpc-apple-macos` | `add_application`; links `InterfaceLib NameRegistryLib DriverServicesLib` |

**Do not attempt a native PowerPC code resource.** Two hardware tests crashed
at boot with *Illegal instruction* on the first TOC-relative (`r2`) access:
OS 9's INIT loader does not prepare a raw PEF in a resource as a CFM
fragment, so `r2` is never initialised. A PowerPC *application* is fine — it
loads through the normal `cfrg` + data-fork path.

Note that touching the File Manager at all from 68K links Apple's monolithic
`Interface.o` and takes the INIT from ~5 KB to ~51 KB. Harmless, but
surprising.

**Development should be done as an application, not an INIT.** An INIT costs
a full reboot per test; an application costs a double-click. Only move code
into an INIT once it works.

---

## 9. Open questions, in the order worth attacking

1. **Do the codec register writes actually land?** Resolve the read-back
   (§6.5) — fix the combined-mode sequence, or confirm from the TAS3004
   datasheet whether reads are supported at all. Until this is answered,
   "the codec is at fault" and "we never programmed the codec" cannot be
   distinguished, and everything else is guesswork.
2. **Biquad / EQ coefficients.** Apple's `SndHWUtilitiesLib` exports
   `LoadEQCoefficientsTable` and `GetCustomEQCoefficients`; Linux's init does
   not touch the filters. TAS3004 has seven biquads per channel and
   undefined power-on coefficients would multiply the signal to nothing.
   Note the counter-argument: Linux gets sound on comparable hardware
   *without* loading them, which is why this is second rather than first.
   Needs the TAS3004 datasheet's filter format.
3. **Is there an analog enable beyond `amp-mute`?** The device tree names no
   other audio GPIO, but the tree may be incomplete.
4. **Why does `I2SAudioPlugin` hang on Intrepid?** The plugin is a 8.7 KB PEF
   in `nlib` −20920 in the System file and can be disassembled. If the hang
   were patched, OS 9 would supply the transport and a Sound Manager output
   device, and only the TAS3004 codec half would need writing.
5. **A Sound Manager output component.** Only worth starting once a tone has
   actually been produced by any means.

---

## 10. References

| | |
|---|---|
| Upstream Mac Mini fix | `github.com/matouspikous/MacLegacyLabs` → `MacMiniAudioFix - max sound` (`MacMiniAudioFix.c`, `TECHNICAL.txt`) |
| Codec register values, gain tables | Linux `sound/ppc/tumbler.c`, `sound/ppc/tumbler_volume.h` (**pin to v6.1**; removed from later kernels) |
| I2S register definitions | Linux `sound/aoa/soundbus/i2sbus/interface.h` (**v6.1**; `sound/aoa` removed later) |
| DBDMA definitions | Linux `arch/powerpc/include/asm/dbdma.h` |
| Keywest I2C programming | Linux `arch/powerpc/platforms/powermac/low_i2c.c` |
| FCR bit definitions | Linux `arch/powerpc/include/asm/keylargo.h` |
| Toolchain | `github.com/autc04/Retro68` |
| Community | macos9lives.com |

Fetch kernel files at a tag, e.g.
`gh api "repos/torvalds/linux/contents/<path>?ref=v6.1" --jq .content | base64 -d`.

---

## 11. Honest summary

The hardware is fully mapped and can be driven. A PowerPC application on this
machine can find the audio hardware through the Name Registry, allocate
physically contiguous memory, build a DBDMA program, and stream it into the
I2S cell at exactly real-time 44.1 kHz, while talking to a TAS3004 that
acknowledges every byte at address `0x35`. That is most of a driver, and all
of it is verified rather than assumed.

What is missing is the reason none of that produces sound. The most likely
candidates are that the codec register writes are not landing where intended
(unverified — the read-back never worked), or that some part of the codec's
internal signal path is unconfigured in a way Linux's driver does not have to
handle on the machines it supports.

The work stopped here by choice, not because the remaining questions are
unanswerable.

## Later finding (2026-12-13)

Sections 6.3 and 9 are wrong on one point: the **Apple Audio Extension** (in Extensions, not the System file
or ROM) does contain a `SnapperPlugin` for the TAS3004, next to `I2SAudioPlugin` and `TumblerPlugin`, and
reads `audio-gpio`, `audio-gpio-active-state`, `amp-mute` and `audio-hw-reset`. Naming
`AAPL,sndhw-frag-name = SnapperPlugin` was never tried.

## First sound (2026-12-13)

**The speaker line (`amp-mute`, 0x70) is active LOW.** With it driven high (`0x05`) the tone was audible on the
speakers, with `headphone-mute` either way; with it low (`0x04`, as the firmware leaves it) silence. Sections
3.2 and 5 assumed the opposite, and that was why nothing was heard. All nine codec writes were acknowledged
and the looped DBDMA ran. Headphones: still to be sorted out.

## Headphones (2026-12-13)

**`headphone-mute` (0x6F) is also active LOW**: driven high (`0x05`) the headphones play, low or released they
are silent. So: headphones in (`headphone-detect` bit 1 clear) = 0x6F high, 0x70 low; no jack = 0x6F low,
0x70 high. Open: with the left channel alone only a thin whistle was heard, the right channel was full.

## Stage 1: the Sound Manager plays through our component (2026-12-13)

`SoundOutput` registered an `sdev` component on the iBook. The device showed up in the Sound control panel, and
system sounds, alerts and video sound then played through the speakers, with Virtual Memory off. From the log:
2031 blocks with sound, no source errors.

- Sound tried from the program before the Sound control panel had been opened was silent, and the program's own
  channel got error -201. `SetDefaultComponent` alone does not appear to make the device the current output.
- Delegated `GetInfo` requests for `hmap` (-205) and `cmfa` (-231) fail in the mixer and are harmless.

## Stage 2: the extension (`extension/`), not yet tested

A `thng` file for the Extensions folder. Differences from `SoundOutput`: memory, codec, DMA and timer are set up
in `InitOutputDevice` and undone at the last close; the timer also switches speakers and headphones; volume and
mute are kept as a sound preference; it registers only where the `sound` node has layout-id 80.

### The first extension hung the startup

Its code resource's PEF main symbol was the PowerPC function. The Component Manager calls the entry point as a
universal procedure pointer, so main has to be a routine descriptor (TN 1004); this is the likely cause, not yet
confirmed on the iBook. Fixed, and `check/` registers the file from an application so that a fault shows up
before the file goes into Extensions again.

SoundCheck then passed on the iBook (register, open, InitOutputDevice, close all 0); unregistering gave -3001
because the Sound Manager still had the component open. So the routine descriptor was the fix for the hang.

1.0b1 adds: the volume's low word is the left channel and the high word the right (Inside Macintosh: Sound;
they were swapped), a component icon and family, a custom file icon and a `vers` resource.
