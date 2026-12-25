#include "mf_capture.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <atomic>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <limits>
#include <mutex>
#include <new>
#include <sstream>
#include <utility>

namespace whiskey {
namespace {

using Microsoft::WRL::ComPtr;

std::string hresult(const char* operation, HRESULT hr) {
    std::ostringstream s;
    s << operation << " failed (HRESULT 0x" << std::hex
      << std::uppercase << std::setw(8) << std::setfill('0')
      << static_cast<std::uint32_t>(hr) << ')';
    return s.str();
}

struct MfRuntime {
    bool com_owned = false;
    bool started = false;

    bool start(std::string& error) {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(com) && com != RPC_E_CHANGED_MODE) {
            error = hresult("CoInitializeEx", com);
            return false;
        }
        com_owned = SUCCEEDED(com);
        const HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
        started = SUCCEEDED(hr);
        if (!started) error = hresult("MFStartup", hr);
        return started;
    }

    ~MfRuntime() {
        if (started) MFShutdown();
        if (com_owned) CoUninitialize();
    }
};

struct Activations {
    IMFActivate** list = nullptr;
    UINT32 count = 0;
    ~Activations() {
        if (list) {
            for (UINT32 i = 0; i < count; ++i) {
                if (list[i]) list[i]->Release();
            }
            CoTaskMemFree(list);
        }
    }

    HRESULT enumerate() {
        ComPtr<IMFAttributes> attrs;
        HRESULT hr = MFCreateAttributes(attrs.GetAddressOf(), 1);
        if (SUCCEEDED(hr)) {
            hr = attrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,
                                MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
        }
        if (SUCCEEDED(hr)) {
            hr = MFEnumDeviceSources(attrs.Get(), &list, &count);
        }
        return hr;
    }
};

// One outstanding asynchronous read keeps latency bounded and lets the capture
// worker periodically check its stop flag even when the device supplies no data.
class ReaderCallback : public IMFSourceReaderCallback {
public:
    struct Result {
        HRESULT status = S_OK;
        DWORD flags = 0;
        LONGLONG pts = 0;
        ComPtr<IMFSample> sample;
    };

    STDMETHODIMP QueryInterface(REFIID iid, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IMFSourceReaderCallback)) {
            *object = static_cast<IMFSourceReaderCallback*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG n = --refs_;
        if (!n) delete this;
        return n;
    }

    STDMETHODIMP OnReadSample(HRESULT status, DWORD, DWORD flags,
                              LONGLONG pts, IMFSample* sample) override {
        {
            std::lock_guard lock(mutex_);
            result_.status = status;
            result_.flags = flags;
            result_.pts = pts;
            result_.sample = sample;
            pending_ = false;
            ready_ = true;
        }
        changed_.notify_one();
        return S_OK;
    }

    STDMETHODIMP OnFlush(DWORD) override {
        {
            std::lock_guard lock(mutex_);
            result_ = {};
            result_.status = E_ABORT;
            pending_ = false;
            ready_ = true;
        }
        changed_.notify_one();
        return S_OK;
    }
    STDMETHODIMP OnEvent(DWORD, IMFMediaEvent*) override { return S_OK; }

    bool begin_if_idle() {
        std::lock_guard lock(mutex_);
        if (pending_ || ready_) return false;
        pending_ = true;
        return true;
    }

    void fail_request(HRESULT hr) {
        {
            std::lock_guard lock(mutex_);
            result_ = {};
            result_.status = hr;
            pending_ = false;
            ready_ = true;
        }
        changed_.notify_one();
    }

    bool wait_until(std::chrono::steady_clock::time_point deadline,
                    Result& result) {
        std::unique_lock lock(mutex_);
        if (!changed_.wait_until(lock, deadline, [this] { return ready_; })) {
            return false;
        }
        result = std::move(result_);
        result_ = {};
        ready_ = false;
        return true;
    }

private:
    std::atomic<ULONG> refs_{1};
    std::mutex mutex_;
    std::condition_variable changed_;
    bool pending_ = false;
    bool ready_ = false;
    Result result_;
};

struct VideoLayout {
    UINT32 width = 0;
    UINT32 height = 0;
    LONG default_stride = 0;
};

HRESULT get_layout(IMFSourceReader* reader, VideoLayout& layout) {
    ComPtr<IMFMediaType> type;
    HRESULT hr = reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,
                                              type.GetAddressOf());
    if (FAILED(hr)) return hr;
    GUID subtype{};
    hr = type->GetGUID(MF_MT_SUBTYPE, &subtype);
    if (FAILED(hr)) return hr;
    if (subtype != MFVideoFormat_RGB32) return MF_E_INVALIDMEDIATYPE;
    hr = MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &layout.width,
                            &layout.height);
    if (FAILED(hr)) return hr;
    // Refuse malformed and unreasonable formats before size arithmetic/allocation.
    if (!layout.width || !layout.height || layout.width > 8192 ||
        layout.height > 8192) {
        return E_INVALIDARG;
    }
    UINT32 encoded_stride = 0;
    hr = type->GetUINT32(MF_MT_DEFAULT_STRIDE, &encoded_stride);
    if (SUCCEEDED(hr)) {
        layout.default_stride = std::bit_cast<LONG>(encoded_stride);
    } else {
        hr = MFGetStrideForBitmapInfoHeader(MFVideoFormat_RGB32.Data1,
                                           layout.width,
                                           &layout.default_stride);
        if (FAILED(hr)) return hr;
    }
    return S_OK;
}

std::uint64_t abs_pitch(LONG pitch) {
    return static_cast<std::uint64_t>(pitch < 0 ?
        -static_cast<std::int64_t>(pitch) : pitch);
}

bool copy_rows(const BYTE* top, LONG pitch, const VideoLayout& layout,
               Frame& frame) {
    const std::size_t row_bytes = static_cast<std::size_t>(layout.width) * 4;
    if (!top || abs_pitch(pitch) < row_bytes) return false;
    for (UINT32 row = 0; row < layout.height; ++row) {
        const auto* src = top + static_cast<std::ptrdiff_t>(row) * pitch;
        auto* dst = frame.bgra.data() + static_cast<std::size_t>(row) * row_bytes;
        std::memcpy(dst, src, row_bytes);
        // MFVideoFormat_RGB32 is RGBX/BGRX in memory; X is undefined, not alpha.
        for (std::size_t x = 3; x < row_bytes; x += 4) dst[x] = 255;
    }
    return true;
}

bool copy_frame(IMFSample* sample, const VideoLayout& layout, Frame& out,
                LONGLONG pts, std::string& error) {
    Frame next{};
    next.width = layout.width;
    next.height = layout.height;
    next.pts100ns = static_cast<std::int64_t>(pts);
    try {
        next.bgra.resize(static_cast<std::size_t>(layout.width) * layout.height * 4);
    } catch (const std::bad_alloc&) {
        error = "Insufficient memory for capture frame";
        return false;
    }

    ComPtr<IMFMediaBuffer> buffer;
    DWORD count = 0;
    HRESULT hr = sample->GetBufferCount(&count);
    if (FAILED(hr)) {
        error = hresult("GetBufferCount", hr);
        return false;
    }
    hr = count == 1 ? sample->GetBufferByIndex(0, buffer.GetAddressOf())
                    : sample->ConvertToContiguousBuffer(buffer.GetAddressOf());
    if (FAILED(hr)) {
        error = hresult("Get video media buffer", hr);
        return false;
    }

    // Prefer a 2-D read lock, preserving the actual pitch and orientation.
    // Lock2DSize additionally exposes allocation bounds for validation.
    ComPtr<IMF2DBuffer2> two_d2;
    if (SUCCEEDED(buffer.As(&two_d2))) {
        BYTE* top = nullptr;
        BYTE* base = nullptr;
        LONG pitch = 0;
        DWORD length = 0;
        hr = two_d2->Lock2DSize(MF2DBuffer_LockFlags_Read, &top, &pitch,
                                &base, &length);
        if (SUCCEEDED(hr)) {
            const std::uint64_t row_bytes = std::uint64_t{layout.width} * 4;
            const auto displacement = abs_pitch(pitch) * (layout.height - 1);
            const auto base_address = reinterpret_cast<std::uintptr_t>(base);
            const auto top_address = reinterpret_cast<std::uintptr_t>(top);
            const auto offset = top_address >= base_address ?
                static_cast<std::uint64_t>(top_address - base_address) :
                std::numeric_limits<std::uint64_t>::max();
            bool valid = top && base && offset <= length && row_bytes <= length &&
                         abs_pitch(pitch) >= row_bytes;
            if (valid && pitch < 0) {
                valid = offset >= displacement && offset <= length - row_bytes;
            } else if (valid) {
                valid = displacement <= length - row_bytes &&
                    offset <= length - row_bytes - displacement;
            }
            const bool copied = valid && copy_rows(top, pitch, layout, next);
            two_d2->Unlock2D();
            if (!copied) {
                error = "Capture surface has invalid stride or bounds";
                return false;
            }
            out = std::move(next);
            return true;
        }
    }

    ComPtr<IMF2DBuffer> two_d;
    if (SUCCEEDED(buffer.As(&two_d))) {
        BYTE* top = nullptr;
        LONG pitch = 0;
        hr = two_d->Lock2D(&top, &pitch);
        if (SUCCEEDED(hr)) {
            const bool copied = copy_rows(top, pitch, layout, next);
            two_d->Unlock2D();
            if (!copied) {
                error = "Capture surface has invalid stride";
                return false;
            }
            out = std::move(next);
            return true;
        }
    }

    // Contiguous RGB32: Lock returns the first byte in memory, not necessarily
    // the top row. Use negotiated signed default stride for bottom-up RGB.
    BYTE* base = nullptr;
    DWORD length = 0;
    hr = buffer->Lock(&base, nullptr, &length);
    if (FAILED(hr)) {
        error = hresult("IMFMediaBuffer::Lock", hr);
        return false;
    }
    const LONG pitch = layout.default_stride;
    const auto stride = abs_pitch(pitch);
    const auto displacement = stride * (layout.height - 1);
    const auto row_bytes = std::uint64_t{layout.width} * 4;
    bool valid = base && stride >= row_bytes &&
                 displacement + row_bytes <= length;
    const BYTE* top = valid && pitch < 0 ? base + displacement : base;
    const bool copied = valid && copy_rows(top, pitch, layout, next);
    buffer->Unlock();
    if (!copied) {
        error = "Capture buffer length or stride does not match media format";
        return false;
    }
    out = std::move(next);
    return true;
}

} // namespace

struct MfCapture::Impl {
    // Declared first; released last, after reader/callback COM objects.
    MfRuntime runtime;
    ComPtr<ReaderCallback> callback;
    ComPtr<IMFSourceReader> reader;
    VideoLayout layout;
};

MfCapture::MfCapture() = default;
MfCapture::~MfCapture() = default;

std::vector<std::wstring> MfCapture::enumerate() {
    MfRuntime runtime;
    std::string ignored;
    if (!runtime.start(ignored)) return {};

    Activations devices;
    if (FAILED(devices.enumerate())) return {};

    std::vector<std::wstring> names;
    names.reserve(devices.count);
    for (UINT32 i = 0; i < devices.count; ++i) {
        WCHAR* raw = nullptr;
        UINT32 chars = 0;
        if (SUCCEEDED(devices.list[i]->GetAllocatedString(
                MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &raw, &chars)) && raw) {
            names.emplace_back(raw, chars);
        } else {
            names.emplace_back(L"Video capture device " + std::to_wstring(i));
        }
        CoTaskMemFree(raw);
    }
    return names;
}

bool MfCapture::open(std::size_t index, std::string& error) {
    close();
    error.clear();
    auto impl = std::make_unique<Impl>();
    if (!impl->runtime.start(error)) return false;

    Activations devices;
    HRESULT hr = devices.enumerate();
    if (FAILED(hr)) {
        error = hresult("MFEnumDeviceSources", hr);
        return false;
    }
    if (index >= devices.count) {
        error = "Video capture device index is out of range";
        return false;
    }

    ComPtr<IMFMediaSource> source;
    hr = devices.list[index]->ActivateObject(IID_PPV_ARGS(source.GetAddressOf()));
    if (FAILED(hr)) {
        error = hresult("Activate capture device", hr);
        return false;
    }

    auto* callback = new (std::nothrow) ReaderCallback;
    if (!callback) {
        source->Shutdown();
        error = "Unable to allocate Media Foundation callback";
        return false;
    }
    impl->callback.Attach(callback);
    ComPtr<IMFAttributes> attrs;
    hr = MFCreateAttributes(attrs.GetAddressOf(), 2);
    if (SUCCEEDED(hr)) {
        hr = attrs->SetUnknown(MF_SOURCE_READER_ASYNC_CALLBACK,
                               impl->callback.Get());
    }
    if (SUCCEEDED(hr)) {
        hr = attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    }
    if (SUCCEEDED(hr)) {
        hr = MFCreateSourceReaderFromMediaSource(source.Get(), attrs.Get(),
                                                  impl->reader.GetAddressOf());
    }
    if (FAILED(hr)) {
        source->Shutdown();
        error = hresult("Create asynchronous source reader", hr);
        return false;
    }

    hr = impl->reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
    if (SUCCEEDED(hr)) {
        hr = impl->reader->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM,
                                               TRUE);
    }
    ComPtr<IMFMediaType> rgb;
    if (SUCCEEDED(hr)) hr = MFCreateMediaType(rgb.GetAddressOf());
    if (SUCCEEDED(hr)) hr = rgb->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    if (SUCCEEDED(hr)) hr = rgb->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    if (SUCCEEDED(hr)) {
        hr = impl->reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,
                                               nullptr, rgb.Get());
    }
    if (SUCCEEDED(hr)) hr = get_layout(impl->reader.Get(), impl->layout);
    if (FAILED(hr)) {
        error = hresult("Negotiate RGB32 capture format", hr);
        return false;
    }

    impl_ = std::move(impl);
    return true;
}

bool MfCapture::read(Frame& out, std::string& error) {
    error.clear();
    if (!impl_) {
        error = "Capture is not open";
        return false;
    }
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::seconds(1);
    while (std::chrono::steady_clock::now() < deadline) {
        if (impl_->callback->begin_if_idle()) {
            const HRESULT hr = impl_->reader->ReadSample(
                MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0,
                nullptr, nullptr, nullptr, nullptr);
            if (FAILED(hr)) impl_->callback->fail_request(hr);
        }

        ReaderCallback::Result result;
        if (!impl_->callback->wait_until(deadline, result)) break;
        if (FAILED(result.status)) {
            error = hresult("Media Foundation ReadSample", result.status);
            return false;
        }
        if (result.flags & MF_SOURCE_READERF_ERROR) {
            error = "Media Foundation source reader signaled an error";
            return false;
        }
        if (result.flags & MF_SOURCE_READERF_ENDOFSTREAM) {
            error = "Capture source reached end of stream";
            return false;
        }
        if (result.flags & (MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED |
                            MF_SOURCE_READERF_NATIVEMEDIATYPECHANGED)) {
            const HRESULT hr = get_layout(impl_->reader.Get(), impl_->layout);
            if (FAILED(hr)) {
                error = hresult("Capture media format changed", hr);
                return false;
            }
        }
        if (result.sample) {
            return copy_frame(result.sample.Get(), impl_->layout, out,
                              result.pts, error);
        }
        // Stream ticks and media type notifications need not contain a frame.
    }
    error = "Capture timeout (no video sample for one second)";
    return false;
}

void MfCapture::close() noexcept {
    // Releasing the Source Reader shuts down the activated source by default,
    // including any outstanding read. There is no synchronous wait in read().
    impl_.reset();
}

} // namespace whiskey
