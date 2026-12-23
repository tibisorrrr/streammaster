# StreamMaster

Put it last on the master channel. It masters your beat (leveler, 3-band punch and compression, glue,
soft clipper, tone, width, limiter) and measures loudness the way YouTube does (LUFS, ITU-R BS.1770).
You pick a target and it reaches it automatically.

YouTube plays everything at about -14 LUFS. Louder tracks are turned DOWN, quieter ones are left alone.
So a master at -10 LUFS gets turned down by 4 dB at most.

| Target | YouTube turns it down by |
|---|---|
| -14 LUFS | 0 dB |
| -12 LUFS | 2 dB |
| -10 LUFS | 4 dB (the loudest setting that stays within 4 dB) |

## Use
1. Last plugin on the master. Pick a TARGET (default -10).
2. Play the beat from the start. In Auto mode the gain moves toward the target (about 10 to 30 seconds).
3. When INTEGRATED matches the target, set MODE to Hold. The gain stays where it is.
4. Before every new beat press RESTART METER and RESET AUTO GAIN, or just play it from the beginning.

The ceiling keeps true peaks under the CEILING setting (default -1 dBTP). If the limiter bar goes red the target is
too loud for that beat: lower the target or the Clip knob.

## What was tested
Loudness readings and the auto gain were checked with offline tests (a 1 kHz tone reads exactly its level, silence and quiet parts are gated out,
true peak detection, and a full closed loop on a synthetic trap loop landing within 0.2 dB of the target).
The plugin window and the Windows build have not been tried by the author.
A plugin cannot fix a bad mix. It can only master what you give it.
