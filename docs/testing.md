# Testing

How the test suite is organised, where it runs, how to run only what you need,
and how it is kept away from the person using the computer. Decisions behind
this are in [ADR-025](decisions/ADR-025-incremental-test-execution.md),
[ADR-026](decisions/ADR-026-test-tiers-and-desktop-isolation.md) and
[ADR-037](decisions/ADR-037-isolated-test-lab.md).

The Standard and Full tiers run in the [lab](#lab), a virtual machine with a
desktop of its own. A run on the host desktop is the exception, made only
when the owner asks for it.

## Quick reference

```powershell
# In the lab (elevated Windows PowerShell 5.1)
.\scripts\lab.ps1 run -Tier Standard         # Standard tier in the VM, writes a verdict
.\scripts\lab.ps1 run -Tier Full             # adds the visible-desktop tests, on the VM's desktop
.\scripts\lab.ps1 run -Tier Soak             # everything, including long repeats; before a release
.\scripts\lab.ps1 status                     # VM state and the latest verdict
.\scripts\build.ps1 -Trust Lab               # build without tests if the verdict covers this tree

# On the host
.\scripts\build.ps1 -TestMode None           # build only
.\scripts\test.ps1 -Tier Fast                # unit tests, a few seconds
.\scripts\test.ps1 -HostOnly Only            # the tests listed under tests.hostOnly
.\scripts\test.ps1 -ListOnly                 # what would run, without running it
.\scripts\test.ps1 -Filter 'preview|trim'    # only tests whose name matches
.\scripts\test.ps1 -Mode Full                # ignore the pass cache
.\scripts\test.ps1 -Tier Full -Monitor SAMSUNG   # host run, only when the owner asks
```

`test.ps1` tests the binaries that are already built. A plain `build.ps1`
builds and then runs the Standard tier on the host.

## Tiers

Every registered test belongs to exactly one tier, derived from its CTest labels.

| Tier | Label | What it contains | When it runs |
|---|---|---|---|
| fast | `unit` | Deterministic logic: state machines, layout, queues, mixing, cleanup containment, the display matrix | Every run |
| integration | (none of the others) | Real Media Foundation encoding and trimming, WASAPI, the preview helper, production windows on a private desktop | `Standard` and above |
| desktop | `interactive-desktop` or `desktop-visual` | Tests that need the real pointer, the foreground window or pixels actually presented on a monitor | `Full` and above |
| soak | `soak` | Long repeats of paths the other tiers already cover: extra random seeds, 30-second seek runs, the 72-click timeline run | `Soak` only |

`-Tier Standard` is the default. It reports desktop tests as **pending**: they
were not run and are not counted as passed. Tests outside the requested tier
are reported as such and are never taken from the cache.

Hosted CI runs the fast tier and the part of the integration tier a hosted
Windows Server image can execute. It has no real display or input queue and
cannot open an MFPlay player, so it excludes the desktop and soak tiers, every
test labelled `preview`, and `capture_overlay_interaction`, whose click targets
assume a larger desktop than the runner's. The Debug build and the sanitizer
job also leave out `scrollshot_edit_performance`, whose blur closure costs
seconds per paint there; it measures in the Release build, on the runner's
1024-pixel display at the zoom steps it reaches from there. A green CI run
says nothing about the excluded tests; they run in the lab.

## Running only what changed

After a build, each test gets a fingerprint of its executable, the helper
executables it starts, its command line and CTest properties, the build
configuration, the `EASNAP_*` environment variables and a digest of shared
inputs (headers, resources, build files, scripts and production sources that
no test target compiles). A test whose fingerprint matches a pass from the
last 24 hours is not run again.

In practice:

- Editing one `.cpp` file reruns the tests whose executables contain it.
- Editing a header, a resource, a CMake file or a script reruns everything.
  This is deliberately conservative.
- Editing documentation reruns nothing.
- A failed, interrupted, skipped or retried test is never cached.

The cache is a local iteration aid, not a release gate. Use `-Mode Full` to
ignore it; a lab run always does.

### Parameters of test.ps1

| Parameter | Values | Default | Meaning |
| --- | --- | --- | --- |
| `-Configuration` | `Debug`, `Release` | `Release` | Build configuration whose tests are run. |
| `-BuildDir` | path | `build` | Build directory, relative to the repository or absolute. |
| `-Tier` | `Fast`, `Standard`, `Full`, `Soak` | `Standard` | Which tests are considered; see [Tiers](#tiers). |
| `-Mode` | `Affected`, `Full` | `Affected` | `Affected` reuses unchanged passes; `Full` ignores the cache. |
| `-DesktopTests` | `Run`, `Defer` | `Run` for `Full` and `Soak`, otherwise `Defer` | `Run` runs the visible-desktop tests one at a time on the chosen display; `Defer` lists them as pending and does not run them. |
| `-Monitor` | number, part of a name, `\\.\DISPLAYn`, `Primary`, `Ask` | `Ask` | Display for visible-desktop tests. |
| `-Filter` | regular expression | none | Only tests whose name matches are considered. |
| `-HostOnly` | `Include`, `Exclude`, `Only` | `Include` | How the tests listed under `tests.hostOnly` in `testenv.json` are treated. |
| `-Jobs` | 1 to 16 | `4` | Number of background tests run in parallel. |
| `-NoCountdown` | switch | off | Skips the countdown before visible-desktop tests. |
| `-ListMonitors` | switch | off | Prints the active displays and exits. |
| `-ListOnly` | switch | off | Prints, as JSON, which tests would run, be reused, be deferred or be excluded, without running them. |

## Keeping tests away from your work

Windows has one pointer, one keyboard focus and one input queue per logon
session. A test that calls `SendInput` moves the real pointer, and there is no
supported way to give a process a second, private system pointer. The suite
therefore uses these mechanisms, in order of preference.

**1. No desktop at all.** Most tests never create a visible window.

**2. A private desktop.** Tests that drive production windows with window
messages run through `easnap_isolated_desktop`, which creates a separate
Windows desktop for the test process. That desktop is not the input desktop:
its windows are never shown, your mouse and keyboard cannot reach them, and
they cannot take focus or the pointer from you. These tests run in the
background, in parallel with the rest. Set `EASNAP_TEST_ISOLATION=off` to run
one on the visible desktop while debugging it.

**3. Another logon session: the lab.** A few tests must use the real desktop:
they verify real pointer input, the foreground window, or pixels as actually
composed and presented. Desktop Duplication and Windows.Graphics.Capture only
see the visible desktop, so these cannot be moved to a private one. In the lab
they run on the VM's own desktop, so nothing on yours is touched.

**4. A host run, on one chosen display.** When the owner asks for the desktop
tier on the host, `test.ps1`:

- asks which display to use (`-Monitor` with a number, a name such as `SAMSUNG`,
  a `\\.\DISPLAYn` device or `Primary`; set `EASNAP_TEST_MONITOR` to skip the
  question; `-ListMonitors` lists them) and fails rather than silently using
  another display;
- runs them last, one at a time, after everything else has finished;
- prints what is about to happen and an estimate from previous runs, counts
  down, and waits until the mouse and keyboard have been idle for a moment;
- restores the pointer position afterwards;
- runs a failed test once more. A pass on the second attempt is reported as
  **unstable** and is not cached.

Moving the mouse, typing, switching windows or covering the chosen display can
still fail them, because the input queue and focus are shared. Not every
desktop test honours the chosen display yet; `recording_pause_stop_stress`
captures a small region at the origin of the virtual screen.

`test.ps1` hands the chosen display to the tests as `EASNAP_TEST_MONITOR`, set
to its active Windows device name (for example `\\.\DISPLAY2`); set it by hand
only when running a test executable directly. `tests/native_test_monitor.h`
provides the shared opt-in placement (`OnTestMonitor`, `OnTestPoint`): it
prints the display's device name, bounds and DPI, and fails when the named
display is not active. Screen-coordinate fixtures and injected points use the
same translation; bitmap or client coordinates and drag deltas are not
translated. Record the display's identity, physical bounds and DPI with the
result. Capture overlays still cover all active monitors.

On the host, audio and the clipboard are not isolated either.
`wasapi_audio_capture` plays a short test tone through the default output
device and records it back. `annotation_editing_native` (visible desktop)
copies the word "Paste"; whatever was on the clipboard before is gone.
`capture_workspace_production` copies its test images inside a window station
of its own, which has its own clipboard, and leaves the user's alone.

## Display coverage

The physical baseline is two 1920x1080 displays at 125 % (144 Hz and 60 Hz).
Other environments are covered by table-driven unit tests over pure layout and
geometry functions, which need no monitor:

- trim window sizing and control layout across work areas from 1280x680 to
  3840x2120, ultrawide and portrait, at scale factors from 100 % to 350 %;
- selection-handle hit areas across scale factors and negative-origin layouts;
- placement of the Scrollshot island and preview on one, two and stacked
  monitors, a frame across two monitors and a small work area;
- placement of the tools island, the recording panel and the mode island
  around frames of every position and size on five display and island sizes.

The table-driven tests prove that layout stays inside the work area and that
controls do not overlap at those sizes. They do not prove rendering, DPI
transitions between monitors or behaviour on a particular GPU. Manual checks
cover what no test here observes: real pointer speed, mixed DPI and monitor
origins, tool gestures versus double-click completion, clipboard contention,
and audio and preview behaviour on the devices that matter. Refresh rate does
not appear in the matrix because nothing in the application assumes 60 Hz:
recording follows the selected frame rate on a steady clock and UI animation
is time-based.

## Writing tests

- Exercise production code. Do not reimplement the logic under test.
- Prefer a pure function with a table of inputs over a window.
- If a window is needed, drive it with messages so it can run on a private
  desktop: wrap the command in `easnap_isolated_desktop` and add the
  `isolated-desktop` label.
- Use the visible desktop only for what cannot be observed otherwise, add the
  test to `interactive_desktop_tests` (which makes it `RUN_SERIAL`), and place
  windows with `OnTestMonitor` so they follow the chosen display.
- Enable per-monitor v2 DPI awareness before the first window, as the
  application does. DPI-virtualized fixture coordinates do not establish a
  real 125 % pass.
- The dedicated preview pixel check shows the preview in a nonactivating,
  always-on-top tool window without a taskbar button (`DesktopTestWindow`,
  `tests/desktop_test_window.h`). It reasserts its own z-order, adapts to
  work-area and display changes, and recreates capture after a display
  reconfiguration. It still verifies actual visible ownership and pixels; an
  obscured surface fails explicitly.
- The presented-desktop observer (`tests/presented_desktop_capture.h`) uses
  Windows.Graphics.Capture (WGC) unless `EASNAP_TEST_CAPTURE=duplication`
  selects the DXGI Desktop Duplication observer. CTest sets that variable for
  `trim_timeline_seek_stress` and `trim_timeline_seek_soak`, because a long
  run with the WGC observer faulted during WGC's asynchronous shutdown, at an
  address in the unloaded `GraphicsCapture.dll`. Set it by hand when running
  `test_native_ui --seek-stress` directly; the executable alone uses
  WGC. The choice is test-only: it pins no DLL, adds no teardown sleep and
  changes no picture threshold. The other endpoint and resize checks keep
  covering WGC; do not silently switch every visual test.
- A simulated gesture has to end the way the real one does. A double-click
  that is sent without the button release leaves a native control holding the
  mouse, and every movement of the real pointer then changes its state.
- Send real input only after verifying which window will receive it
  (`WindowFromPoint`, `GetForegroundWindow`), so it can never land in a window
  of the person using the PC. `test_scrollshot_desktop.cpp` shows the pattern,
  including a second process as the application being captured.
- A test that cannot run in the environment exits with 77 and declares
  `SKIP_RETURN_CODE 77`. CTest then reports it as skipped, not as passed.
- Do not synchronise with a fixed sleep. Wait for the condition with a
  deadline; a fixed sleep is a timing assumption that fails under load.
- `SetCursorPos` can return before Windows reports the new position (16 to
  55 ms in the lab). A test that places the pointer waits until
  `GetCursorPos` reports it before checking where it is; `MovePointer` in
  `trim_seek_stress.h` does this.
- A test that reads the screen to prove a window is excluded from capture
  must not redraw what lies under the window before the read. Windows leaves
  a black hole under a plain excluded window only over content that is not
  redrawn, so a test that repaints its backdrop first passes on broken code
  (ADR-008). `island_capture_exclusion` shows the still-desktop pattern.
- A test executable that creates common-controls windows the way Easnap does
  (tooltips, for example) needs the version 6 manifest dependency that
  `src/main.cpp` declares; without it `TTM_ADDTOOL` fails.
- Label long repeats `soak` and keep a short variant in the normal tiers.
- A test that needs a real GPU goes into `tests.gpuRequired` in
  `testenv.json`; one that must run on the host goes into `tests.hostOnly`.
- Code that writes to the registry takes the key as a parameter and is tested
  against a key the test creates and removes (`test_startup_entry.cpp`).
- Text that a window shows is checked in every language by
  `text_fits_in_every_language`; a new window or island belongs in it.
- `executable_imports` reads the built `Easnap.exe`. A new import that Windows
  N editions lack has to be delay-loaded, or that test fails.

## Diagnostics that are not registered tests

`test_native_ui` has opt-in modes that are not registered tests:
`--resize-edges` and `--resize-controls` observe the trim window while it is
resized and maximized, `--trim-checks`, `--text-checks` and
`--window-lifetime` exercise one area each. The strict resize gate
(`--resize-edges`) currently fails, see
[project status](project-status.md); a green run of the registered suite does
not close it.

**The resize gates.** `--resize-edges <evidence-directory>` makes real pointer
drags from all eight directions, moves the window by its caption and maximizes
and restores it, observed in independent monitor frames, on the native paused
image, the retained endpoint and native playback. Repeat it with
`EASNAP_TEST_RESIZE_SLOW=1` for the slower trajectory: each resize case then
uses one 3,200 ms shrink/grow cycle instead of four 400 ms cycles. Both modes
reach and check the native tracking minimum.
`--resize-controls <evidence-directory> [edge]` applies the same directional
observer to a visible status notice and to visible export progress and Cancel.
It drives the production view's public state transitions; export encoding and
cancellation correctness remain separate integration checks.

**Diagnostic variants.** They help to find a cause and never replace the
unchanged `--resize-edges` gate:

- an optional final edge name selects a subset; that is not a full-gate pass;
- `--resize-layout <evidence-directory> [edge]` releases the real preview to
  isolate owner and layout behaviour, so it cannot replace media coverage;
- `--resize-paused <evidence-directory> [edge]` restricts the run to native
  paused video;
- `--trim-observe` holds a real paused trim window for 60 seconds, without an
  internal capture, comparator or probe, for an external recording;
- `--resize-external [edge]` keeps the gate's native drags, backdrop, DWM
  attributes and timing probes but leaves the recording to another process. It
  returns 77 when its nonvisual checks succeed, never a visual pass.

**How the observer judges a frame.** The resize gates print three counts per
case. `mixed_geometry` counts captured frames in which the observed control
patches do not all match their reference pixels at one recent window
geometry; a one-pixel offset is allowed. `holes`
counts frames in which at least 16 sampled pixels inside the client area show
the test's green backdrop. A settled sample is invalid when either condition
appears in a frame captured after the gesture has ended. Further:

- The observer keeps strict comparison thresholds and names the paused and
  endpoint references and the failure frames separately, with geometry JSON.
- Before it selects a reference, it authenticates the captured title pixels
  against `RenderControl(chrome)` from the real owned caption painter: current
  HWND ownership alone cannot prove that an asynchronously captured frame
  contains that HWND. This preparation is bounded and happens before the
  observed motion; it never prints foreign video and never replaces desktop
  evidence. An absent or obscured reference still fails preparation.
- Sixteen patch slots follow the painter's actual text and glyph anchors,
  including all caption buttons, the timeline In/Out labels and visible status
  and progress. Hidden status and progress slots are inactive. An icon
  button's left-aligned label is not sampled at its variable centre.
- Minimum measurement waits for the actual native clamp, with a one-second
  deadline, while visual observation continues. This is a test-input wait,
  never a production delay or permission for a visual defect. A missed clamp
  still fails; the remaining intermittent misses are not classified as a
  production minimum-size defect. The pointer is released on the actual resize
  frame after the clamp, so that a legitimate hover is not misclassified; this
  does not relax the pixel gate.
- Foreground activation uses an actual caption click only after confirming
  that the point belongs to the test window. The drag must enter the native
  sizing loop and stay in it for its full trajectory; a cancelled or unstarted
  drag is a failure.

Review the PNGs as well: sampled patches alone do not establish that every
pixel or control, or the foreign video presentation, is correct. Keep physical
review without the observer separate: the left, top and top-right defects of
the open resize limitation were also seen with recorder and comparator
disabled, so the observer does not explain them. A standard Win32/GDI
reference window also clipped in captured fast top-left motion; that is
diagnostic evidence, not a rendering workaround or a demonstrated OS or driver
cause ([ADR-024](decisions/ADR-024-native-trim-frame.md#known-limitation-transient-artifacts-while-resizing)).

**The window gallery.** `ui_gallery` is a developer tool, not a test: it draws
the icons, the recording, Scrollshot and mode islands, the magnifier, the
capture frame and the notices, pinned images, the tray menu, the editor's
islands, the trim window (a recording and an opened video, also while
exporting), Settings, About, a confirmation and a refused video into PNG
contact sheets named `<part>-<theme>.png`, so that a design change can be reviewed at a
glance. It compares nothing and CTest does not run it. It opens windows, so run
it in the test lab only, never on the host, preferably on a private desktop:

```
easnap_isolated_desktop.exe ui_gallery.exe <outdir>
    [--theme light|dark|both] [--language tr|en]
    [--part icons|islands|capture|pins|menus|editor|trim|dialogs|all]
```

The defaults are both themes, Turkish and all parts. It exits 0 when every
picture was written, 1 when a part failed (each failure is printed) and 2 on a
wrong command line; `--help` prints the usage without creating a window. The
trim window is shown on a missing file, so it has no video. The desktop behind
the capture frame and in the pins is a drawn pattern.

## Lab

The lab is the Hyper-V virtual machine `easnap-lab` on the development PC:
Windows 10 Pro 22H2 (Turkish), one 1920x1080 display at 125 %, 4 virtual
processors, 8 GB, a virtual audio cable (VB-CABLE) and no GPU. It is driven by
winlab (`C:\Projects\winlab`, a separate project), configured by
`testenv.json` and called through `scripts\lab.ps1` from an elevated Windows
PowerShell 5.1. Design and measured results are in
[ADR-037](decisions/ADR-037-isolated-test-lab.md).

| Command | What it does |
|---|---|
| `run -Tier Standard` (or `Full`, `Soak`) | Run the tests in the VM and write a verdict |
| `status` | VM state and the latest verdict |
| `verify` | Whether the latest verdict covers the current tree: exit 0 trusted, 2 tree differs, 3 not green, 4 no verdict |
| `probe` | Run the real-desktop, visual and audio tests with the WGC and the Duplication observer, with their capture paths |
| `parity` | Compare the guest with the host and list the tests each difference touches |
| `connect`, `screenshot`, `stop` | Open the VM console, save a picture of its screen, stop the VM |
| `restore` | Restore the golden checkpoint and start the VM, without running anything |
| `create`, `provision`, `snapshot` | One time: create the VM, configure the guest, take the golden checkpoint |
| `destroy` | Remove the VM, its checkpoints and its storage folder; asks for the VM name unless `-Yes` |

`run` and `probe` take `-NoRestore` to keep the VM's current state, and
`probe -Tests a,b` limits the probe to the named tests. The options are
forwarded to winlab, whose README (`C:\Projects\winlab\README.md`) describes
them.

**A second image.** `-Variant Scale150` drives a second VM, `easnap-lab-150`,
built from the same `testenv.json` with the display scale at 150 %: only its
name, storage folder, computer name, scale and report folder differ
(`build\Testing\lab-scale150\verdict.json`,
`build\Testing\lab-scale150-latest.md`). `lab.ps1` writes the derived spec to
`build\Testing\lab-specs\` on every call. `build.ps1 -Trust Lab` reads only the
verdict of the default lab.

A change to the guest's provisioning (`guest/provision.ps1` in winlab) reaches
the tests only through a new golden checkpoint: `lab.ps1 restore`, then
`provision` (winlab's `-SkipWindowsUpdate` skips the update rounds), then
`snapshot`. Provisioning turns off the "new network" flyout that Windows
otherwise opens after every restore; it took the foreground from the first
visible test.

Every `run` restores the golden checkpoint, syncs the sources, builds with
`scripts\build.ps1 -TestMode Build` and runs
`scripts\test.ps1 -Tier <tier> -Mode Full -Monitor Primary -NoCountdown -HostOnly Exclude`
in the VM's own desktop session. It writes `build\Testing\lab\verdict.json`,
the Turkish summary `build\Testing\lab-latest.md` and a toast. The Desktop
menu (`Easnap-menu.ps1`) has presets for these commands under "LABORATUVAR".

`scripts\build.ps1 -Trust Lab` (direct build) builds without tests when the
latest verdict is green for exactly the working tree: a SHA-256 manifest over
the files the ignore list in `testenv.json` leaves in, so documents and `*.md`
do not count. Otherwise it lists what changed and runs the tests.

**Capture paths.** The production capture provider falls back from Desktop
Duplication to GDI without saying so. The tests print
`EASNAP_CAPTURE_PATH=<Duplication|GDI|WGC>`; `test.ps1` records it in the JUnit
file and says "passed (GDI fallback - Duplication path not exercised)" when the
fallback ran, and the verdict marks such a test `VM-ok-but-fallback`. Only the
printed path is evidence of which path ran.

**Host and GPU lists.** `tests.hostOnly` in `testenv.json` names tests that
must run on the host; the lab leaves them out and `test.ps1 -HostOnly Only`
runs exactly them. `tests.gpuRequired` names tests that need a real GPU; winlab
warns early, since the VM has none. Both lists are empty: Desktop Duplication
works on the VM's video adapter.

**What a green verdict proves.** The listed tests passed for the recorded
commit and tree, in the recorded VM environment, and each used the capture
path it printed. It does not prove the host-only tests, real GPU behaviour,
more than one display, real speakers or microphones, or what the
[parity differences](decisions/ADR-037-isolated-test-lab.md#validation) touch.
Like the pass cache, it is a local aid, not a release gate.
