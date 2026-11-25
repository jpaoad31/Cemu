# jpaoad31/Cemu fork notes (branch `wii-fit-u`)

This fork supports the Wii Fit U decomp (`~/github/jpaoad31/wii-fit-u`) on macOS
(Apple Silicon, Metal). Changes go here as the decomp needs them.

## Done

One commit per fix, so upstream candidates can be offered separately.
Committed (on `wii-fit-u`, newest last): the memory range and the Balance Board (08026ec), H264 (0ff9865),
the graphic-pack code overlay (ecbd4a0), `--dump-nus` (88006ec), the WUA conversion error (3cca1e1),
the macOS camera (40e4ce9), Stop emulation and the shutdown fixes (1428abd).
General upstream bugs found during the Wii BT Bridge work, one commit each (reference fixes
for issues, not PRs): the Wiimote GUI code compiled out since the wxWidgets split (73a7ed8), the Input settings window
not resizable / not growing with its panel (a1e935b), XMLConfigParser ignoring 8/16-bit integers so the DSU port never
loads (9aee914), Wii Remotes swapping indices when they reconnect in a different order (b1ef6f4). Found during the
Wii Remote speaker work: AXIsValidDevice checking AX_DEV_TV twice, so the Wii Remote device was always rejected (855d224). From testing a real Wii Remote: Input settings crashing when a page had shown a Wii Remote panel
before (hidden panels of another type refreshed with the current controller, 9a49cbe). The Wiimote reader and writer threads racing on a
device pointer when a device drops out (9ea9be7).

- **`SYSTEM_LIBS` memory range** (0x01000000-0x017FFFFF, readable). Wii Fit U reads past its
  two-entry pointing-device table (`jet::ui::UICore::Read`) into 0x011004xx. That range is mapped
  on hardware and unmapped in Cemu, so it crashed with a bus error just after boot.
- **Emulated Balance Board:** see `BALANCE_BOARD.md`. The `padscore` WBC/BLC functions, data
  format 12, the controller type, the settings panel, and the mouse fallback for the centre of
  balance.
- **H264, multi-slice pictures** (`H264Dec.cpp`): a decode unit now runs through every slice of a
  picture, not just the first. Wii Fit U's videos (all 80 in `content/movie/`) use 3 slices per
  picture; Cemu assumed one, so libavc got part-pictures: green, concealed middles (0x26e) and bogus
  new pictures (0x462). Upstream has the same code.
- **H264, decode errors** (`H264DecBackendAVC.cpp`, `H264DecInternal.h`): a failed frame completes
  without output and `Execute` returns `BAD_STREAM`, so the game's own resync runs. The game used to
  hang briefly and show an untouched buffer. The log line now gives libavc's error code.
- **Graphic-pack `code/` overlay** (`CafeSystem.cpp`, `GraphicPack2.*`): a pack's `code/Step.rpx` now
  really replaces the RPX. Stock Cemu read the executable before registering pack files, and had a
  leading slash in the redirect path. Upstream has the same bug.
- **`--dump-nus <folder> -o <out>`:** decrypts a NUS title with Cemu's own code and the title's ticket.
  It skips linked FST entries (an update's FST lists the base's unchanged files).
- **Title Manager:** a failed WUA conversion shows an error instead of closing silently. The cause of
  the v81 conversion failure is still unknown.
- ~~Known, minor: Cemu could crash (signal 11) on exit after a game ran~~: the Metal layer bug, fixed with Stop emulation.
- **Camera on macOS** (uncommitted until tested): the GamePad camera shows the Mac's camera.
  - `camera.cpp`: structures per WUT's camera.h. Stream info is height at +4, width at +8 (Cemu had
    them swapped). The decode-done event passes surface/handle/failed (Cemu passed the size as the
    handle). Frames arrive at the requested rate (fps 1 = 30, 0 = 15) and are written into the
    submitted surface as NV12, 640x480, pitch 768 (Wii Fit U: 0x87000-byte surfaces, UV at
    +0x5A000). Black when there's no frame yet, no permission or no backend.
  - `CameraBackend.h` + `CameraBackendMacOS.cpp` + `CameraCaptureMacOS.{h,mm}`: AVFoundation, the
    default video device, 640x480 preset (or medium), NV12 video range; center-crop to 4:3 and
    nearest-neighbour scale. `CameraBackendNull.cpp` for other platforms.
  - Permission: `NSCameraUsageDescription` in `MacOSXBundleInfo.plist.in`; asks on first CAMOpen,
    starts once granted, logs if denied.

- **Remote GamePad** (branch `remote-gamepad`, uncommitted until tested): new input API "RemoteGamePad": an iPhone app
  (`~/github/jpaoad31/wiiu-gamepad-remote`) sends GamePad buttons, sticks, touch and motion over UDP 26770. See `REMOTE_GAMEPAD.md`.

- **Stop emulation** (1428abd): File -> "Stop emulation" (Cmd+.) in release builds (was debug-only, "unfinished -
  crashes after repeated use"). Stop -> relaunch in one session now works; what was missing in the shutdown:
  - Metal layer ownership (`MetalLayer.mm`, `MetalLayerHandle`): the handle released a layer it didn't own (copyable
    class, temporary destructor) and never removed its view, so AppKit later drew a freed layer: the crash after
    stopping, and the crash on quitting after a game ran. Now retained, move-only, view removed on the main thread.
  - Sys area (`coreinit_MEM.cpp`): a bump allocator never rewound, so each launch leaked ~8 MB and the 4th ran out.
    Rewound to the post-startup mark at ShutdownTitle; cached pointers into it cleared (Latte CP index array,
    placeholder font, nn_uds workspace).
  - AArch64 recompiler (`PPCRecompiler.cpp`): the instance data was re-reserved per title, but the AArch64 enter stub
    is generated once with its address baked in, so later titles' code used the freed range. Now reserved once.
  - Metal pipeline cache: async compile threads and cache loader/writer threads were detached and outlived the
    renderer; now stopped and joined in `MetalRenderer::Shutdown` (after waiting for the GPU), pending requests
    dropped; uninitialised members fixed.
  - Shader compile queues (Metal and Vulkan): queued jobs and semaphore counts survived StopThreads, so the next
    title's threads compiled freed shaders. Queue/semaphore cleared on stop; shaders unqueue themselves on delete.
  - Latte (`LatteThread.cpp`): the decoded-index cache and in-flight texture readbacks held the old renderer's
    objects; released/finished before the renderer shuts down.
  - Graphic packs (`GraphicPack2*.cpp`, `rpl.cpp`): packs were never deactivated and their module list kept freed
    modules, so a relaunch didn't re-apply patches; now deactivated at title end, module unloads notified, code caves
    released.
  - Test hook: `--test-stop-cycle CYCLES,SECONDS[,quit]` (launch with -g, stop after SECONDS, relaunch, CYCLES
    times, then quit; `,quit` quits with the game running on the last cycle). For automated regression runs.
- **Texture cache: no reuse across linear/tiled layouts:** saved as `~/temp/cemu-patches/texcache-tilemode-match.patch`
  (applies on 47cfc00), **not applied**: a real bug, but not the Wii Fit U snapshot cause. Neither the view lookup cache
  (its own "todo - add tileMode param") nor CanTextureBeRepresentedAsView compares tile modes, so a linear texture can
  be served by an older tiled texture with the same address/size/pitch/format (256x256 RGBA8: pitch 256 both ways).
  The patch adds TM_IsLinear (LatteReg.h), an optional tileMode filter on lookup/lookupWithColorOrDepthType
  (LatteTextureView), passes it from the sampler binding (LatteTextureLegacy) and stops CreateMapping reusing across
  a linear/tiled change. Upstream has the same code.
- **CPU access to GPU-rendered tiled textures** (committed; `GX2_Misc.cpp` GX2Invalidate, `LatteAsyncCommands.{h,cpp}`
  ASYNC_CMD_CPU_READBACK, `LatteTexture.h` lastCpuReadbackDynamicUpdate). Cemu mirrors render targets back to RAM
  only when linear (and a few tiny tiled ones), so a game that edits a tiled render target on the CPU works on stale
  RAM. Wii Fit U renders Mii icons (RPSysMiiIcon::MakeTexture: InitializeRenderTarget type 1, RGBA8, default tile
  mode = tiled) and thresholds their alpha in place on the CPU (BinarizationAlpha: GX2Invalidate 0x72 =
  CPU|texture|color|depth, GetImageBuffer, threshold, GX2Invalidate again); Cemu then reloaded the texture from that
  stale RAM: real scene colours scrambled into stripes and blocks, with cut-out alpha. Now GX2Invalidate with CPU +
  COLOR_BUFFER (not inside a display list) flushes, waits for the GPU and reads back any GPU-written tiled 8_8_8_8 2D
  texture at that address, once per GPU write (so the second call, after the CPU edit, doesn't undo it). CPU+TEXTURE
  only (0x42, after a CPU upload) is untouched.
- Note: Debug > Dump > Textures works (LatteTextureLoader_UpdateTextureSliceData), but only writes textures
  Cemu loads from memory after it's enabled: turn it on before entering a screen, not on it.
- **Metal: compressed <-> uncompressed copies via a buffer:** saved as `~/temp/cemu-patches/metal-block-copy-via-buffer.patch`
  (applies on 83e8415), **not applied**. Metal's texture-to-texture blit needs matching pixel formats, so a copy between
  e.g. a UINT_R16_G16_B16_A16 render target and the BC1 texture aliasing it does nothing. The patch routes such copies
  (same bytes per block, native formats, 2D) through a buffer. A candidate for FFL's GPU-compressed Mii face textures
  (FFLiCompressorImpl<BC1/BC3> renders into a 0x11F colour buffer aliasing the BC texture), but in a boot test the path
  never ran, so it's unconfirmed.
- **GPU colour clears reset the texture's RAM change tracker** (uncommitted; `LatteRenderTarget.cpp`
  LatteRenderTarget_applyTextureColorClear). Binding a colour buffer for drawing calls LatteTexture_UpdateDataToLatest,
  which reloads the texture from RAM if RAM's hash changed. A GPU clear doesn't touch RAM or the hash, so a CPU write
  made before the clear (Wii Fit U's body test: the icon slot first held the photo, or an earlier icon's CPU alpha
  pass) was reloaded over the clear at the first draw, and the Mii landed on a stale background. On hardware the clear
  overwrites memory, so the earlier CPU write no longer counts. Found with the gated `[TextureReadback-CPU]`
  diagnostics (GX2_Misc.cpp skipped-in-display-list line, LatteAsyncCommands.cpp per-candidate lines; Texture
  readback logging only).
- **CPU readback of GPU copies into linear textures** (uncommitted until tested; `LatteAsyncCommands.cpp`
  _LatteAsyncCommands_cpuReadback). Wii Fit U's activity photos: RPStepPhotoAlbum::Photograph copies the TV colour
  buffer into a tiled 1280x720 RGBA8 texture (Renderer::CopyColorSurface, GX2CopySurface), AlbumSel::SetPhoto
  scales it into a **linear** 448x256 album texture (jet type 3 = LINEAR_ALIGNED, GX2UTCopySurfaceRect draw), and
  saving (album::SavePicture -> setAlbumTexture -> RPStepSaveDataMgr::convertTextureToJpeg) GX2CopySurface's that
  into a linear 448x256 temp, GX2DrawDone, GX2Invalidate 0x72, then JPEG-encodes the temp's RAM. Cemu does
  linear -> linear copies on the host only (LatteSurfaceCopy reads back only tiled -> linear) and the CPU readback
  skipped linear textures as "already mirrored", so the JPEG was made from stale RAM. Now GX2Invalidate CPU+colour
  also reads back GPU-written enableReadback (linear) textures, any format; candidates are written oldest GPU write
  first so an aliasing older texture can't overwrite the newest data.
- **Always expand all graphic packs** (committed; `GraphicPacksWindow2.*`, `GeneralSettings2.*`, `wxCemuConfig.*`): General settings checkbox, off by default; every folder in the graphic packs tree is expanded whenever the list is built (open, filter, reload).
- **ErrEula dialog can be confirmed** (committed; `erreula.cpp`, `WindowSystem.h`, `wxWindowSystem.cpp`): Wii Fit U's ErrorViewer only checks the buttons when `ErrEulaGetSelectButtonNumError` > 0, which Cemu didn't export (unsupported stub returned 0), so clicks were ignored; added it (plus no-op SetControllerRemo/IsSelectCursorActive/DrawTV/DrawDRC), fixed the inverted IsDecideSelectLeft/RightButtonError, GamePad/Wii Remote A (left/only) and B (right) via the ControllerInfo given to ErrEulaCalc, Enter/Space; labels skip MSBT tags, map PUA E000-E005 to (A)/(B)/(X)/(Y)/(L)/(R), fall back to OK; each AppearError logs the raw button text.
- **Real Balance Board** (committed, 8e3d2e3; tested in Wii Fit U with a real board through the bridge): see
  "Real board" in `BALANCE_BOARD.md`. The Wiimote provider (hidapi) recognises the board (HID name
  `Nintendo RVL-WBC`, extension ID 00 00 a4 20 04 02, the old constant 0x2A2C was wrong), initialises
  it like Dolphin (0x55/0x00 to 0xF0/0xFB), reads and CRC-checks its calibration (0x20..0x3F, 0x60),
  sets report 0x34 and parses load cells, temperature, battery and the A (power) button. Assigning a
  "Wiimote" controller to the Balance Board controller makes it the source: the game gets the raw
  values and the real calibration (WBC calibration waits for it; WPADControlBLC forwarded to 0xF1).
  The panel shows the source, live kg per sensor and battery. The emulated board is unchanged
  when no Wiimote controller is assigned.
- **Real Wii devices over IOBluetooth on macOS** (committed, 6822452; **doesn't work on current macOS**, kept for
  when Apple fixes it): macOS 27.2 can't pair the board (0x1f), so `src/input/api/Wiimote/darwin/IOBluetoothWiimote.{h,mm}`
  connects it directly (baseband, L2CAP PSM 0x11 + 0x13, no pairing), adapted from Dolphin's removed `IOdarwin.mm`
  (e9a11cdbfd). Scans only on the Balance Board panel's **Connect real Wii device** button: up to 60 s, ends at the
  first Nintendo RVL device connected, Cancel button, status line. hidapi skips devices IOBluetooth holds.
  `NSBluetoothAlwaysUsageDescription` added. Test tool `build/tools/wiimote_bt_test scan|connect <addr>`.
  See "Real board on macOS" in `BALANCE_BOARD.md`.
  Hardware test since then: doesn't work, macOS answers the Wii PIN with a fixed "0000".
- **Real Wii devices through the Wii BT Bridge** (committed, f4cd52f; tested with the Pico W bridge + Balance
  Board in Wii Fit U, and with the bridge repo's fake bridge): `src/input/api/Wiimote/bridge/WiiBridgeWiimote.{h,cpp}`,
  a portable UDP backend for [wii-bt-bridge](https://github.com/jpaoad31/wii-bt-bridge) (a Pico W on a USB
  network or a Pi does the Bluetooth, forwards raw reports). Settings `<Input><WiiBridge enabled host port/>`,
  Balance Board panel controls (enable + address, Scan with bridge, Stop, status), env override
  `CEMU_WII_BRIDGE=host[:port]`. Bridge devices are identified by Bluetooth address, so with b1ef6f4 they get
  their previous index back. See "Through the Wii BT Bridge" in `BALANCE_BOARD.md`.

- **Wii Remote speaker** (branch `wiimote-speaker`; committed before a test with a real remote): games' remote speaker
  sound plays on the real Wii Remote, through Cemu's audio, both, or nowhere.
  - AX remote output (`snd_core/ax_rmt.cpp`, `ax_voice.cpp`, `ax_mix.cpp`): `AXSetVoiceRmtOn`, `AXSetVoiceDeviceMix(AX_DEV_RMT)`
    (was rejected: `AXIsValidDevice` checked AX_DEV_TV twice), main-bus mix per remote, downsampled to 6 kHz (18 samples
    per 3 ms frame) into a ring read with `AXRmtGetSamplesLeft/GetSamples/AdvancePtr`. `AXSetVoiceRmtIIR(Coefs)` accepted,
    not applied. Test hook `CEMU_AX_RMT_TEST_TONE=<Hz>` (2 s on / 2 s off on every remote).
  - padscore (`padscore_speaker.cpp`): `WPADControlSpeaker` (off/on/mute/unmute/play/5, callback), `WPADIsSpeakerEnabled`,
    `WPADCanSendStreamData`, `WPADSendStreamData`, `WPADGet/SetSpeakerVolume` (default 89, the Wii's), `WENCGetEncodeData`;
    `WPADInfo.speaker`. The speaker per channel and the routing: `input/emulated/WiimoteSpeaker.*`; codec (Yamaha ADPCM,
    decoder from Dolphin, own encoder) and the report pacer: `input/emulated/WiimoteSpeakerCodec.*` + standalone test.
  - Real remote (`WiimoteControllerProvider`): Wii setup sequence (0x14, 0x19, 0xA20009, 0xA20001 config `00 00 d0 07 vol 0c 0e`,
    unmute; play = 0xA20008), a separate per-device queue in the writer thread, paced one report per 6.67 ms; re-setup when the
    remote reconnects. System audio: `audio/WiimoteSpeakerMixer.*`, added to the TV's 48 kHz mix in `ax_out.cpp`, never the GamePad's
    (on a Wii U the GamePad has its own audio stream). Jitter buffer: starts at 30 ms; Dolphin-style rate correction
    (at most 0.625% faster/slower) keeps it there without audible jumps; trimmed above 150 ms as a backstop.
  - Settings: real remotes: "Speaker" in the Wiimote controller settings (profile `<speaker_output>`, default the remote's
    own speaker only: a connected remote behaves like on a real Wii U with no setup); global
    `<Input><WiimoteSpeaker emulated="system|off" volume="100"/>` (no UI).
  - **For the input settings redo** (the user plans to rebuild Cemu's input settings UI): put the emulated-remote speaker
    output and the volume in the UI (today settings.xml only); possible extras: per-remote volume and left/right pan for
    system audio (as in Dolphin), and applying the game's remote filter (`AXSetVoiceRmtIIR`) for a tinny remote sound.
  - **Input settings rework, general findings** (2026-11-15, from testing a real Wii Remote through the bridge):
    - The "Controller" box looks like a setting but only picks which attached device new bindings come from (and which
      one Settings opens); it showed the first device on opening (now: the real device before the keyboard, a stopgap).
    - Mappings are one table per player (`EmulatedController::m_mappings`: each emulated button -> one controller's
      button), not per device, so several attached devices don't each have a mapping; the UI suggests they do.
    - Real Wii devices (Wiimote API: Wii Remotes, Balance Board) and the Remote GamePad are the real controller: they
      should get a fixed 1:1 mapping and no mapping UI, only device options (rumble, speaker output and volume,
      extensions, the bridge). The speaker choice lives in the per-controller Settings dialog, which is only enabled
      while that device is selected in the box: hard to find.
    - The bridge settings are global but were only on the Balance Board panel; now a shared panel on both (Wii Remote
      and Balance Board), which a rework could make a global "Wii devices" section.
  - Verified with Wii Fit U + the fake bridge + the test tone: the game's own NintendoWare code turned the speaker on and
    streamed through our WENC; the fake remote got the setup and 150 reports/s within bursts (longest gap 7.9 ms), decoded
    440 Hz at 27 dB SNR; system audio played 99.8% of the samples; reconnect re-setup works. Not verified: a real remote,
    a real game sound routed to the remotes (AX RMT voice mixing).
- **Resolution overlay** (uncommitted until tested; `LatteOverlay.{h,cpp}`, `LatteRenderTarget.cpp`, `CemuConfig.*`,
  `GeneralSettings2.*`): Options -> General settings -> Overlay -> "Resolution". Per screen: the colour buffer the
  game passed to GX2CopyColorBufferToScanBuffer (size, format; "(pack WxH)" when a graphic pack scales it) -> the
  size it's drawn at in each window, in pixels ("(pad window)" for the GamePad view window). E.g.
  `TV 1280x720 RGBA8 -> 2560x1440` / `GamePad 1280x720 RGBA8 -> 1708x960 (pad window)`. Shown in both windows' overlays.
- **What Wii Fit U renders** (v81, static read): `jet::draw::Renderer::Initialize` calls `AllocDisplayTarget` with
  two RendererRenderModeParams from .rodata 0x1009acb8: "__VT" (TV) **1280x720** and "_CRD" (GamePad) **1280x720**,
  both jet format 22 = RGBA8 (0x01a) colour + D32F (0x80e) depth. The TV gets a 720p scan buffer (GX2CalcTVSize with
  the mode table entry >= 1280x720) and GX2SetTVScale(1280, 720); the DRC gets an 854x480 scan buffer and
  GX2SetDRCScale(854, 480). `BeginFrame` copies both 1280x720 colour buffers with GX2CopyColorBufferToScanBuffer
  (target 1 = TV, 4 = DRC), so on hardware the GamePad image is downscaled to 854x480 by the scan-out copy. Cemu has
  no scan buffer: `LatteRenderTarget_copyToBackbuffer` draws the source texture straight into the window, so the
  GamePad view shows the full 1280x720 image, the same detail as the TV. Post effects (ShaderSupport) use 640x360,
  320x180, 160x90 and 80x45 buffers (R16F, RGBA8, R5G6B5); shadow map 512x512 (R16G16F + D32F).
- **Wii Fit U resolution pack** (`graphicPacks/WFU_Resolution/`, installed in the user's graphicPacks folder, not
  enabled): presets native/1.5x/2x/3x; scales the 1280x720 targets and the 1/2..1/16 post-effect buffers (exact and
  tiled-padded sizes: 640x368, 320x192, 160x96/192x96, 128x48) for render-target formats only, tiled only. Leaves
  Mii icons (256x256 and smaller), shadow maps, photos (linear, CPU-read), BC/R8/R8G8 textures and the odd minigame
  sizes native. Rules match by size, so it works with any Step.rpx. Generated by `genpack.py` next to it
  (`python3 genpack.py rules.txt`); the comments in rules.txt say where each size comes from. A scan of all textures
  in content/ found one file texture at a rule size and format (640x360 RGBA8, RPStepUnicycle), left out. A scaled texture can't be read back by the CPU (Cemu skips the readback),
  so a CPU-read 16:9 tiled target would go stale: none found statically (the GX2Invalidate CPU callers are the Mii/
  SAMU icons, the trampoline map and the JPEG paths).

- **Metal sampler cache collisions** (uncommitted until tested; `MetalSamplerCache.{h,cpp}`): the cache was keyed by a
  64-bit rotate-and-add hash of the sampler words with no equality check, and WORD0 bits 0-14 (CLAMP_X/Y/Z, XY filters)
  landed on the same hash bits as WORD1 bits 17-31 (MAX_LOD top bits, LOD_BIAS). E.g. CLAMP_LAST_TEXEL + MAX_LOD 10.0
  hashed equal to WRAP + MAX_LOD 14.0, so a clamped texture got a cached repeat sampler: Monita's face in Nintendo Land
  tiled sideways (Vulkan hashes every VkSamplerCreateInfo field, so it was fine). Now keyed by the exact
  WORD0/WORD1/WORD2 + Metal border colour. New samplers using HALF_BORDER / MIRROR_ONCE_HALF_BORDER /
  MIRROR_ONCE_BORDER (approximated as on Vulkan) are logged under the TextureCache log type. Upstream has the same bug.

- **Input bindings and settings rework** (branch `input-rework`, committed, not yet tested by hand; see
  `INPUT_REWORK.md`): Dolphin-style bindings, each emulated control maps to an expression over all of its
  devices (`Keyboard X | RemoteGamePad A`), so adding a device no longer steals buttons (the Remote GamePad
  takeover hack is gone). Profiles get `<bindings>`; old `<mappings>` still read and still written for older
  builds. Device list with state per controller tab, conflict warnings, Balance Board source line with a
  fallback to the emulated board when the assigned device is a Wii Remote or not connected (the Wii Fit U
  white-screen case). Binding fields with live state, Detect on any device (char hook + key-state snapshot,
  fixes stuck-key capture on macOS), Shift-click adds, right-click menu, Advanced expression editor, motion
  and touch indicators, remembered window size/position. macOS keys get names (were `key_N`).
  Test hooks `CEMU_TEST_INPUT_SETTINGS[_PAGE|_SHOT]`.
- **Explicit mouse input and presets** (branch `input-pointer`, committed, not yet tested by hand; see
  `INPUT_REWORK.md` "Mouse and pointer groups"): nothing reads the mouse implicitly any more. A **Mouse**
  device (API "Mouse") with per-window inputs (`TV `/`GamePad `/any: buttons, wheel, Cursor X/Y and half
  axes, Move) is a binding source like the keyboard. New binding groups: GamePad **Touch screen** and
  **Emulated tilt** (the old right-drag + wheel), Wii Remote **Pointer (IR)** with Dolphin's Point settings
  (centre, width/height, relative, auto-hide, hide/recenter), Balance Board **Centre of balance** (no mouse
  fallback). Pointer-box indicators. Old profiles (no `<bindings version="2">`) get the old implicit use as
  explicit Mouse bindings. **Load preset...** per emulated controller (compiled in, `input/InputPresets.cpp`).
  Also fixed: the GamePad window's right button never registered as held (it read the left button), and the
  imgui overlay consumed the touch screen's click latch.
- **One device per emulated controller** (branch `input-single`, committed, not yet tested by hand; see
  `INPUT_REWORK.md` "One device per controller"): Dolphin's model. Each controller has one selected device
  (dropdown with state, Refresh, Other device...); plain bindings (`` `X` ``) are its inputs, Detect listens to it
  (optional "Detect on all devices"), its motion/touch/IR/real-board data are the controller's. Keyboard and
  mouse are one device, "Keyboard/Mouse". Other devices only through explicit `` `API/uuid:Input` `` in the
  Advanced editor (tagged and coloured). Old multi-device profiles keep their main non-keyboard device and drop
  the others' bindings (logged, red note in the tab); bindings version 3. Fixes the mix-ups: a Wii Remote
  silently on the Balance Board, the mouse tilting the GamePad while the phone sent motion.
- **Bindable board weight and Gestures** (branch `board-weight`, committed, not yet tested by hand; see
  `BALANCE_BOARD.md` "Bindable weight and Gestures"): the emulated board's Load (× weight, unbound exactly 1)
  and Load offset as expressions; a Gestures group (Jump, Squat, Bob, feet, Lift, March, Sprint, Circle, Sit,
  Rock) with shapes from the game's detectors (`~/temp/wii-fit-u/board/BOARD_INPUT_AUDIT.md`), added on top of
  the bindings; a Keyboard/Mouse "Trackpad Pressure" input (macOS Force Touch, unverified on hardware). Real
  board unchanged. The first version's guessed presets (lighter/heavier/jump/bob) were removed.
  Also: the mouse cursor inputs now follow hover on macOS (they moved only while a button was held: the
  renderer's MetalView took the hit test and wx drops moves for other views; INPUT_REWORK.md "Mouse").

- **Virtual Wii Fit Meter** (branch `fit-meter`, committed, not yet tested in the game; see `FIT_METER.md`): HLE of
  `nsysccr.CCRCDCPerIrdaControl` + `vpadbase.VPADBASEIsInit/GetIRCStatus/ClearIRCEvent` (the GamePad's IR port,
  `DrcIrLink`) with a virtual meter on the link (`VirtualFitMeter`: IRCU slave + SAMU, XOR 0xAA). Registration
  (ident, time, LCD data, Mii icons/info, personal data) and the game's initialize are kept in
  `<user data>/fitmeter/` (meter.json + blobs/); syncs send steps/kcal per day and optional per-minute METs,
  altitude and tag from `fitmeter/activity.json`. Tools > Virtual Fit Meter; log type "Fit Meter / IR".
  The encoder is checked against the game's own decoder (`tools/fitmeter/verify_encoder.py`, runs
  SAMUProcess::SAMUDataSave from step.elf); standalone tests in `src/Cafe/OS/libs/nsysccr/FitMeterTest.cpp`.
  The data source is an interface (`MeterDataSource`) for phase (b), the iPhone app.

## Upstream (Cemu's AI policy)

Cemu's CONTRIBUTING.md (checked 2026-10-22): code from new contributors must be written and understood by a
human; AI is fine for planning, design, review and questions about the codebase, not for writing the code (not
even paraphrased). Reasons given: low review capacity, AI fixes that "work on the surface" but aren't accurate
emulation, and LLMs possibly trained on leaked SDKs. So nothing here goes upstream as a PR. What fits: detailed
bug reports (welcome per CONTRIBUTING.md; our commit messages are written that way), or the user writing a fix
themselves from our notes. Best candidates for reports: H264 multi-slice, graphic-pack code overlay, CPU readback
of tiled render targets, the clear undone by a stale reload, the unmapped 0x01000000 range, the shutdown bugs
behind "Close game".

**Plan (user, 2026-10-22):** at the end of the project, file a batch of detailed issues upstream (one per general bug,
with cause, evidence and repro), and make this fork public as a reference with all the fixes, stated clearly as
AI-written so maintainers can treat it as background, not as a PR. Keep commits one-per-fix with full messages, so
each issue can point at its commit. Check the licence terms (Cemu is MPL-2.0) and the original authors' notices when
publishing.

## Backlog (later)

- **PRIORITY: Wii Fit Meter (the user's favourite games, the step and altitude ones, need it).** Step 1-3 (virtual meter, file data) done on `fit-meter`; next: the phone as the source, then the real meter.
  - How it connects: IrDA over the GamePad's IR port. The game imports `nsysccr` (`CCRCDCPerIrdaControl`)
    and has its own wrappers `__CCRCDCIRCConnect`/`Disconnect`/`Send`/`Receive`. Its meter code is "SAMU",
    fully named in the symbols: `SAMUProcess`, `SAMUMiiIcon`, `CreateSAMULCDTexture`,
    `ClearIsReceiveSAMUData`, `EndFitmeter`, the "SAMU" thread.
  - Cemu has no `nsysccr` IR support; `nn_ccr` is one placeholder function.
  - Plan:
    1. GamePad IrDA HLE (`nsysccr` IR calls) with a pluggable peer device.
    2. An emulated Fit Meter speaking the meter protocol, learned from the game's SAMU code (decomp
       work in `../jpaoad31/wii-fit-u`): steps, the altitude log, the Mii icon, settings, the clock.
    3. Test controls: set or generate steps and altitude, then sync.
  - Hardware (stretch): the user owns a Fit Meter and a Raspberry Pi Pico debug probe.
    - Sniff real meter <-> GamePad IR with a Pico and an IrDA transceiver, to check the protocol.
    - Or bridge the real meter to Cemu over USB.
    - Firmware RE/decomp: identify the MCU and its debug access (SWD?) first.
- **Unified memory for Metal (Apple Silicon):** the CPU and GPU share memory, but Cemu keeps guest RAM and GPU
  resources apart (built for discrete GPUs) and copies between them. Wrap guest RAM as a no-copy MTLBuffer and do
  readbacks/uploads as GPU compute passes that convert between Latte tiling and Metal textures directly in guest RAM
  (linear textures in place). Readbacks would get cheap enough to do whenever the game may look, which removes the
  stale-RAM class of bugs (like the Mii icon alpha pass) instead of fixing each case. Big: memory mapping, the Metal
  backend, the texture cache. After the Fit Meter.
- ~~**An input expression editor** like Dolphin's~~: done on `input-rework` (no mouse axes yet).
- **Upstream:** the `SYSTEM_LIBS` range is a general fix (Cemu has a precedent in HIGHMEM for
  Project Zero). Check Cemu's contribution rules on AI-written code before offering it.
- Further quality-of-life items and bug fixes as the decomp turns them up.
