# TRI-VIEW Foveated Rendering for RE2, RE4 and RE7 VR

A fork of [REFramework](https://github.com/praydog/REFramework), based on Talemann's RE4VR build, that adds a new VR rendering mode for **Resident Evil 2**, **Resident Evil 4** and **Resident Evil 7**: **TRI-VIEW Foveated Rendering**.

> [!IMPORTANT]
> This fork works **only with OpenVR (SteamVR)**. OpenXR is not supported.

---

## Why this fork

This started as a personal project. I wanted to play RE2, RE4 and RE7 on PS VR2 as well as possible:

- at SteamVR's recommended resolution for PS VR2 (3400×3468)
- at a steady 90 fps
- with as few compromises as possible
- with no shadows, bushes or objects that show up in only one eye, and no brightness difference between the eyes
- with as few visual artifacts as possible. Some are still visible when you look at your arms up close with the foveated rendering set to Fixed.
- with a clean interface

To get there, I added a new rendering mode. It is the only rendering mode in this fork.

### What is TRI-VIEW?

TRI-VIEW is like **quad views** foveated rendering, but it uses **3 views instead of 4**:

- **One wide view, shared by both eyes:** the area outside the middle, drawn at lower quality.
- **Two small sharp views, one per eye:** the area you look at, drawn at full quality.

Drawing one view fewer saves both CPU and GPU time. If your PC has power to spare, you can also choose [4 views](#3-views-or-4-views). The sharp area can stay in the middle of the lens (**Fixed foveated rendering**) or follow your eyes (**eye-tracked foveated rendering**).

### A word of warning

This was meant to stay personal, so the whole project is heavily tuned for **my setup**:

- Headset: PS VR2
- CPU: Ryzen 7 7800X3D
- GPU: Radeon RX 7900 XTX

Some of the default options may perform worse on other hardware, or even stop the rendering mode from working. I honestly don't know, because I could only test it on my own PC. I'm publishing it anyway because it may still be useful to someone.

### How it was made

I have decent programming basics, but I always stayed away from anything with a GUI (apart from a 2D game I started decades ago and will never finish, and a few other small things). **All the code was written by Claude (Anthropic's AI).** My part was:

- coming up with the new rendering mode
- running thousands of tests
- collecting the dumps and logs Claude needed

Claude is great at writing code, but much less good at solving problems or coming up with new ideas unless you point it the right way.

---

## Features

- **TRI-VIEW Foveated Rendering:** fixed, or following your eyes with eye tracking.
- **Optional 4-view mode:** a wide view for each eye, for those who have power to spare (see [3 views or 4 views](#3-views-or-4-views)).
- **Both eyes see the same image:** no more shadows, leaves, bushes or other objects that show up in only one eye, and no more brightness difference between the two eyes.
- **A new anti-aliasing:** a supersampling TAA made for VR, for both the sharp area and the area around it.
- **Automatic GPU relief:** when the GPU needs more than a frame time you choose, the anti-aliasing is lowered a little, step by step, and goes back up when there is room again.
- **Steady image:** fixes for flickering outlines, flickering lights, menu ghosting and trails behind the HUD.
- **RE7 main menu fix:** look down to see the tape recorder and pick options, DLCs and extras comfortably. When you select something, the tiny booklet on your right grows and moves in front of your eyes.
- **RE4 crafting menu:** the distance of the 3D item shown in front of your eyes is adjustable from the mod menu.
- **Shaders built into the DLL:** no waiting for shaders to compile on the first start.
- Lots of smaller fixes.

---

## Requirements

- **Windows**, or **Linux** with Proton (see [Linux / Proton](#linux--proton)).
- **SteamVR**, with any headset that works in SteamVR.
- **DirectX 12 version of the game.** For RE2 and RE7 that is the current Steam version, not the older DirectX 11 ("non-RT") version.
- The VR gameplay mod for your game (see step 1 below).

Tested only on PS VR2 with an AMD RX 7900 XTX. Other headsets and GPUs (NVIDIA included) should work, but they have not been tested.

---

## Installation

> [!IMPORTANT]
> **Playing RE2? Get [RE2VR Embraced Triview](https://www.nexusmods.com/residentevil22019/mods/3406).** It is the RE2VR Embraced gameplay mod with TRI-VIEW already built in: one download, nothing else to install. Embraced is based on RE2VR Mod Reloaded, but it is newer, with fixes and new features.

1. **Install the VR gameplay overhaul mod for your game first:**
   - **RE2 (recommended): [RE2VR Embraced Triview](https://www.nexusmods.com/residentevil22019/mods/3406)** by Strathean. **This single download already includes everything:** TRI-VIEW and the RE2VR Embraced gameplay mod. Follow the installation steps on its page and skip the steps below.
   - RE2 (alternative, the older gameplay mod): First unzip [**VR.zip**](https://github.com/praydog/REFramework-nightly/releases/download/nightly-01451-22c713cef9372b918c08d3c0550fcec0ea6714e4/VR.zip) and copy reframework folder next to the re2.exe then install [**RE2VR Mod Reloaded**](https://www.nexusmods.com/residentevil22019/mods/2483)
   - RE4: [**RE4VR**](https://talemann-vr.com/RE4/) by Talemann
   - RE7: [**RE7VR Reloaded**](https://www.nexusmods.com/residentevil7/mods/309) 

2. **Back up the original files.** Go to the game folder (the one with the Resident Evil `.exe`) and rename these files if there are any, so you can restore them if something goes wrong:
   - `dinput8.dll` → `dinput8.dll.orig`
   - `openvr_api.dll` → `openvr_api.dll.orig`
   - `openxr_loader.dll` → `openxr_loader.dll.orig`

3. **Download TRI-VIEW** for your Resident Evil game from the [Releases](https://github.com/Ps3itaTeam/Tri-View-Foveated-Rendering/releases) page.

4. **Unzip it** and copy `dinput8.dll` and `openvr_api.dll` into the game folder, next to the `.exe`.

5. **Start the game** and open the mod menu (see below). TRI-VIEW is under **RENDERING → TRI-VIEW FOVEATED RENDERING**.

> [!NOTE]
> On the **first start**, the mod resets REFramework's settings (`re2_fw_config.txt`) to its own defaults. This happens only once. After that, your changes are kept. In RE4, only the values on the MOD OPTIONS page are reset. Your RE4VR data (holsters, offsets and so on) is not touched.

### Uninstall

Delete the two TRI-VIEW files and rename the `.orig` files back to their original names.

---

## Compatibility with the gameplay mods

- **RE4VR (Talemann):** TRI-VIEW is a fork of Talemann's REFramework, so RE4VR works without any limitation.
- **RE7VR Reloaded:** it comes with its own settings plugin that overwrites REFramework's configuration file at every start. That sets DLSS, which crashes the game on this build. TRI-VIEW recognizes the plugin and stops it from changing the configuration, and keeps all of the mod's other features working.
- **RE2VR Embraced (recommended for RE2):** download [**RE2VR Embraced Triview**](https://www.nexusmods.com/residentevil22019/mods/3406), which already includes both Embraced and TRI-VIEW. Don't copy the TRI-VIEW files from this repository over it: they don't contain Embraced's changes.
- **RE2VR Mod Reloaded:** You just need to unzip VR.zip first and then copy the reframework folder next to re2.exe, and it should just work.

---

## Opening the mod menu

Press **left trigger + the button below** at the same time to open or close the menu:

| Controller | Button |
|---|---|
| PS VR2 Sense | left Triangle |
| Meta / Oculus Touch (Quest, Rift S) | Y |
| Valve Index | left B |
| HTC Vive wands | left Menu button |
| Steam Frame | right Y |

On the keyboard, **Insert** always opens and closes the menu. If you changed your controller bindings in SteamVR, the buttons may be different.

---

## Eye tracking

TRI-VIEW reads your gaze through SteamVR. It works with **any headset whose driver passes eye tracking to SteamVR**. If no gaze is available, it falls back to Fixed foveated rendering by itself.

How to get eye tracking into SteamVR:

| Headset | What you need |
|---|---|
| **PS VR2** | [PlayStation VR2 Toolkit](https://github.com/BnuuySolutions/PSVR2Toolkit) (Sony's PC app has no eye tracking) |
| **Steam Frame** | Turn on eye tracking in the headset, and enable *Share eye tracking data to other apps on this PC* in Steam Link |
| **Quest Pro, Galaxy XR, Vive Focus Vision** | Enable eye tracking sharing in Steam Link, or use Virtual Desktop |
| **Varjo** | Varjo-EyeTracker-SteamVR |
| **Other headsets** | Check whether their software, or Virtual Desktop, sends eye tracking to SteamVR |

Notes:
- Use an up-to-date SteamVR.
- OpenComposite and xrizer may block eye tracking.

---

## Configuration

The mod comes already configured. Depending on your headset and PC, try these options **before** lowering the resolution in SteamVR. All of them are under **RENDERING → TRI-VIEW FOVEATED RENDERING**. Hover over an option to see what it does.

### Main options

| Option | Default | What to do |
|---|---|---|
| **Sharp area position** | Fixed | Choose **Follows your eyes (eye tracking)** if your headset has eye tracking (see [Eye tracking](#eye-tracking)). |
| **Number of views** | 3 views | **4 views** is more exact next to your arms and weapon, but heavier (see [3 views or 4 views](#3-views-or-4-views)). |
| **Sharp area size** | 0.28 | How much of the view is sharp (0.20–0.60). **Lower = faster**, but the image gets softer sooner away from the middle. With eye tracking you can usually go smaller than in Fixed mode. |
| **Sharp area upscaling** | 1.0 | 1.0 draws the sharp area at full resolution (best image). **Higher = faster but softer**, up to 1.6. |
| **Sharp area anti-aliasing** | 2x | **1x** is lighter, and a little softer when you move. |
| **Outside area anti-aliasing** | Sharp (2x) | **Light** is a good balance. **Lightest** is the cheapest and softest. |
| **Lower the anti-aliasing when the GPU can't keep up** | On, 95% | When the GPU needs more than this share of each frame's time, the anti-aliasing is lowered step by step, then goes back up. The share follows your headset's refresh rate by itself; the slider also shows the milliseconds (10.6 ms at 90 Hz, 7.9 ms at 120 Hz). **Lower** = steps in sooner (smoother, softer); **higher** = later (sharper, may stutter). |

> [!IMPORTANT]
> **After changing "Sharp area size", wait 10–15 seconds before judging the result.** Whether you raise or lower it, the FPS drops right after the change. This is normal: the game needs a few seconds to settle, then it gradually runs smoothly again.

### 3 views or 4 views

**Number of views** decides how the image outside the sharp area is made. The sharp area is the same with both.

| | 3 views (default) | 4 views |
|---|---|---|
| **How it works** | The game draws the wide view once, and the mod fits it to each eye. | The game draws a wide view for each eye. |
| **Good** | The fastest. | Next to your arms, hands and weapon you see the real scene, with the right depth. Nothing has to be filled in. |
| **Not so good** | Next to your arms, hands and weapon a thin strip is missing from the shared view, so the mod fills it in. | More work for the CPU and the GPU, and more video memory. |

Start with 3 views. If you try 4 views and the FPS drop, go back to 3 views or make the sharp area smaller. After changing it, wait 10–15 seconds before judging the result.

In RE2 and RE7, 4 views need the game's **ray tracing** turned off. With ray tracing on, the mod keeps using 3 views and says so in the menu.

### Using Fixed mode? Make the sharp area bigger

In **Fixed** mode the sharp area stays in the middle and does not follow your eyes, so when you look to the side you can notice the less sharp image around it. A bigger sharp area hides it.

1. **Raise "Sharp area size" as much as you can.** Go up a little at a time while you play.
2. **If the FPS start to drop,** lower it a little, until you are back at your target FPS (for example 90).
3. **If the sharp area is now too small** and you clearly notice the less sharp image around it, raise the size again until you don't notice it, or only a little. To get back to your target FPS, do one of these instead:
   - lower the resolution a little in SteamVR, or
   - raise **"Sharp area upscaling"** a little at a time, until you reach your target FPS.

With eye tracking this is usually not needed: the sharp area is always where you look.

### Advanced Options

Most of these are tuned for my setup. If something looks wrong or runs badly on your hardware, try these first:

| Option | Try this if… |
|---|---|
| **Steadiness (higher = calmer, slower to react)** | This SuperTAA slider ranges from **1 to 16** (default **1.950**). **Lower** it to reduce ghosting and trails while moving; the image may shimmer or flicker more. **Raise** it to reduce shimmer and temporal aliasing by keeping more history; the image can leave stronger trails and take longer to react to changes. It is a trade-off, so no setting removes both artifacts completely. |
| **Faster image output to the headset** | Wrong colors or a black image in the headset → turn it **off**. |
| **Faster frame start for the mods** | Stutters or problems with other mods → turn it **off**. |
| **Small game window (faster)** | You record or stream the PC window → turn it **off**. |
| **Show the left eye in the desktop window** | You don't need the image on the PC screen → turn it **off** to save a little GPU time. |
| **Even out light and fog with the rest of the image** | Something flickers in the sharp area → raise the *smoothness*, or turn it off. |
| **Eye tracking offset / smoothing / dead zone** | With eye tracking, the sharp area is not exactly where you look, or it moves too much. |

**Sync Mode** (in the VR settings) is set to **Early**. If you get stutters, try **Late**.

The **Status** line at the bottom of the page tells you whether TRI-VIEW is running. If it cannot start, a message says why.

### How much FPS can you gain?

> [!NOTE]
> **The FPS numbers below are only theoretical. They have not been verified:** TRI-VIEW and the old multipass rendering have never been measured side by side. They are estimated for RE4 on my PC (RX 7900 XTX, Ryzen 7 7800X3D, PS VR2 at 3400×3468). Your results will change with the game, your hardware and your settings.

With the default sharp area size (0.28) and 3 views, the game draws about **85% fewer pixels** than at full resolution, while the sharp area stays at full resolution.

| Compared to the old multipass rendering at… | Pixels drawn | Theoretical FPS gain, when the GPU is the limit |
|---|---|---|
| **Native resolution** | about 85% fewer | about 100–150% |
| **FSR/DLSS Quality** | about 66% fewer | about 40–50% |
| **FSR/DLSS Performance** | about 40% fewer | about 0–10%, but a much sharper image where you look |

- If the **CPU** is the limit, the gain can be small or none: TRI-VIEW prepares 3 views instead of 2 (see [CPU limited?](#cpu-limited)).
- Your headset caps the FPS at its refresh rate, so you may simply go from 45 FPS with reprojection to a steady 90.

### CPU limited?

In some cases you can be limited by the **CPU** rather than the GPU, especially in **RE4** with a less powerful CPU. RE4 VR is heavy on the CPU, and scenes with many enemies are the worst. On a Ryzen 7 7800X3D there is still CPU time to spare.

- **How to tell:** the frame rate drops while the GPU is not fully used.
- **What doesn't help:** the options that save GPU time (sharp area size, upscaling, anti-aliasing, the automatic GPU relief) help little or not at all in that case.
- **What can help:**
  - Keep **Faster frame start for the mods** and **Skip a double interface update** on (the default).
  - Lower the game's own CPU-heavy graphics settings.
  - If nothing else works, lower the refresh rate of the headset (for example 120 → 90 Hz).

---

## Linux / Proton

Copy the files as described above, then add this to the game's launch options in Steam:

```
WINEDLLOVERRIDES="dinput8.dll=n,b" %command%
```

PS VR2 on Linux needs **Ignition**, from the same developers as PlayStation VR2 Toolkit. See their [Linux support](https://github.com/BnuuySolutions/PSVR2Toolkit/wiki/Linux-support) page.

---

## Known issues

- In **Fixed** mode, some artifacts are visible when you look at your arms up close.
- Tested only on PS VR2 with an AMD RX 7900 XTX. Other setups may need the changes described in [Configuration](#configuration).
- In heavy scenes, especially in RE4 with many enemies, a slower CPU can limit the frame rate (see [CPU limited?](#cpu-limited)).

---

## Credits

Heartfelt thanks to:

- **[praydog](https://github.com/praydog)** and all the **REFramework contributors**, for REFramework and its VR support, without which none of this would exist.
- **[cursey](https://github.com/cursey)**, for Kanan and kananlib, which REFramework is built on.
- **PureDark**, for his work on REFramework's VR (his fork, with AFW and the upscaler integration, is the base of Talemann's RE4VR build).
- **Talemann**, for the RE4VR mod, the mod menu GUI and all the work he did on REFramework, which this fork is built on.
- **Andyalpa**, for the **RE2VR Mod Reloaded** and **RE7VR Reloaded** gameplay mods.
- **Bnuuy Solutions**, for PlayStation VR2 Toolkit, which brings PS VR2 eye tracking to SteamVR.
- **Claude (Anthropic)**, which wrote the code of this fork.

Third-party code used by this fork:

- **AMD FidelityFX CAS** (MIT): the sharpening idea.
- **SMAA** by Jorge Jimenez et al. (MIT).
- **Dear ImGui**, **OpenVR** (Valve), **OpenXR SDK** (Khronos), **spdlog**, **nlohmann/json**, **sol2**, **Lua**, **glm**, **safetyhook**, **MinHook**, **DirectX-Headers** and **DirectXTK12** (Microsoft), and the other libraries that come with REFramework.

---

## License

Released under the MIT License, like REFramework. See [LICENSE](LICENSE).
