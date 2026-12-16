# StreamSend

A tiny VST3 effect for Windows that lets your friends hear your DAW in a **Discord Go Live window share**, while you keep monitoring through **ASIO** at full low latency.

## The problem

Discord's window share grabs the audio of the app that owns the window. But a DAW running on ASIO talks straight to your audio interface and skips the Windows mixer, so as far as Discord is concerned your DAW is silent.

## What StreamSend does

Put it on your master bus. It:

- **passes your audio straight through** to the DAW output, so ASIO monitoring is untouched and adds zero latency, and
- **plays a copy through Windows (WASAPI)** from inside the DAW, so Discord sees the DAW making sound and streams it with the window.

```
                         ┌──► DAW output ──► ASIO interface ──► your headphones   (0 ms added)
master bus ─► StreamSend ┤
                         └──► Windows audio (from the DAW process) ──► Discord Go Live ──► friends
```

It's 19 KB with no dependencies, written against the VST3 and WASAPI ABIs directly (no Steinberg SDK, no Windows SDK, no C runtime).

## Install

1. Download `StreamSend-win64.zip` from the [Actions](../../actions) tab (latest build → Artifacts) or from Releases.
2. Copy the `StreamSend.vst3` folder into `C:\Program Files\Common Files\VST3\`.
3. Rescan plugins in your DAW. It's listed under vendor **StreamSend** (Fx / Tools).

## Use with Discord Go Live

1. Put **StreamSend** last on your master bus.
2. In Discord, **Go Live → pick your DAW window** with sound turned on. You don't need to change anything in your Discord voice settings.
3. Choose where the copy plays with **Send To Device**:
   - **Auto**: plays to VB-CABLE if it's installed (you don't hear it twice), otherwise to the Windows default output.
   - **Windows default output**: follows the default automatically, even if you change it while playing. This is the safest choice for Discord capture. If that device is the one you're listening on, you'll hear the audio twice, so set your Windows default output to something you aren't listening to.
   - Or pick any specific output device.

If your friends hear nothing with Auto, switch to **Windows default output**.

## Parameters

StreamSend has no custom window, so use your DAW's generic parameter view (in REAPER, click **UI**).

| Parameter | What it does |
|---|---|
| Send To Device | Where the Discord copy is played (see above) |
| Send Level | Level of the copy, −∞ to +6 dB (0 dB default). Doesn't affect your monitoring |
| Local Monitor (ASIO) | **On**: you hear the track as normal. **Off**: muted for you, friends still hear it |
| Send On | Mutes or unmutes the copy |
| Status | Read-only: *Idle*, *Starting*, *Sending*, *Device not found*, *Device error - retrying* |

## Behaviour notes

- **Latency to Discord** is about 20–40 ms plus whatever Discord adds. Your ASIO path isn't affected.
- **Clock drift** between the DAW and the Windows device is corrected smoothly by nudging the playback speed by at most 0.5%, with no dropped chunks or clicks.
- **Sample rate**: it sends 32-bit float stereo at the project rate, and Windows resamples to whatever the device runs at.
- **Device unplugged**: it retries every second and reconnects by name when the device comes back.
- **Silence guard**: NaN/inf and extreme overs are muted, never sent.
- The device list is read when the plugin loads, so to see newly connected devices, re-add the plugin or reload the project.

## Build from source

On Linux, macOS or WSL with clang, lld and llvm (`llvm-dlltool`):

```sh
./build.sh      # -> build/StreamSend.vst3/Contents/x86_64-win/StreamSend.vst3
```

Builds are reproducible (`/Brepro`). CI builds every push and attaches a zip to `v*` tags.

Single source file: `src/streamsend.cpp`. Interface IDs and struct layouts follow Steinberg's `vst3_pluginterfaces` and are checked with `static_assert`s at compile time.

## Troubleshooting

- **The DAW doesn't list it**: check the path is exactly `...\VST3\StreamSend.vst3\Contents\x86_64-win\StreamSend.vst3`, then force a full rescan.
- **Status says "Device error"**: some ASIO drivers lock the interface exclusively. Send to a different device (VB-CABLE or another output) instead of the one your ASIO driver is using.
- **Friends hear nothing but Status says Sending**: make sure *Sound* is turned on in Go Live and you're sharing the DAW window itself. If you're sharing another app, share your entire screen instead.
- **Debug log**: run [DebugView](https://learn.microsoft.com/sysinternals/downloads/debugview) and look for `[StreamSend]` lines.
