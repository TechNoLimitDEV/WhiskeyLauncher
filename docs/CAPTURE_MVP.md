# Media Foundation capture (MVP)

On Windows, `MfCapture::enumerate()` lists Media Foundation video capture devices
by friendly name in enumeration order. `open(index, error)` activates the
chosen device and requests decoded RGB32 from an asynchronous Source Reader.
Call `open/read/close` on a dedicated single capture worker thread. The index
is not a persistent device identifier; re-enumerate after a hotplug.

The initial negotiation uses the device/driver's default video mode, rather
than forcing a particular resolution or refresh rate. Frame dimensions are
read back from Media Foundation and refreshed on format changes. Each returned
frame has a 100-ns source PTS, top-down BGRA8 byte layout (opaque alpha),
and dimensions. Signed stride and padded surfaces are handled through the
Media Foundation 2-D buffer APIs where available. Failed reads leave the
previous output frame unchanged.

There is one asynchronous outstanding sample request. Waiting for new callback
data is limited to one second. A timeout does not queue another outstanding
request. The caller can retry or reopen the capture device and report the
failure. Individual Media Foundation calls, particularly driver activation or
shutdown, can still block if a vendor driver misbehaves; this does not promise
hard-real-time cancellation of device drivers.

Build with a current Windows 10/11 SDK, C++20 and the import libraries
`mfplat.lib`, `mf.lib`, `mfreadwrite.lib`, `mfuuid.lib`, and `ole32.lib`.

This is a CPU-copy SDR baseline, not a claimed zero-copy or HDR capture path.
Media Foundation software video processing may convert incoming YUV to RGB32,
but actual modes and throughput depend on the driver and capture hardware.
Do not declare specific Elgato, AVerMedia, Blackmagic or UVC devices verified
until hardware tests are performed. Explicit native mode selection, GPU
surface import, P010/HDR metadata, audio synchronization, DX12/D3D11
interop, and professional vendor backends are separate future work.
The capture path neither bypasses nor attempts to decode HDCP.

## Official API references

- [Enumerating capture devices](https://learn.microsoft.com/en-us/windows/win32/medfound/enumerating-video-capture-devices)
- [Asynchronous Source Reader](https://learn.microsoft.com/en-us/windows/win32/medfound/using-the-source-reader-in-asynchronous-mode)
- [Source Reader video processing](https://learn.microsoft.com/en-us/windows/win32/medfound/mf-source-reader-enable-video-processing)
- [Uncompressed buffers and stride](https://learn.microsoft.com/en-us/windows/win32/medfound/uncompressed-video-buffers)
- [IMF2DBuffer2::Lock2DSize](https://learn.microsoft.com/en-us/windows/win32/api/mfobjects/nf-mfobjects-imf2dbuffer2-lock2dsize)
