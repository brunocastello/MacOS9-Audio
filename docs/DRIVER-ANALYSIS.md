# What Apple's sound plugins expect (2026-12-13)

From reading the PowerPC code of the plugins inside the Apple Audio Extension.

## I2SAudioPlugin (moves the audio data)

At start it needs, on the sound bus node:
- `driver-ist`, 24 bytes: three interrupt set members (I2S, output DMA, input DMA);
- `AAPL,address`, 12 bytes: I2S cell, output DMA, input DMA. An address ending in 0x10000 is taken as i2s-a.
Without either it returns an error. Optional: `i2s-serial-format`, `mclk-sample-rate-ratio`.
It then starts the clock through the Power Manager (`PMActivateClock`) and installs DMA interrupt handlers.
Its start-up waits are all bounded. **The cause of the earlier boot hang was not found by reading it**; the
interrupt handlers and the clock calls are the parts that depend on the machine.

## SnapperPlugin (the TAS3004)

At start it needs, or returns error -201:
- some node whose `compatible` is `snapper`;
- an entry `Devices:device-tree:pci:mac-io:i2c:deq` with an `i2c-address` property;
- the entry `...:mac-io:i2c` with `AAPL,driver-name` naming an I2C driver it can open (and optionally
  `AAPL,i2c-port-select`);
- GPIO nodes marked with `audio-gpio` / `audio-gpio-active-state` (`headphone-mute`, `amp-mute`,
  `audio-hw-reset`).

This machine's tree instead has `codec@6a` under `i2c/i2c-bus`, `compatible` = `tas3004`, and no `audio-gpio`
properties. Missing entries could be added to the Name Registry by an extension, which holding Shift at
startup would disable. Whether OS 9 has an I2C driver for this controller is not known yet.

## What OS 9 actually lists (Sound Tree, 2026-12-13)

- `i2s-a` has both things `I2SAudioPlugin` needs: `AAPL,address` (I2S, output DMA, input DMA) and `driver-ist`
  (three interrupt set members).
- The `mac-io` `i2c` node has **no** `AAPL,driver-name` or `driver-ref`: no Apple I2C driver is loaded for it,
  so `SnapperPlugin` could not open one.
- No `deq` entry, no `audio-gpio` properties, and the `sound` node has no `sound-objects`.

Conclusion: Apple's route needs an I2C driver and a hand-built description of the hardware, with the boot hang
still unexplained. An own Sound Manager output component needs none of that.
