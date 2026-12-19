# SwitchBridge

A low-latency video/audio preview application for Windows. It displays
the feed from a DirectShow capture device (such as an HDMI capture card)
in a window, with no other hardware required.

## Features

- Live video preview from any DirectShow video input device
- Audio playback from a selectable DirectShow audio input device
  (a matching capture-card audio input is auto-detected when its name
  clearly corresponds to the video device)
- Resolution / FPS selection from the formats the device offers
- Windowed, fullscreen (F11, double-click, or View menu; Esc leaves
  fullscreen), and always-on-top display
- Low-latency preview: only the latest frame is kept (no frame queue),
  frames are presented from the capture callback instead of a polling
  timer, and the capture graph runs without a reference clock
- No recording or streaming

## Building

Requires the .NET 8 SDK on Windows.

```powershell
cd Application
dotnet build -c Release
dotnet run -c Release
```

See `Application/README.md` for details.
