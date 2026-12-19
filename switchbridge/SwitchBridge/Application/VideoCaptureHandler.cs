using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Linq;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.ComTypes;
using DirectShowLib;

namespace SwitchBridge
{
    /// <summary>
    /// Information about an available capture device (video or audio).
    /// </summary>
    public class CaptureDeviceInfo
    {
        public string Name { get; set; } = "";
        public string DevicePath { get; set; } = "";
        public int Index { get; set; }

        public override string ToString() => Name;
    }

    /// <summary>
    /// One selectable video format (resolution + frame rate) offered by a
    /// capture device. <see cref="Index"/> refers to the device's stream
    /// capability list and is used to apply the exact format again when
    /// capture starts.
    /// </summary>
    public class CaptureFormatInfo
    {
        public int Index { get; set; }
        public int Width { get; set; }
        public int Height { get; set; }

        /// <summary>Frames per second, or 0 when the device does not report one.</summary>
        public double Fps { get; set; }

        /// <summary>DirectShow media subtype of this capability (e.g. YUY2, MJPG).</summary>
        public Guid SubType { get; set; }

        public override string ToString() =>
            Fps > 0 ? $"{Width}x{Height} @ {Fps:0.##} fps" : $"{Width}x{Height}";
    }

    /// <summary>
    /// Handles video (and optional audio) capture from DirectShow devices
    /// (capture cards, webcams, etc.) using the SampleGrabber filter.
    ///
    /// Low-latency preview is the priority:
    ///  - only the single latest frame is kept; there is no frame queue,
    ///    so a slow UI drops frames instead of building up delay,
    ///  - <see cref="FrameReady"/> is raised from the capture callback so
    ///    the UI can present immediately instead of polling on a timer,
    ///  - the graph runs without a reference clock (no recording or
    ///    streaming happens here, so nothing needs to be synchronized),
    ///  - SampleGrabber sample buffering stays disabled.
    /// </summary>
    public class VideoCaptureHandler : IDisposable, ISampleGrabberCB
    {
        private IFilterGraph2? _graph;
        private IMediaControl? _mediaControl;
        private ISampleGrabber? _sampleGrabber;
        private IBaseFilter? _captureFilter;
        private IBaseFilter? _grabberFilter;
        private IBaseFilter? _nullRenderer;
        private IBaseFilter? _audioCaptureFilter;

        private int _width;
        private int _height;
        private int _stride;
        private bool _bottomUp = true;
        private byte[]? _frameBuffer;
        private readonly object _frameLock = new();
        private bool _newFrame;
        private bool _disposed;

        // Measured frame rate (frames actually delivered by the device).
        private long _fpsWindowStart;
        private long _fpsWindowFrames;

        public bool IsCapturing { get; private set; }
        public int FrameWidth => _width;
        public int FrameHeight => _height;

        /// <summary>Measured delivered frame rate; 0 until enough frames arrive.</summary>
        public double CurrentFps { get; private set; }

        /// <summary>Last start failure reason, for display to the user.</summary>
        public string? LastError { get; private set; }

        /// <summary>
        /// Raised on a capture thread for every delivered frame. Handlers
        /// must be cheap and marshal to the UI thread themselves; dropping
        /// notifications while the UI is busy is expected and desired.
        /// </summary>
        public event Action? FrameReady;

        // ====================================================================
        // Device enumeration
        // ====================================================================

        /// <summary>Enumerate all available video capture devices.</summary>
        public static List<CaptureDeviceInfo> GetDevices() =>
            GetDevicesOfCategory(FilterCategory.VideoInputDevice);

        /// <summary>Enumerate all available audio capture devices.</summary>
        public static List<CaptureDeviceInfo> GetAudioDevices() =>
            GetDevicesOfCategory(FilterCategory.AudioInputDevice);

        private static List<CaptureDeviceInfo> GetDevicesOfCategory(Guid category)
        {
            var devices = new List<CaptureDeviceInfo>();

            var devEnum = (ICreateDevEnum)new CreateDevEnum();
            try
            {
                int hr = devEnum.CreateClassEnumerator(category, out IEnumMoniker enumMoniker, 0);
                if (hr != 0 || enumMoniker == null) return devices;

                try
                {
                    var moniker = new IMoniker[1];
                    int index = 0;

                    while (enumMoniker.Next(1, moniker, IntPtr.Zero) == 0)
                    {
                        try
                        {
                            string name = "Unknown Device";
                            string path = "";

                            var bagGuid = typeof(IPropertyBag).GUID;
                            moniker[0].BindToStorage(null!, null!,
                                ref bagGuid, out object bagObj);
                            var bag = (IPropertyBag)bagObj;
                            try
                            {
                                try
                                {
                                    bag.Read("FriendlyName", out object nameObj, null);
                                    if (nameObj != null) name = nameObj.ToString()!;
                                }
                                catch { /* keep default name */ }

                                try
                                {
                                    bag.Read("DevicePath", out object pathObj, null);
                                    if (pathObj != null) path = pathObj.ToString()!;
                                }
                                catch { /* path is optional */ }
                            }
                            finally
                            {
                                Marshal.ReleaseComObject(bag);
                            }

                            devices.Add(new CaptureDeviceInfo
                            {
                                Name = name,
                                DevicePath = path,
                                Index = index++
                            });
                        }
                        finally
                        {
                            Marshal.ReleaseComObject(moniker[0]);
                        }
                    }
                }
                finally
                {
                    Marshal.ReleaseComObject(enumMoniker);
                }
            }
            finally
            {
                Marshal.ReleaseComObject(devEnum);
            }

            return devices;
        }

        /// <summary>
        /// Create the capture filter for a previously enumerated device.
        /// Matches by device path when available (enumeration order can
        /// change when devices are plugged/unplugged), else by index.
        /// Caller owns the returned COM object.
        /// </summary>
        private static IBaseFilter? CreateDeviceFilter(Guid category, CaptureDeviceInfo device)
        {
            var devEnum = (ICreateDevEnum)new CreateDevEnum();
            try
            {
                int hr = devEnum.CreateClassEnumerator(category, out IEnumMoniker enumMoniker, 0);
                if (hr != 0 || enumMoniker == null) return null;

                try
                {
                    var moniker = new IMoniker[1];
                    int index = 0;
                    IBaseFilter? fallback = null;

                    while (enumMoniker.Next(1, moniker, IntPtr.Zero) == 0)
                    {
                        try
                        {
                            bool pathMatch = false;
                            if (!string.IsNullOrEmpty(device.DevicePath))
                            {
                                try
                                {
                                    var bagGuid = typeof(IPropertyBag).GUID;
                                    moniker[0].BindToStorage(null!, null!,
                                        ref bagGuid, out object bagObj);
                                    var bag = (IPropertyBag)bagObj;
                                    try
                                    {
                                        bag.Read("DevicePath", out object pathObj, null);
                                        pathMatch = pathObj?.ToString() == device.DevicePath;
                                    }
                                    finally
                                    {
                                        Marshal.ReleaseComObject(bag);
                                    }
                                }
                                catch { /* fall through to index match */ }
                            }

                            if (pathMatch || index == device.Index)
                            {
                                var filterGuid = typeof(IBaseFilter).GUID;
                                moniker[0].BindToObject(null!, null!,
                                    ref filterGuid, out object filterObj);
                                var filter = (IBaseFilter)filterObj;
                                if (pathMatch)
                                {
                                    if (fallback != null) Marshal.ReleaseComObject(fallback);
                                    return filter;
                                }
                                fallback ??= filter;
                                if (filter != fallback) Marshal.ReleaseComObject(filter);
                                if (string.IsNullOrEmpty(device.DevicePath))
                                    return fallback;
                            }
                        }
                        finally
                        {
                            Marshal.ReleaseComObject(moniker[0]);
                        }
                        index++;
                    }

                    return fallback;
                }
                finally
                {
                    Marshal.ReleaseComObject(enumMoniker);
                }
            }
            finally
            {
                Marshal.ReleaseComObject(devEnum);
            }
        }

        // ====================================================================
        // Format (resolution / FPS) enumeration
        // ====================================================================

        /// <summary>
        /// List the distinct resolution/FPS combinations a video device
        /// offers, best first. When several pixel formats offer the same
        /// resolution and FPS, uncompressed formats are preferred over
        /// MJPEG because they avoid a decode step in the preview path.
        /// </summary>
        public static List<CaptureFormatInfo> GetFormats(CaptureDeviceInfo device)
        {
            var formats = new List<CaptureFormatInfo>();

            IBaseFilter? filter = null;
            IPin? pin = null;
            try
            {
                filter = CreateDeviceFilter(FilterCategory.VideoInputDevice, device);
                if (filter == null) return formats;

                pin = FindCapturePin(filter);
                if (pin is not IAMStreamConfig streamConfig) return formats;

                int hr = streamConfig.GetNumberOfCapabilities(out int count, out int capsSize);
                if (hr != 0 || count <= 0) return formats;

                IntPtr capsPtr = Marshal.AllocCoTaskMem(Math.Max(capsSize, 1));
                try
                {
                    for (int i = 0; i < count; i++)
                    {
                        hr = streamConfig.GetStreamCaps(i, out AMMediaType mediaType, capsPtr);
                        if (hr != 0 || mediaType == null) continue;

                        try
                        {
                            if (mediaType.majorType != MediaType.Video ||
                                mediaType.formatType != FormatType.VideoInfo ||
                                mediaType.formatPtr == IntPtr.Zero)
                                continue;

                            var header = (VideoInfoHeader)Marshal.PtrToStructure(
                                mediaType.formatPtr, typeof(VideoInfoHeader))!;
                            int width = header.BmiHeader.Width;
                            int height = Math.Abs(header.BmiHeader.Height);
                            if (width <= 0 || height <= 0) continue;

                            double fps = header.AvgTimePerFrame > 0
                                ? 10_000_000.0 / header.AvgTimePerFrame
                                : 0;

                            formats.Add(new CaptureFormatInfo
                            {
                                Index = i,
                                Width = width,
                                Height = height,
                                Fps = Math.Round(fps, 2),
                                SubType = mediaType.subType
                            });
                        }
                        finally
                        {
                            DsUtils.FreeAMMediaType(mediaType);
                        }
                    }
                }
                finally
                {
                    Marshal.FreeCoTaskMem(capsPtr);
                }
            }
            catch
            {
                // A device that cannot report formats can still be captured
                // with its default format; return what we have.
            }
            finally
            {
                if (pin != null) Marshal.ReleaseComObject(pin);
                if (filter != null) Marshal.ReleaseComObject(filter);
            }

            return formats
                .GroupBy(f => (f.Width, f.Height, Fps: Math.Round(f.Fps)))
                .Select(g => g.OrderBy(f => SubTypeRank(f.SubType)).First())
                .OrderByDescending(f => (long)f.Width * f.Height)
                .ThenByDescending(f => f.Fps)
                .ToList();
        }

        private static int SubTypeRank(Guid subType)
        {
            // Prefer formats that convert to RGB24 cheaply; MJPEG needs a
            // full JPEG decode per frame.
            string guid = subType.ToString("D").ToUpperInvariant();
            return guid switch
            {
                "E436EB7D-524F-11CE-9F53-0020AF0BA770" => 0, // RGB24
                "E436EB7E-524F-11CE-9F53-0020AF0BA770" => 1, // RGB32
                "32595559-0000-0010-8000-00AA00389B71" => 2, // YUY2
                "3231564E-0000-0010-8000-00AA00389B71" => 3, // NV12
                "59565955-0000-0010-8000-00AA00389B71" => 4, // UYVY
                "47504A4D-0000-0010-8000-00AA00389B71" => 10, // MJPG
                _ => 5
            };
        }

        /// <summary>
        /// Pick a sensible default format: the highest FPS at 1920x1080 if
        /// offered, otherwise the best format at or below 1080p (larger
        /// frames only add conversion cost and latency to a preview),
        /// otherwise the smallest format above it.
        /// </summary>
        public static CaptureFormatInfo? ChooseDefaultFormat(IReadOnlyList<CaptureFormatInfo> formats)
        {
            if (formats.Count == 0) return null;

            var fullHd = formats
                .Where(f => f.Width == 1920 && f.Height == 1080)
                .OrderByDescending(f => f.Fps)
                .FirstOrDefault();
            if (fullHd != null) return fullHd;

            var atOrBelow = formats
                .Where(f => (long)f.Width * f.Height <= 1920L * 1080)
                .OrderByDescending(f => (long)f.Width * f.Height)
                .ThenByDescending(f => f.Fps)
                .FirstOrDefault();
            if (atOrBelow != null) return atOrBelow;

            return formats
                .OrderBy(f => (long)f.Width * f.Height)
                .ThenByDescending(f => f.Fps)
                .First();
        }

        private static IPin? FindCapturePin(IBaseFilter filter)
        {
            // Capture pin first; some devices only expose a preview pin or
            // a plain output pin. DsFindPin may throw instead of returning
            // null when a category is absent, so try each in turn.
            foreach (var find in new Func<IPin?>[]
            {
                () => DsFindPin.ByCategory(filter, PinCategory.Capture, 0),
                () => DsFindPin.ByCategory(filter, PinCategory.Preview, 0),
                () => DsFindPin.ByDirection(filter, PinDirection.Output, 0)
            })
            {
                try
                {
                    var pin = find();
                    if (pin != null) return pin;
                }
                catch
                {
                    // Try the next pin kind.
                }
            }
            return null;
        }

        // ====================================================================
        // Capture start/stop
        // ====================================================================

        /// <summary>
        /// Start capturing from the specified video device, optionally at a
        /// specific format and with an audio capture device rendered to the
        /// default audio output in the same graph.
        /// </summary>
        public bool StartCapture(CaptureDeviceInfo device,
            CaptureFormatInfo? format = null,
            CaptureDeviceInfo? audioDevice = null)
        {
            StopCapture();
            LastError = null;

            IPin? captureOutPin = null;
            IPin? grabberInPin = null;
            IPin? grabberOutPin = null;
            IPin? nullInPin = null;
            IPin? audioOutPin = null;

            try
            {
                // Create the filter graph
                _graph = (IFilterGraph2)new FilterGraph();
                _mediaControl = (IMediaControl)_graph;

                // Add the video capture device
                _captureFilter = CreateDeviceFilter(FilterCategory.VideoInputDevice, device)
                    ?? throw new InvalidOperationException(
                        $"Video device not found: {device.Name}");
                _graph.AddFilter(_captureFilter, "Capture");

                captureOutPin = FindCapturePin(_captureFilter)
                    ?? throw new InvalidOperationException(
                        $"No capture pin on: {device.Name}");

                // Apply the requested resolution/FPS before connecting, so
                // the device itself produces that format.
                if (format != null)
                    ApplyFormat(captureOutPin, format);

                // Create and configure the sample grabber (RGB24 for display)
                _sampleGrabber = (ISampleGrabber)new SampleGrabber();
                _grabberFilter = (IBaseFilter)_sampleGrabber;

                var mediaType = new AMMediaType
                {
                    majorType = MediaType.Video,
                    subType = MediaSubType.RGB24,
                    formatType = FormatType.VideoInfo
                };
                _sampleGrabber.SetMediaType(mediaType);
                DsUtils.FreeAMMediaType(mediaType);

                _graph.AddFilter(_grabberFilter, "Grabber");

                // Add null renderer (we handle display ourselves)
                _nullRenderer = (IBaseFilter)new NullRenderer();
                _graph.AddFilter(_nullRenderer, "Null Renderer");

                // Connect: Capture -> Grabber -> Null Renderer
                grabberInPin = DsFindPin.ByDirection(_grabberFilter, PinDirection.Input, 0);
                grabberOutPin = DsFindPin.ByDirection(_grabberFilter, PinDirection.Output, 0);
                nullInPin = DsFindPin.ByDirection(_nullRenderer, PinDirection.Input, 0);

                int hr = _graph.Connect(captureOutPin, grabberInPin);
                DsError.ThrowExceptionForHR(hr);
                hr = _graph.Connect(grabberOutPin, nullInPin);
                DsError.ThrowExceptionForHR(hr);

                // Get the actual video dimensions from the connected type
                var grabMediaType = new AMMediaType();
                _sampleGrabber.GetConnectedMediaType(grabMediaType);
                try
                {
                    if (grabMediaType.formatType == FormatType.VideoInfo &&
                        grabMediaType.formatPtr != IntPtr.Zero)
                    {
                        var header = (VideoInfoHeader)Marshal.PtrToStructure(
                            grabMediaType.formatPtr, typeof(VideoInfoHeader))!;
                        _width = header.BmiHeader.Width;
                        _bottomUp = header.BmiHeader.Height > 0;
                        _height = Math.Abs(header.BmiHeader.Height);
                        // RGB24 rows are DWORD-aligned.
                        _stride = ((_width * 3) + 3) & ~3;
                        lock (_frameLock)
                        {
                            _frameBuffer = new byte[_stride * _height];
                            _newFrame = false;
                        }
                    }
                }
                finally
                {
                    DsUtils.FreeAMMediaType(grabMediaType);
                }

                if (_width <= 0 || _height <= 0)
                    throw new InvalidOperationException("Could not determine the video format.");

                // Configure grabber for callback mode, no sample buffering
                _sampleGrabber.SetBufferSamples(false);
                _sampleGrabber.SetOneShot(false);
                _sampleGrabber.SetCallback(this, 1); // BufferCB mode

                // Optional audio: render the audio capture device to the
                // default audio renderer. Audio failure must not take the
                // video preview down with it.
                if (audioDevice != null)
                {
                    try
                    {
                        _audioCaptureFilter = CreateDeviceFilter(
                            FilterCategory.AudioInputDevice, audioDevice);
                        if (_audioCaptureFilter != null)
                        {
                            _graph.AddFilter(_audioCaptureFilter, "Audio Capture");
                            audioOutPin = FindCapturePin(_audioCaptureFilter);
                            if (audioOutPin != null)
                                ((IGraphBuilder)_graph).Render(audioOutPin);
                        }
                    }
                    catch
                    {
                        // Keep video running without audio.
                    }
                }

                // No reference clock: frames are presented as they arrive
                // instead of being held for synchronization. This is a
                // preview only; nothing is recorded or streamed.
                if (_graph is IMediaFilter mediaFilter)
                    mediaFilter.SetSyncSource(null);

                _fpsWindowFrames = 0;
                _fpsWindowStart = Stopwatch.GetTimestamp();
                CurrentFps = 0;

                hr = _mediaControl.Run();
                DsError.ThrowExceptionForHR(hr);
                IsCapturing = true;

                return true;
            }
            catch (Exception ex)
            {
                LastError = ex.Message;
                StopCapture();
                return false;
            }
            finally
            {
                if (captureOutPin != null) Marshal.ReleaseComObject(captureOutPin);
                if (grabberInPin != null) Marshal.ReleaseComObject(grabberInPin);
                if (grabberOutPin != null) Marshal.ReleaseComObject(grabberOutPin);
                if (nullInPin != null) Marshal.ReleaseComObject(nullInPin);
                if (audioOutPin != null) Marshal.ReleaseComObject(audioOutPin);
            }
        }

        private static void ApplyFormat(IPin capturePin, CaptureFormatInfo format)
        {
            if (capturePin is not IAMStreamConfig streamConfig) return;

            int hr = streamConfig.GetNumberOfCapabilities(out int count, out int capsSize);
            if (hr != 0 || format.Index < 0 || format.Index >= count) return;

            IntPtr capsPtr = Marshal.AllocCoTaskMem(Math.Max(capsSize, 1));
            try
            {
                hr = streamConfig.GetStreamCaps(format.Index, out AMMediaType mediaType, capsPtr);
                if (hr != 0 || mediaType == null) return;

                try
                {
                    // Best effort: if the device rejects this exact format it
                    // keeps its default and capture still starts.
                    streamConfig.SetFormat(mediaType);
                }
                finally
                {
                    DsUtils.FreeAMMediaType(mediaType);
                }
            }
            finally
            {
                Marshal.FreeCoTaskMem(capsPtr);
            }
        }

        /// <summary>Mute or unmute the rendered audio (if any).</summary>
        public void SetMuted(bool muted)
        {
            try
            {
                if (_graph is IBasicAudio basicAudio)
                    basicAudio.put_Volume(muted ? -10000 : 0);
            }
            catch
            {
                // No audio renderer in the graph; nothing to mute.
            }
        }

        /// <summary>Stop capturing and release the whole graph.</summary>
        public void StopCapture()
        {
            IsCapturing = false;
            CurrentFps = 0;

            try { _mediaControl?.Stop(); } catch { /* already stopped */ }

            if (_audioCaptureFilter != null) { Marshal.ReleaseComObject(_audioCaptureFilter); _audioCaptureFilter = null; }
            if (_nullRenderer != null) { Marshal.ReleaseComObject(_nullRenderer); _nullRenderer = null; }
            if (_grabberFilter != null) { Marshal.ReleaseComObject(_grabberFilter); _grabberFilter = null; }
            if (_captureFilter != null) { Marshal.ReleaseComObject(_captureFilter); _captureFilter = null; }
            if (_graph != null) { Marshal.ReleaseComObject(_graph); _graph = null; }

            _sampleGrabber = null;
            _mediaControl = null;

            lock (_frameLock)
            {
                _newFrame = false;
                _frameBuffer = null;
            }
            _width = 0;
            _height = 0;
        }

        // ====================================================================
        // Frame access
        // ====================================================================

        /// <summary>
        /// Copy the latest frame into <paramref name="target"/> (which must
        /// match <see cref="FrameWidth"/>x<see cref="FrameHeight"/>).
        /// Returns false when no new frame arrived since the last call.
        /// Reusing one bitmap avoids a full-frame allocation per frame.
        /// </summary>
        public bool TryCopyFrame(Bitmap target)
        {
            lock (_frameLock)
            {
                if (!_newFrame || _frameBuffer == null || _width <= 0 || _height <= 0)
                    return false;
                if (target.Width != _width || target.Height != _height)
                    return false;

                _newFrame = false;

                var bmpData = target.LockBits(
                    new Rectangle(0, 0, _width, _height),
                    System.Drawing.Imaging.ImageLockMode.WriteOnly,
                    System.Drawing.Imaging.PixelFormat.Format24bppRgb);
                try
                {
                    int rowBytes = _width * 3;
                    for (int y = 0; y < _height; y++)
                    {
                        int srcY = _bottomUp ? (_height - 1 - y) : y;
                        IntPtr destPtr = bmpData.Scan0 + (y * bmpData.Stride);
                        Marshal.Copy(_frameBuffer, srcY * _stride, destPtr, rowBytes);
                    }
                }
                finally
                {
                    target.UnlockBits(bmpData);
                }
                return true;
            }
        }

        /// <summary>
        /// Get the latest captured frame as a new Bitmap, or null if no new
        /// frame arrived. Prefer <see cref="TryCopyFrame"/> in the preview
        /// loop to avoid per-frame allocations.
        /// </summary>
        public Bitmap? GetFrame()
        {
            if (_width <= 0 || _height <= 0) return null;
            var bmp = new Bitmap(_width, _height,
                System.Drawing.Imaging.PixelFormat.Format24bppRgb);
            if (TryCopyFrame(bmp)) return bmp;
            bmp.Dispose();
            return null;
        }

        // ISampleGrabberCB.SampleCB - not used
        public int SampleCB(double sampleTime, IMediaSample pSample) => 0;

        // ISampleGrabberCB.BufferCB - called for each frame on a capture
        // thread. Keep only the latest frame; never queue.
        public int BufferCB(double sampleTime, IntPtr pBuffer, int bufferLen)
        {
            lock (_frameLock)
            {
                if (_frameBuffer == null) return 0;
                int copyLen = Math.Min(bufferLen, _frameBuffer.Length);
                Marshal.Copy(pBuffer, _frameBuffer, 0, copyLen);
                _newFrame = true;
            }

            _fpsWindowFrames++;
            long now = Stopwatch.GetTimestamp();
            double elapsed = (now - _fpsWindowStart) / (double)Stopwatch.Frequency;
            if (elapsed >= 1.0)
            {
                CurrentFps = _fpsWindowFrames / elapsed;
                _fpsWindowFrames = 0;
                _fpsWindowStart = now;
            }

            FrameReady?.Invoke();
            return 0;
        }

        public void Dispose()
        {
            if (_disposed) return;
            _disposed = true;
            StopCapture();
        }
    }

}
