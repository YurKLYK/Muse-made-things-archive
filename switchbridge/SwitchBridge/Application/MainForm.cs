using System;
using System.Collections.Generic;
using System.Drawing;
using System.Linq;
using System.Threading;
using System.Windows.Forms;

namespace SwitchBridge
{
    /// <summary>
    /// Main application window. Displays the video feed (and plays the
    /// audio) from a capture device. No external hardware beyond the
    /// capture device itself is required.
    /// </summary>
    public class MainForm : Form
    {
        private readonly VideoCaptureHandler _capture = new();

        // Current selection
        private CaptureDeviceInfo? _videoDevice;
        private CaptureDeviceInfo? _audioDevice;
        private CaptureFormatInfo? _format;
        private List<CaptureFormatInfo> _formats = new();
        private bool _audioChosenByUser;
        private bool _muted;

        // UI elements
        private readonly MenuStrip _menuStrip;
        private readonly ToolStripMenuItem _videoMenu;
        private readonly ToolStripMenuItem _audioMenu;
        private readonly ToolStripMenuItem _viewMenu;
        private readonly PictureBox _videoDisplay;
        private readonly StatusStrip _statusStrip;
        private readonly ToolStripStatusLabel _statusCapture;
        private readonly ToolStripStatusLabel _statusAudio;

        // Status refresh only; frames themselves are presented from the
        // capture callback, not polled on a timer.
        private readonly System.Windows.Forms.Timer _statusTimer;

        // Reused display bitmap + "a present is already queued" flag so a
        // busy UI drops frames instead of accumulating latency.
        private Bitmap? _displayBitmap;
        private int _presentPending;

        private bool _isFullscreen;
        private FormWindowState _prevWindowState;
        private FormBorderStyle _prevBorderStyle;
        private Rectangle _prevBounds;

        public MainForm()
        {
            // Form setup
            Text = "SwitchBridge";
            Size = new Size(960, 600);
            StartPosition = FormStartPosition.CenterScreen;
            MinimumSize = new Size(640, 400);
            BackColor = Color.Black;
            KeyPreview = true;

            // Menu strip
            _menuStrip = new MenuStrip();

            var fileMenu = new ToolStripMenuItem("File");
            fileMenu.DropDownItems.Add("Exit", null, (s, e) => Close());
            _menuStrip.Items.Add(fileMenu);

            // Video menu (devices + resolution/FPS, populated dynamically)
            _videoMenu = new ToolStripMenuItem("Video");
            _videoMenu.DropDownOpening += VideoMenu_Opening;
            _menuStrip.Items.Add(_videoMenu);

            // Audio menu (audio input devices, populated dynamically)
            _audioMenu = new ToolStripMenuItem("Audio");
            _audioMenu.DropDownOpening += AudioMenu_Opening;
            _menuStrip.Items.Add(_audioMenu);

            // View menu (fullscreen / always on top)
            _viewMenu = new ToolStripMenuItem("View");
            _viewMenu.DropDownOpening += ViewMenu_Opening;
            _menuStrip.Items.Add(_viewMenu);

            MainMenuStrip = _menuStrip;
            Controls.Add(_menuStrip);

            // Video display
            _videoDisplay = new PictureBox
            {
                Dock = DockStyle.Fill,
                SizeMode = PictureBoxSizeMode.Zoom,
                BackColor = Color.Black
            };
            _videoDisplay.DoubleClick += (s, e) => ToggleFullscreen();
            Controls.Add(_videoDisplay);
            _videoDisplay.BringToFront();

            // Status strip
            _statusStrip = new StatusStrip();
            _statusCapture = new ToolStripStatusLabel("Capture: None")
            {
                Spring = true,
                TextAlign = ContentAlignment.MiddleLeft
            };
            _statusAudio = new ToolStripStatusLabel("Audio: None")
            {
                Spring = false
            };
            _statusStrip.Items.AddRange(new ToolStripItem[]
            {
                _statusCapture, _statusAudio
            });
            Controls.Add(_statusStrip);

            _statusTimer = new System.Windows.Forms.Timer { Interval = 500 };
            _statusTimer.Tick += (s, e) => UpdateStatusBar();

            _capture.FrameReady += OnFrameReady;

            KeyDown += MainForm_KeyDown;
            FormClosing += MainForm_FormClosing;
        }

        protected override void OnLoad(EventArgs e)
        {
            base.OnLoad(e);
            _statusTimer.Start();
            UpdateStatusBar();
        }

        // ====================================================================
        // Frame presentation (event-driven, latest frame only)
        // ====================================================================

        private void OnFrameReady()
        {
            // Called on a capture thread. Queue at most one present; if the
            // UI has not consumed the previous one yet, this frame simply
            // replaces it in the capture buffer (no queue, no added delay).
            if (Interlocked.Exchange(ref _presentPending, 1) != 0) return;
            if (IsDisposed || !IsHandleCreated)
            {
                Interlocked.Exchange(ref _presentPending, 0);
                return;
            }

            try
            {
                BeginInvoke(PresentFrame);
            }
            catch (InvalidOperationException)
            {
                Interlocked.Exchange(ref _presentPending, 0);
            }
        }

        private void PresentFrame()
        {
            Interlocked.Exchange(ref _presentPending, 0);
            if (!_capture.IsCapturing) return;

            int width = _capture.FrameWidth;
            int height = _capture.FrameHeight;
            if (width <= 0 || height <= 0) return;

            if (_displayBitmap == null ||
                _displayBitmap.Width != width || _displayBitmap.Height != height)
            {
                var old = _displayBitmap;
                _displayBitmap = new Bitmap(width, height,
                    System.Drawing.Imaging.PixelFormat.Format24bppRgb);
                _videoDisplay.Image = _displayBitmap;
                old?.Dispose();
            }

            if (_capture.TryCopyFrame(_displayBitmap))
                _videoDisplay.Invalidate();
        }

        // ====================================================================
        // Capture control
        // ====================================================================

        private void StartSelectedCapture()
        {
            if (_videoDevice == null) return;

            if (!_capture.StartCapture(_videoDevice, _format, _audioDevice))
            {
                string reason = _capture.LastError ?? "unknown error";
                MessageBox.Show(
                    $"Failed to start capture from:\n{_videoDevice.Name}\n\n{reason}",
                    "Capture Error", MessageBoxButtons.OK, MessageBoxIcon.Error);
            }
            else
            {
                _capture.SetMuted(_muted);
            }

            UpdateStatusBar();
        }

        private void StopCapture()
        {
            _capture.StopCapture();
            _videoDisplay.Image = null;
            _displayBitmap?.Dispose();
            _displayBitmap = null;
            UpdateStatusBar();
        }

        private void SelectVideoDevice(CaptureDeviceInfo device)
        {
            _videoDevice = device;
            _formats = VideoCaptureHandler.GetFormats(device);
            _format = VideoCaptureHandler.ChooseDefaultFormat(_formats);

            if (!_audioChosenByUser)
                _audioDevice = FindMatchingAudioDevice(device);

            StartSelectedCapture();
        }

        /// <summary>
        /// Many capture cards expose a matching audio input. Only auto-pick
        /// one when the names share a distinctive word, so an unrelated
        /// microphone is never opened (and played back) by surprise.
        /// </summary>
        private static CaptureDeviceInfo? FindMatchingAudioDevice(CaptureDeviceInfo videoDevice)
        {
            var generic = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
            {
                "usb", "video", "audio", "capture", "camera", "device",
                "hdmi", "input", "output", "digital", "the", "for"
            };

            static HashSet<string> Tokens(string name) => new(
                name.Split(new[] { ' ', '-', '_', '(', ')', '[', ']' },
                        StringSplitOptions.RemoveEmptyEntries),
                StringComparer.OrdinalIgnoreCase);

            var videoTokens = Tokens(videoDevice.Name);
            videoTokens.ExceptWith(generic);
            if (videoTokens.Count == 0) return null;

            foreach (var audio in VideoCaptureHandler.GetAudioDevices())
            {
                var audioTokens = Tokens(audio.Name);
                audioTokens.ExceptWith(generic);
                if (audioTokens.Overlaps(videoTokens))
                    return audio;
            }
            return null;
        }

        private void UpdateStatusBar()
        {
            if (_capture.IsCapturing && _videoDevice != null)
            {
                string fps = _capture.CurrentFps > 0
                    ? $" @ {_capture.CurrentFps:0.#} fps"
                    : _format is { Fps: > 0 } ? $" @ {_format.Fps:0.##} fps" : "";
                _statusCapture.Text =
                    $"Capture: {_videoDevice.Name}  {_capture.FrameWidth}x{_capture.FrameHeight}{fps}";
                _statusCapture.ForeColor = Color.Green;
            }
            else
            {
                _statusCapture.Text = "Capture: None (Video menu to select a device)";
                _statusCapture.ForeColor = Color.Gray;
            }

            _statusAudio.Text = _audioDevice == null
                ? "Audio: None"
                : $"Audio: {_audioDevice.Name}{(_muted ? " (muted)" : "")}";
            _statusAudio.ForeColor = _audioDevice == null ? Color.Gray : Color.Green;
        }

        // ====================================================================
        // Video menu - device and format selection
        // ====================================================================

        private void VideoMenu_Opening(object? sender, EventArgs e)
        {
            _videoMenu.DropDownItems.Clear();

            var devices = VideoCaptureHandler.GetDevices();
            if (devices.Count == 0)
            {
                _videoMenu.DropDownItems.Add(new ToolStripMenuItem("No capture devices found")
                {
                    Enabled = false
                });
            }
            else
            {
                foreach (var device in devices)
                {
                    var dev = device;
                    var item = new ToolStripMenuItem(device.Name)
                    {
                        Checked = _videoDevice != null &&
                                  dev.DevicePath == _videoDevice.DevicePath &&
                                  dev.Index == _videoDevice.Index
                    };
                    item.Click += (s, ev) => SelectVideoDevice(dev);
                    _videoMenu.DropDownItems.Add(item);
                }
            }

            // Resolution / FPS submenu for the selected device
            _videoMenu.DropDownItems.Add(new ToolStripSeparator());
            var formatMenu = new ToolStripMenuItem("Resolution / FPS");
            if (_videoDevice == null)
            {
                formatMenu.DropDownItems.Add(new ToolStripMenuItem("Select a device first")
                {
                    Enabled = false
                });
            }
            else if (_formats.Count == 0)
            {
                formatMenu.DropDownItems.Add(new ToolStripMenuItem("Device default only")
                {
                    Enabled = false
                });
            }
            else
            {
                foreach (var format in _formats)
                {
                    var fmt = format;
                    var item = new ToolStripMenuItem(format.ToString())
                    {
                        Checked = _format != null && fmt.Index == _format.Index
                    };
                    item.Click += (s, ev) =>
                    {
                        _format = fmt;
                        StartSelectedCapture();
                    };
                    formatMenu.DropDownItems.Add(item);
                }
            }
            _videoMenu.DropDownItems.Add(formatMenu);

            if (_capture.IsCapturing)
            {
                _videoMenu.DropDownItems.Add(new ToolStripSeparator());
                var stop = new ToolStripMenuItem("Stop Capture");
                stop.Click += (s, ev) => StopCapture();
                _videoMenu.DropDownItems.Add(stop);
            }
        }

        // ====================================================================
        // Audio menu - audio input device selection
        // ====================================================================

        private void AudioMenu_Opening(object? sender, EventArgs e)
        {
            _audioMenu.DropDownItems.Clear();

            var none = new ToolStripMenuItem("None")
            {
                Checked = _audioDevice == null
            };
            none.Click += (s, ev) =>
            {
                _audioDevice = null;
                _audioChosenByUser = true;
                if (_capture.IsCapturing) StartSelectedCapture();
                UpdateStatusBar();
            };
            _audioMenu.DropDownItems.Add(none);
            _audioMenu.DropDownItems.Add(new ToolStripSeparator());

            var devices = VideoCaptureHandler.GetAudioDevices();
            if (devices.Count == 0)
            {
                _audioMenu.DropDownItems.Add(new ToolStripMenuItem("No audio devices found")
                {
                    Enabled = false
                });
            }
            else
            {
                foreach (var device in devices)
                {
                    var dev = device;
                    var item = new ToolStripMenuItem(device.Name)
                    {
                        Checked = _audioDevice != null &&
                                  dev.DevicePath == _audioDevice.DevicePath &&
                                  dev.Index == _audioDevice.Index
                    };
                    item.Click += (s, ev) =>
                    {
                        _audioDevice = dev;
                        _audioChosenByUser = true;
                        if (_capture.IsCapturing) StartSelectedCapture();
                        UpdateStatusBar();
                    };
                    _audioMenu.DropDownItems.Add(item);
                }
            }

            _audioMenu.DropDownItems.Add(new ToolStripSeparator());
            var mute = new ToolStripMenuItem("Mute")
            {
                Checked = _muted
            };
            mute.Click += (s, ev) =>
            {
                _muted = !_muted;
                _capture.SetMuted(_muted);
                UpdateStatusBar();
            };
            _audioMenu.DropDownItems.Add(mute);
        }

        // ====================================================================
        // View menu - fullscreen / always on top
        // ====================================================================

        private void ViewMenu_Opening(object? sender, EventArgs e)
        {
            _viewMenu.DropDownItems.Clear();

            var fullscreen = new ToolStripMenuItem("Fullscreen")
            {
                Checked = _isFullscreen,
                ShortcutKeyDisplayString = "F11"
            };
            fullscreen.Click += (s, ev) => ToggleFullscreen();
            _viewMenu.DropDownItems.Add(fullscreen);

            var topMost = new ToolStripMenuItem("Always on Top")
            {
                Checked = TopMost
            };
            topMost.Click += (s, ev) => TopMost = !TopMost;
            _viewMenu.DropDownItems.Add(topMost);
        }

        private void MainForm_KeyDown(object? sender, KeyEventArgs e)
        {
            if (e.KeyCode == Keys.F11 || e.KeyCode == Keys.Escape)
            {
                // Escape only leaves fullscreen; F11 toggles both ways.
                if (e.KeyCode == Keys.F11 || _isFullscreen)
                    ToggleFullscreen();
                e.Handled = true;
            }
        }

        private void ToggleFullscreen()
        {
            if (_isFullscreen)
            {
                FormBorderStyle = _prevBorderStyle;
                WindowState = _prevWindowState;
                if (_prevWindowState == FormWindowState.Normal)
                    Bounds = _prevBounds;
                _menuStrip.Visible = true;
                _statusStrip.Visible = true;
            }
            else
            {
                _prevWindowState = WindowState;
                _prevBorderStyle = FormBorderStyle;
                _prevBounds = Bounds;

                _menuStrip.Visible = false;
                _statusStrip.Visible = false;
                FormBorderStyle = FormBorderStyle.None;
                WindowState = FormWindowState.Maximized;
            }

            _isFullscreen = !_isFullscreen;
        }

        // ====================================================================
        // Cleanup
        // ====================================================================

        private void MainForm_FormClosing(object? sender, FormClosingEventArgs e)
        {
            _statusTimer.Stop();
            _capture.FrameReady -= OnFrameReady;
            _capture.Dispose();
            _displayBitmap?.Dispose();
        }
    }
}
