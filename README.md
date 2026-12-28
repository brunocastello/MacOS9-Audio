# Mac OS 9 sound for the iBook G4 (mid 2005)

> [!CAUTION]
> ### 🤖 AI-Generated Code Ahead
> **This entire repository was crafted with the help of AI.**
>
> If you are allergic to neural networks, synthesized functions, or autocomplete on steroids, **this repository is not for you**.
> You are kindly invited to close this page and write your code line-by-line in `ed` or `vim`. Everyone else, enjoy!

The 12" iBook G4 (PowerBook6,7) has a TAS3004 codec that Mac OS 9 does not drive, so the Sound control panel
lists no output device. The **Sound Support** extension adds one:

- system, alert, video and program sound through the speakers
- volume, mute and balance
- switching to headphones when they are plugged in
- the volume survives sleep (with [Sleep Support](https://github.com/brunocastello/MacOS9-Sleep))

Output only: no microphone or line input.

Download and installation: see [Releases](https://github.com/brunocastello/MacOS9-Audio/releases).
Tested only on one iBook G4 with Mac OS 9.2.2.

Sources are in `extension/` and `common/`; `check/` is SoundCheck, a stress test. GitHub Actions builds them with
[Retro68](https://github.com/autc04/Retro68). `tonetest/`, `regdump/` and `stage1/` are the programs used to work
out the hardware, described in `docs/`.

## Thanks

The hardware was worked out with the help of the Linux sound drivers for these machines, and the shape of a
Sound Manager output component with that of [Basilisk II](https://github.com/kanjitalk755/macemu); the code
here is written from scratch.

## Licence

MIT, see [LICENSE](LICENSE). Apple's Universal Interfaces, fetched by the build, are under Apple's own
licence.
