# Mac OS 9 sound for the iBook G4 (mid 2005)

The 12" iBook G4 (PowerBook6,7) has a TAS3004 codec that Mac OS 9 does not drive, so the Sound control panel
lists no output device. **iBook Sound** is an extension that adds one: "iBook Speakers", with volume, mute and
switching to headphones. Written with the help of AI (Claude).

Status: beta. Playback through the speakers works on the machine it was written for. No sound input.

## Install

Expand `iBookSound.bin` with StuffIt Expander, drag **iBook Sound** to System Folder > Extensions and restart.
Then choose "iBook Speakers" in the Sound control panel. If the Mac does not start, hold **Shift** to leave
extensions off and remove the file.

## Source

- `extension/`: the driver, a Component Manager file with one `sdev` component.
- `check/`: SoundCheck, which loads the extension from an application before it goes into Extensions.
- `stage1/`, `tonetest/`, `regdump/`: the programs used to work out the hardware.
- `docs/`: what is known about the hardware and Apple's sound plugins.

GitHub Actions builds with [Retro68](https://github.com/autc04/Retro68).
