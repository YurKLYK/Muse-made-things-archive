# SwitchBridge Application

Windows desktop application that shows a low-latency video preview (with
audio) from a DirectShow capture device such as an HDMI capture card or
a webcam. No external microcontroller or controller is needed.

## Prerequisites

### .NET 8 SDK

Download and install from [dotnet.microsoft.com](https://dotnet.microsoft.com/download/dotnet/8.0).

```powershell
dotnet --version
# Should output 8.0.x or higher
```

No native libraries need to be installed separately; the only NuGet
dependency is `DirectShowLib.Standard` 2.1.0, restored automatically.

## Building

```powershell
cd Application

# Release build
dotnet build -c Release

# Run
dotnet run -c Release
```

The built output goes to `bin/Release/net8.0-windows/`.

## Project Structure

```
Application/
├── SwitchBridge.csproj      # Project file and dependencies
├── Program.cs               # Entry point
├── MainForm.cs              # Main window (video display, menus, status)
└── VideoCaptureHandler.cs   # DirectShow video/audio capture
```

## Usage

1. **Launch the app** — `dotnet run -c Release` or run the `.exe`.
2. **Select a video source** — **Video** menu, then pick your capture
   card or camera. Capture starts immediately at a default format
   (highest FPS at 1920x1080 when offered).
3. **Change resolution / FPS** — **Video → Resolution / FPS**. The list
   comes from the formats the device itself reports.
4. **Audio** — **Audio** menu. A capture-card audio input whose name
   clearly matches the video device is selected automatically; pick
   **None** or another device to override, and **Mute** to silence it.
5. **Display mode** — **View** menu for fullscreen and always-on-top.
   F11 or double-click toggles fullscreen; Esc leaves fullscreen.
6. **Stop** — **Video → Stop Capture**.

The status bar shows the active device, resolution, measured frame
rate, and the selected audio input.

## Low-latency notes

- Only the single latest frame is buffered; if the UI falls behind,
  frames are dropped rather than queued, so delay does not accumulate.
- Frames are presented from the capture callback, not a polling timer.
- The DirectShow graph runs without a reference clock, and the
  SampleGrabber's sample buffering is disabled.
- The display bitmap is reused instead of allocating one per frame.
- When several pixel formats offer the same resolution/FPS, uncompressed
  formats are preferred over MJPEG to avoid a per-frame JPEG decode.

Actual end-to-end latency still depends on the capture device and its
driver.

## Troubleshooting

**Capture card not appearing in the Video menu** — The app uses
DirectShow, so the device needs a DirectShow-compatible driver. Most USB
capture cards include one. Virtual cameras (OBS Virtual Camera, etc.)
also appear here.

**No audio** — Check the **Audio** menu: the correct audio input must be
selected (capture cards usually expose a separate audio device), and
**Mute** must be off.

**Resolution/FPS list is empty** — The device did not report stream
capabilities; capture still works at the device's default format.
