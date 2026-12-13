# Mac OS 9 sound for the iBook G4 (mid 2005)

Work in progress: a test tone plays on the speakers; there is no sound driver yet. Written with the help of AI (Claude).

The 12" iBook G4 (PowerBook6,7) has a TAS3004 codec that Mac OS 9 does not drive, so the Sound control
panel lists no output device.

- `tonetest/`: plays a tone straight through the hardware.
- `regdump/`: saves what OS 9 knows about the audio hardware.
- `docs/DRIVER-ANALYSIS.md`: what Apple's sound plugins expect.
- `docs/TECHNICAL.md`: what is known about the hardware and what was tried.

GitHub Actions builds with [Retro68](https://github.com/autc04/Retro68).
