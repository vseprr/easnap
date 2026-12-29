<p align="center">
  <img src="apps/easnap-desktop/resources/easnap-logo.png" alt="Easnap" width="360">
</p>

<p align="center">Screenshots, scrolling screenshots, annotations and screen recordings for Windows.</p>

<p align="center">
  <a href="https://github.com/vseprr/easnap/releases/latest">Download</a> ·
  <a href="https://github.com/vseprr/easnap/releases">All releases</a> ·
  <a href="#planned">Planned features</a>
</p>

Easnap lives in the system tray. Select part of your screen, add a few annotations,
and copy the result. Or record a short clip, trim it, and save it as MP4 or GIF.
Capture, editing and export run locally, with no account, telemetry or network
connection.

> **v1.4.1** is a maintenance release with nothing new to see: a more reliable
> crash report and tidier code. v1.4.0 gave Easnap a new look: a redrawn icon
> set, tools sorted by kind, clearer selections, smoother buttons and text that
> is easier to read. See the release notes of
> [v1.4.1](docs/releases/v1.4.1.md) and [v1.4.0](docs/releases/v1.4.0.md).

![Easnap screenshot editor: a report marked up with a rectangle, a text label, an arrow, a tag and a pixelated column, above the floating toolbar](docs/images/editor.png)

*Mark up a screenshot in place: the tools float below the frame, with the options of the current tool under them.*

## Capture and annotate

Select a monitor or draw a custom region. Adjust the frame before taking the
screenshot, then work at the image's original resolution.

<table>
  <tr>
    <td width="50%" valign="top">
      <img src="docs/images/capture.png" alt="Selecting a screen: the Screenshot, Scrollshot and Record options at the top and the magnifier beside the pointer">
      <br><em>Pick Screenshot, Scrollshot or Record; the magnifier shows single pixels and their color.</em>
    </td>
    <td width="50%" valign="top">
      <img src="docs/images/capture-region.png" alt="Dragging a region: the selected part stays bright, the rest of the screen is dimmed and the magnifier follows the pointer">
      <br><em>Drag a region: what you select stays bright, the rest is dimmed.</em>
    </td>
  </tr>
</table>

- Draw with pen, lines, arrows, rectangles and ellipses.
- Add text and tags, mark an area with Spotlight, or apply a repeated watermark.
- Use Blur or Pixelate with a brush or an editable region.
- Move and edit annotations, undo changes, and copy or save as PNG/JPEG.
- Pin the finished image to the screen: it stays on top of other windows,
  where you can drag it, zoom it with the wheel, copy it or save it.
- Read a pixel's RGB or HEX value with the selection magnifier.

<table>
  <tr>
    <td width="50%" valign="top">
      <img src="docs/images/annotate-blur.png" alt="A list of orders with the email column pixelated and the phone column blurred, and the Blur and Pixelate options below">
      <br><em>Pixelate or blur what others should not see, by brush or region.</em>
    </td>
    <td width="50%" valign="top">
      <img src="docs/images/annotate-spotlight.png" alt="The same list dimmed except for one row and one note, with the Spotlight shape and opacity options below">
      <br><em>Spotlight dims everything except what matters.</em>
    </td>
  </tr>
  <tr>
    <td width="50%" valign="top">
      <img src="docs/images/annotate-text.png" alt="A landscape with an outlined title, a plain line of text and a filled label, and the Text options below">
      <br><em>Write in three styles: outlined, plain, or on a filled label.</em>
    </td>
    <td width="50%" valign="top">
      <img src="docs/images/annotate-text-size.png" alt="Notes with arrows beside an invitation; the list of text sizes is open above the Text options">
      <br><em>Type straight onto the image and pick the size and color.</em>
    </td>
  </tr>
</table>

![A height profile and a map pinned as images on top of a text document](docs/images/pin.png)

*Pinned images stay on top while you work in another window.*

## Scrollshot

Capture more than fits on the screen: draw a frame over a page, list or
document, press Start and scroll the content yourself. Easnap joins what passes
through the frame into one tall image.

- Scroll with the wheel, the keyboard or the scroll bar; fixed headers and
  footers are taken once, and the mouse cursor never enters the image.
- A live preview shows the image growing. If Easnap loses track, scroll back a
  little and continue.
- Copy or save the result, or open it in the editor: every annotation tool
  works on the tall image, with scrolling and zoom.
- Scrolling is manual and vertical. Easnap does not scroll the application for
  you.

![A Scrollshot in progress: the frame around a long page, the live preview of the joined image beside it and the Scrollshot island below](docs/images/scrollshot.png)

*Scroll inside the frame; the preview on the right shows the image growing.*

## Record, trim and export

Choose MP4 or GIF before recording. Include the cursor when useful, pause while
you prepare the next step, and stop when the clip is ready. Paused time is left
out of the recording.

| Option | Available in v1 |
|---|---|
| MP4 | H.264 video with optional AAC audio |
| Audio | System audio, microphone, both, or neither |
| GIF | Silent animation with High quality and Low size presets |
| Trim | Preview playback, seek, and set In/Out points before export |
| Finish | Save to a chosen location or copy the recording file to the clipboard |

<table>
  <tr>
    <td width="50%" valign="top">
      <img src="docs/images/recording.png" alt="Recording configuration below the frame, with format, audio and cursor options">
      <br><em>Recording options stay available before you press Start.</em>
    </td>
    <td width="50%" valign="top">
      <img src="docs/images/recording-active.png" alt="A recording in progress: the frame around the recorded area and the control bar with Pause, elapsed time and Stop">
      <br><em>While recording, the control bar shows the time, Pause and Stop.</em>
    </td>
  </tr>
</table>

![Easnap trim window playing a recording, with the In and Out points set on the timeline](docs/images/trim.png)

*Preview the recording and adjust its start and end before saving.*

## Download and run

Easnap needs **Windows 10 version 2004 (build 19041) or later, x64**. It is
developed and tested on Windows 10 22H2. Windows 11 is expected to work; the
project has not tested it. On the N and KN editions of Windows, Easnap is
built to take screenshots and Scrollshots as they are and to record once the
Media Feature Pack is installed; v1.0.2 did not start there without it.

The [latest release](https://github.com/vseprr/easnap/releases/latest) offers
two equivalent packages built from the same binaries:

| Package | Use it when |
|---|---|
| `Easnap-v<version>-windows-x64-setup.exe` | You want one file to run: it installs for your user only, without administrator rights, and adds a Start menu entry and an uninstaller. |
| `Easnap-v<version>-windows-x64.zip` | You want a portable copy: extract the whole ZIP and run `bin\Easnap.exe`. Keep `EasnapPreviewHost.exe` beside it; the preview helper is part of the application. |

Then press **Ctrl+Shift+A**, or choose **Capture** from the tray menu. The
shortcut, the language (English or Turkish), the appearance, the folders for
screenshots and recordings and starting with Windows are in **Settings...** in
the same menu.

The binaries are unsigned, so Windows may display a publisher or reputation
warning. Each package has a `.sha256` file in the same release. In the command
below, replace `<version>` with the release you downloaded, for example `1.4.1`:

```powershell
Get-FileHash .\Easnap-v<version>-windows-x64-setup.exe -Algorithm SHA256
```

Compare the result with the value in the matching `.sha256` file. Releases from
v1.0.1 also carry a build provenance attestation, which ties a file to the
workflow run that built it:

```powershell
gh attestation verify .\Easnap-v<version>-windows-x64-setup.exe --repo vseprr/easnap
```

To update, exit Easnap, then run the new installer or extract the new ZIP into a
separate folder. Always use the application and preview helper from the same
release. A new version installs over the one you have and uses the same
settings; it is not a second copy beside it. To remove an installed copy, use **Settings >
Apps** in Windows (**Installed apps** on Windows 11, **Apps & features** on
Windows 10); for the portable one, exit Easnap and delete the extracted folder.
Settings, the log and temporary recordings are stored separately under
`%LOCALAPPDATA%\Easnap`; **Open data folder** in the tray shows the location.
The uninstaller asks whether to remove settings, log and crash reports, and
never removes a recording that was not saved; v1.0.2 kept them on removal.

## First capture

1. Press **Ctrl+Shift+A**, then click a monitor or drag a region.
2. Adjust the frame. Choose an annotation tool to capture the image and begin
   editing, or choose **Record** before starting a screenshot edit.
3. For a screenshot, use **Ctrl+C** to copy or **Ctrl+S** to save. For a
   recording, press **Start**, then **Stop** to open the preview and trim window.

| Shortcut | Action |
|---|---|
| Ctrl+Shift+A | Open or return to the capture workspace |
| Ctrl+C / Ctrl+S | Copy / save the screenshot |
| Ctrl+T | Pin the screenshot to the screen |
| Ctrl+Z / Ctrl+Y | Undo / redo an annotation edit |
| Esc | Cancel a capture; stop and finalize a recording while its island has the keyboard |

Text editing and active gestures handle these keys in their own context. See
the [full input reference](docs/user-flows.md#keyboard-reference) for details.
Light and Dark appearance are available from the tray and capture controls,
and the appearance can also follow Windows. If something does not work, see
[troubleshooting](docs/troubleshooting.md).

![The screenshot editor in the dark appearance, with a map marked up by pen, ellipse, text and tag](docs/images/dark-theme.png)

*The same editor in the Dark appearance.*

## Known limitations

- Transient redraw artifacts can occur while resizing or maximizing the Trim
  window.
- Physical testing covers two 1920x1080 displays at **125% scaling** (144 Hz
  and 60 Hz). Layout at other resolutions and scale factors is covered by
  automated layout tests only; other GPUs, audio devices, mixed-DPI layouts and
  accessibility tools have not been checked on real hardware.
- Windows 11, the N editions of Windows and HDR displays have not been tested by
  the project.
- Scrollshot has been verified automatically on test documents only, not on
  browsers, editors or lists that load while they scroll.
- GIF preview plays the source recording. Its final palette and frame cadence
  are applied during export; GIF has no audio.
- MP4 cut points follow video/audio sample granularity. A trim near the end of a
  long recording can take longer because decoding starts at the source beginning.

See the [release notes](https://github.com/vseprr/easnap/releases/latest) and
[project status](docs/project-status.md) for validation results and remaining work.

## Planned

| Feature | Direction |
|---|---|
| **Scrollshot** | Released in v1.1. Automatic scrolling and horizontal capture are not planned. |
| **OCR** | Extract text from screenshots; planned after v1, with no release date set. |
| Compatibility and accessibility | Extend testing across Windows versions, displays, audio devices and keyboard workflows. |

OCR is **not included**. The [roadmap](EASNAP_ROADMAP.md) records the current
priorities and release boundaries.

## Development

Easnap is written in **C++20** using the Windows SDK, with no third-party runtime
dependencies. Build with Visual Studio 2022, the Desktop development with C++
workload, a Windows SDK and CMake 3.20 or later:

```powershell
.\scripts\build.ps1                 # build, then run the tests affected by your change
.\build\bin\Release\Easnap.exe    # run the development build directly
```

Tests are split into tiers so a normal run does not use your pointer, keyboard
or screen; the few that need the real desktop run on a display you choose. The
project runs the Standard and Full tiers in a Hyper-V test lab with a desktop
of its own, described in the [testing guide](docs/testing.md#lab). See
the [testing guide](docs/testing.md), the
[development guide](docs/development.md) for building and packaging,
[architecture](docs/architecture.md) for the code structure, the
[change map](docs/ui/change-map.md) for where to make a common change, and
[project status](docs/project-status.md) before starting changes.

## Privacy and license

Settings and private temporary recordings stay in the current user's local
application-data directory. Copied recording files remain available while the
clipboard references them, including after the application closes. Saving
creates a file at the destination you choose. Easnap also keeps a log and,
after a crash, a crash report in that directory; neither contains what was on
your screen, and nothing is sent anywhere. "Check for updates" opens the latest
release in your browser; Easnap itself connects to nothing.

For security details and reporting, see [SECURITY.md](SECURITY.md).
Easnap is available under the [MIT License](LICENSE).

