// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// MusicPlayer3 core -- AudioOutput implemented on top of miniaudio.
//
// Why miniaudio: it is the only audio device layer that covers WASAPI (Windows)
// and AAudio / OpenSL ES (Android) behind one API, it is a single vendored
// header under public domain / MIT-0, and it keeps "talk to the sound card"
// out of our own maintenance burden.  What it does NOT give us is the exact
// semantics of our AudioOutput contract, so this file is mostly about closing
// three gaps:
//
//   1. "Shared and BitPerfect honour the format exactly, or fail."
//      miniaudio happily resamples behind your back.  We therefore compare the
//      device's *internal* geometry with what we asked for after init() and
//      tear the device down again if they differ.  Silent resampling is worse
//      than an error: the caller believes it is listening to untouched samples.
//
//   2. "BitPerfect must never be silently downgraded."
//      WASAPI exclusive in miniaudio always opens at the device's native mix
//      format (it reads PKEY_AudioEngine_DeviceFormat), so a 44.1 kHz file on a
//      48 kHz endpoint CANNOT be bit perfect through this backend.  We detect
//      exactly that and fail the open.  (A true per-track bit-perfect path needs
//      raw IAudioClient::IsFormatSupported negotiation; that is a separate,
//      larger job and deliberately not pretended here.)
//
//   3. "flush() discards everything queued in the device buffer."
//      Neither miniaudio nor WASAPI offers such a call -- frames already given
//      to the driver will play out.  We implement it as stop() -> start(), which
//      guarantees no *further* stale frames are pulled from the mixer, at the
//      cost of one short gap.  That trade was agreed on: a seek is allowed a
//      click, an audible ghost of the pre-seek audio is not.

#include "ma_defines.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "miniaudio.h"

// The endpoint watcher below talks to WASAPI's device enumerator directly.
// miniaudio deliberately keeps its own hand-written COM declarations (they are
// inside `#if 0` in its source), so the SDK headers do not clash with anything.
#if defined(_WIN32) && defined(MA_HAS_WASAPI)
#include <objbase.h>
#include <mmdeviceapi.h>
#define MP3_HAVE_ENDPOINT_WATCHER 1

// mingw's headers only *declare* these GUIDs (`DEFINE_GUID` without INITGUID),
// and the uuid import library does not export them either, so we carry our own
// copies.  INITGUID cannot be used here: miniaudio already pulled in guiddef.h
// through windows.h, so the macro has long since expanded.
namespace {
const GUID kEnumeratorClassId = {
    0xbcde0395, 0xe52f, 0x467c, {0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e}};
const GUID kEnumeratorInterfaceId = {
    0xa95664d2, 0x9614, 0x4f35, {0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6}};
const GUID kNotificationClientInterfaceId = {
    0x7991eec9, 0x7e89, 0x4d85, {0x83, 0x90, 0x6c, 0x70, 0x3c, 0xec, 0x60, 0xc0}};
}  // namespace
#endif
#include "mp3/audio_format.h"
#include "mp3/audio_output.h"
#include "mp3/core.h"

#include "ma_output.h"

namespace mp3::detail {
namespace {

#if defined(MP3_HAVE_ENDPOINT_WATCHER)

// ---------------------------------------------------------------------------
// Endpoint watcher
//
// WASAPI can take the endpoint away from us at any time and there is no way to
// find out through miniaudio:
//
//   - unplugging the headphones makes miniaudio stop the device internally
//     (`ma_IMMNotificationClient_OnDeviceStateChanged` calls ma_device_stop),
//     but `ma_device_stop__wasapi_nolock()` ends in `return MA_SUCCESS` and
//     never raises the `stopped` notification -- so the layer above keeps
//     believing it is playing;
//   - a failed re-route (`ma_device_reroute__wasapi()`) only logs a line and
//     returns the error, again without notifying anybody.
//
// The result is a stream bound to an endpoint that no longer exists: every
// start() fails with MA_UNAVAILABLE, which the user sees as
// "Cannot start playback: Resource unavailable" with no way out but picking
// another track (which happens to reopen the device).
//
// So we listen to the system ourselves.  Two events matter:
//
//   OnDefaultDeviceChanged(eRender, eConsole)  the headphones were plugged in
//                                              and became the default, or the
//                                              user switched output in the
//                                              control panel
//   OnDeviceStateChanged / OnDeviceRemoved     the endpoint we are bound to
//                                              went away or came back
//
// eConsole is not a guess: miniaudio opens its stream with role = ma_eConsole.
// Both are filtered against the id we are actually using, so plugging in a USB
// microphone (a capture endpoint) or adding a second output does not tear down
// a perfectly good stream.
//
// The callback runs on a COM worker thread.  It may only raise a flag: restart
// or uninitialise a device from there is forbidden by miniaudio's contract, and
// blocking this thread would stall device notifications for the whole system.
// ---------------------------------------------------------------------------

// IMMNotificationClient is a COM interface, so it has no virtual destructor and
// we must not pretend it does.  This class is `final` and only ever deleted
// through its own type (see Release()), so the warning is noise here.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnon-virtual-dtor"

class EndpointWatcher final : public IMMNotificationClient {
public:
    EndpointWatcher() = default;

    ~EndpointWatcher() { stop(); }

    EndpointWatcher(const EndpointWatcher&) = delete;
    EndpointWatcher& operator=(const EndpointWatcher&) = delete;

    /// Create the enumerator and subscribe.  Returns false when the system will
    /// not have us, in which case the caller falls back to the play() failure
    /// path (which still recovers, just later).
    bool start(std::function<void()> on_change)
    {
        if (enumerator_ != nullptr) return true;

        const HRESULT created =
            CoCreateInstance(kEnumeratorClassId, nullptr, CLSCTX_ALL,
                             kEnumeratorInterfaceId,
                             reinterpret_cast<void**>(&enumerator_));
        if (FAILED(created) || enumerator_ == nullptr) {
            enumerator_ = nullptr;
            return false;
        }

        // Assigned before registering, so a callback can never observe an empty
        // function object.
        {
            std::lock_guard<std::mutex> lock(on_change_mutex_);
            on_change_ = std::move(on_change);
        }

        const HRESULT registered =
            enumerator_->RegisterEndpointNotificationCallback(this);
        if (FAILED(registered)) {
            enumerator_->Release();
            enumerator_ = nullptr;
            std::lock_guard<std::mutex> lock(on_change_mutex_);
            on_change_ = nullptr;
            return false;
        }
        return true;
    }

    void stop()
    {
        if (enumerator_ != nullptr) {
            // Unregister before dropping the reference: while registered the
            // enumerator may deliver a callback on its own worker thread, and
            // that callback dereferences this object.
            enumerator_->UnregisterEndpointNotificationCallback(this);
            enumerator_->Release();
            enumerator_ = nullptr;
        }

        // Unregistering does not wait for a callback that is already running,
        // and that callback dereferences this object, so the owner must not
        // drop the last reference until the counter drains.  Bounded: a wedged
        // COM thread must not hang application shutdown.
        for (int spin = 0; spin < 500; ++spin) {
            if (callbacks_in_flight_.load(std::memory_order_acquire) == 0) break;
            Sleep(1);
        }

        std::lock_guard<std::mutex> lock(on_change_mutex_);
        on_change_ = nullptr;
    }

    /// Which endpoint the stream is currently bound to.  An empty id means
    /// "nothing open", and every event is then ignored.
    void set_watched_id(std::wstring device_id)
    {
        std::lock_guard<std::mutex> lock(id_mutex_);
        watched_id_ = std::move(device_id);
    }

    /// The id of the current default render endpoint, or empty when there is
    /// none.  Used only when the caller asked for "whatever the default is".
    std::wstring current_default_id()
    {
        if (enumerator_ == nullptr) return std::wstring();

        IMMDevice* device = nullptr;
        if (FAILED(enumerator_->GetDefaultAudioEndpoint(eRender, eConsole, &device)) ||
            device == nullptr) {
            return std::wstring();
        }
        LPWSTR id = nullptr;
        std::wstring result;
        if (SUCCEEDED(device->GetId(&id)) && id != nullptr) {
            result.assign(id);
            CoTaskMemFree(id);
        }
        device->Release();
        return result;
    }

    // -- IUnknown -----------------------------------------------------------
    //
    // The reference count starts at one, owned by MiniaudioOutput; the
    // enumerator adds a second one while we are registered.  The owner is the
    // only one that drops its reference, so "count reached zero" means the
    // owner is done with us.

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override
    {
        if (out == nullptr) return E_POINTER;
        if (riid == IID_IUnknown || riid == kNotificationClientInterfaceId) {
            *out = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return refs_.fetch_add(1, std::memory_order_acq_rel) + 1;
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG remaining = refs_.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (remaining == 0) delete this;
        return remaining;
    }

    // -- IMMNotificationClient ----------------------------------------------

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR device_id,
                                                   DWORD new_state) override
    {
        (void)new_state;   // ACTIVE or not, either way the stream must rebind
        if (is_watched(device_id)) notify();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR device_id) override
    {
        // A new device appearing does not move us.  If it becomes the default,
        // OnDefaultDeviceChanged fires as well.
        (void)device_id;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR device_id) override
    {
        if (is_watched(device_id)) notify();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role,
                                                     LPCWSTR device_id) override
    {
        if (flow != eRender || role != eConsole) return S_OK;

        std::wstring current;
        {
            std::lock_guard<std::mutex> lock(id_mutex_);
            current = watched_id_;
        }
        if (current.empty()) return S_OK;               // nothing open
        if (device_id != nullptr && current == device_id) return S_OK;  // already there
        notify();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR device_id,
                                                     const PROPERTYKEY key) override
    {
        (void)device_id;
        (void)key;
        return S_OK;
    }

private:
    bool is_watched(const wchar_t* device_id) const
    {
        if (device_id == nullptr) return false;
        std::lock_guard<std::mutex> lock(id_mutex_);
        return !watched_id_.empty() && watched_id_ == device_id;
    }

    void notify()
    {
        // Bracket the call so stop() can tell whether a callback is still using
        // this object.  The counter is raised before copying the function so
        // stop() cannot observe zero between the check and the call.
        callbacks_in_flight_.fetch_add(1, std::memory_order_acq_rel);
        std::function<void()> callback;
        {
            std::lock_guard<std::mutex> lock(on_change_mutex_);
            callback = on_change_;
        }
        if (callback) callback();
        callbacks_in_flight_.fetch_sub(1, std::memory_order_acq_rel);
    }

    std::atomic<ULONG> refs_{1};
    IMMDeviceEnumerator* enumerator_ = nullptr;
    std::function<void()> on_change_;
    mutable std::mutex on_change_mutex_;
    std::atomic<int> callbacks_in_flight_{0};
    mutable std::mutex id_mutex_;
    std::wstring watched_id_;
};

#pragma GCC diagnostic pop

#endif  // MP3_HAVE_ENDPOINT_WATCHER

// ---------------------------------------------------------------------------
// Format translation
// ---------------------------------------------------------------------------

ma_format to_ma_format(SampleFormat fmt) noexcept
{
    switch (fmt) {
        case SampleFormat::U8:  return ma_format_u8;
        case SampleFormat::S16: return ma_format_s16;
        case SampleFormat::S32: return ma_format_s32;
        case SampleFormat::F32: return ma_format_f32;
        default:                return ma_format_unknown;
    }
}

SampleFormat from_ma_format(ma_format fmt) noexcept
{
    switch (fmt) {
        case ma_format_u8:  return SampleFormat::U8;
        case ma_format_s16: return SampleFormat::S16;
        case ma_format_s32: return SampleFormat::S32;
        case ma_format_f32: return SampleFormat::F32;
        // ma_format_s24 is 24 bits packed into three bytes, and we have no
        // SampleFormat for that.  Reporting S32 here would be a lie about the
        // frame stride (4 bytes per sample vs 3), and a caller using it to size
        // a buffer would compute the wrong size -- so say Unknown and let the
        // caller treat the device as unusable at that format.
        default: return SampleFormat::Unknown;
    }
}

ChannelLayout layout_from_channel_count(int count) noexcept
{
    switch (count) {
        case 1:  return ChannelLayout::Mono;
        case 2:  return ChannelLayout::Stereo;
        case 3:  return ChannelLayout::Surround30;
        case 4:  return ChannelLayout::Quad;
        case 5:  return ChannelLayout::Surround50;
        case 6:  return ChannelLayout::Surround51;
        case 8:  return ChannelLayout::Surround71;
        default: return ChannelLayout::Unknown;
    }
}

// miniaudio's default channel map for a bare channel count does not always
// match the rank order our AudioFormat documents, so spell it out for every
// layout we support and let miniaudio fall back to its own choice otherwise.
// Returns nullptr when the layout has no fixed map.
ma_channel* channel_map_for(ChannelLayout layout, ma_channel* storage) noexcept
{
    switch (layout) {
        case ChannelLayout::Mono:
            storage[0] = MA_CHANNEL_MONO;
            return storage;
        case ChannelLayout::Stereo:
            storage[0] = MA_CHANNEL_FRONT_LEFT;
            storage[1] = MA_CHANNEL_FRONT_RIGHT;
            return storage;
        case ChannelLayout::Surround30:
            storage[0] = MA_CHANNEL_FRONT_LEFT;
            storage[1] = MA_CHANNEL_FRONT_RIGHT;
            storage[2] = MA_CHANNEL_FRONT_CENTER;
            return storage;
        case ChannelLayout::Quad:
            storage[0] = MA_CHANNEL_FRONT_LEFT;
            storage[1] = MA_CHANNEL_FRONT_RIGHT;
            storage[2] = MA_CHANNEL_BACK_LEFT;
            storage[3] = MA_CHANNEL_BACK_RIGHT;
            return storage;
        case ChannelLayout::Surround50:
            storage[0] = MA_CHANNEL_FRONT_LEFT;
            storage[1] = MA_CHANNEL_FRONT_RIGHT;
            storage[2] = MA_CHANNEL_FRONT_CENTER;
            storage[3] = MA_CHANNEL_BACK_LEFT;
            storage[4] = MA_CHANNEL_BACK_RIGHT;
            return storage;
        case ChannelLayout::Surround51:
            storage[0] = MA_CHANNEL_FRONT_LEFT;
            storage[1] = MA_CHANNEL_FRONT_RIGHT;
            storage[2] = MA_CHANNEL_FRONT_CENTER;
            storage[3] = MA_CHANNEL_LFE;
            storage[4] = MA_CHANNEL_BACK_LEFT;
            storage[5] = MA_CHANNEL_BACK_RIGHT;
            return storage;
        case ChannelLayout::Surround71:
            storage[0] = MA_CHANNEL_FRONT_LEFT;
            storage[1] = MA_CHANNEL_FRONT_RIGHT;
            storage[2] = MA_CHANNEL_FRONT_CENTER;
            storage[3] = MA_CHANNEL_LFE;
            storage[4] = MA_CHANNEL_BACK_LEFT;
            storage[5] = MA_CHANNEL_BACK_RIGHT;
            storage[6] = MA_CHANNEL_SIDE_LEFT;
            storage[7] = MA_CHANNEL_SIDE_RIGHT;
            return storage;
        default:
            return nullptr;
    }
}

// ---------------------------------------------------------------------------
// Result translation
// ---------------------------------------------------------------------------

ErrorCode error_code_for(ma_result result) noexcept
{
    switch (result) {
        case MA_SUCCESS:                    return ErrorCode::Ok;
        case MA_INVALID_ARGS:               return ErrorCode::InvalidArgument;
        case MA_OUT_OF_MEMORY:              return ErrorCode::OutOfMemory;
        case MA_ACCESS_DENIED:              return ErrorCode::DeviceError;
        case MA_BUSY:
        case MA_ALREADY_IN_USE:             return ErrorCode::Busy;
        case MA_DOES_NOT_EXIST:
        case MA_NO_DEVICE:                  return ErrorCode::NotFound;
        case MA_DEVICE_NOT_INITIALIZED:     return ErrorCode::InvalidState;
        case MA_FORMAT_NOT_SUPPORTED:
        case MA_SHARE_MODE_NOT_SUPPORTED:
        case MA_DEVICE_TYPE_NOT_SUPPORTED:
        case MA_BACKEND_NOT_ENABLED:        return ErrorCode::NotSupported;
        default:                            return ErrorCode::DeviceError;
    }
}

Status status_from(ma_result result, std::string_view what)
{
    if (result == MA_SUCCESS) return Status::success();

    std::string message(what);
    message += ": ";
    message += ma_result_description(result);
    return Status::failure(error_code_for(result), std::move(message));
}

// ---------------------------------------------------------------------------
// Device ids
//
// DeviceInfo::id is an opaque std::string, so the id has to survive a round
// trip through the backend.  Each miniaudio backend stores its device id in a
// different member of the ma_device_id union, so the encoding is per backend.
// WASAPI ids are wide GUID strings and are hex encoded to keep them byte exact
// and printable; the small integer ids are decimal.
// ---------------------------------------------------------------------------

std::string hex_encode(const void* data, std::size_t bytes)
{
    static constexpr char kDigits[] = "0123456789abcdef";
    const auto* bytes_ptr = static_cast<const unsigned char*>(data);

    std::string out;
    out.reserve(bytes * 2);
    for (std::size_t i = 0; i < bytes; ++i) {
        out.push_back(kDigits[bytes_ptr[i] >> 4]);
        out.push_back(kDigits[bytes_ptr[i] & 0x0FU]);
    }
    return out;
}

std::string device_id_to_string(const ma_device_id& id, ma_backend backend)
{
    switch (backend) {
        case ma_backend_wasapi: {
            // A NUL terminated wide string; stop at the terminator so padding
            // in the union never leaks into the identity.
            std::size_t units = 0;
            while (units < 64 && id.wasapi[units] != 0) ++units;
            return "wasapi:" + hex_encode(id.wasapi, units * sizeof(ma_wchar_win32));
        }
        case ma_backend_aaudio:
            return "aaudio:" + std::to_string(id.aaudio);
        case ma_backend_opensl:
            return "opensl:" + std::to_string(id.opensl);
        case ma_backend_null:
            return "null:" + std::to_string(id.nullbackend);
        case ma_backend_alsa:
            return std::string("alsa:") + id.alsa;
        case ma_backend_pulseaudio:
            return std::string("pulse:") + id.pulse;
        case ma_backend_coreaudio:
            return std::string("coreaudio:") + id.coreaudio;
        default:
            return "raw:" + hex_encode(&id, sizeof(id));
    }
}

// ---------------------------------------------------------------------------
// The backend
// ---------------------------------------------------------------------------

class MiniaudioOutput final : public AudioOutput {
public:
    explicit MiniaudioOutput(OutputBackend backend) : forced_backend_(ma_backend_null)
    {
        switch (backend) {
            case OutputBackend::Wasapi: forced_backend_ = ma_backend_wasapi; break;
            case OutputBackend::AAudio: forced_backend_ = ma_backend_aaudio; break;
            case OutputBackend::OpenSL: forced_backend_ = ma_backend_opensl; break;
            default: break;
        }

        if (forced_backend_ != ma_backend_null) {
            const ma_backend backends[1] = {forced_backend_};
            context_result_ = ma_context_init(backends, 1, nullptr, &context_);
        } else {
            context_result_ = ma_context_init(nullptr, 0, nullptr, &context_);
        }
        context_ready_ = context_result_ == MA_SUCCESS;

#if defined(MP3_HAVE_ENDPOINT_WATCHER)
        // The watcher needs COM on this thread, and it is the only place that
        // knows when the endpoint goes away.  miniaudio initialises and then
        // immediately uninitialises COM around each of its own calls, so we
        // hold our own reference for as long as the watcher lives.
        //
        // RPC_E_CHANGED_MODE means somebody already initialised this thread in
        // a different apartment; that is not fatal, we simply must not
        // uninitialise what we did not initialise.
        //
        // Only the WASAPI backend has endpoint notifications; on AAudio/OpenSL
        // this stays empty and the play()-failure path is the only recovery.
        if (context_ready_ && context_.backend == ma_backend_wasapi) {
            const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            com_owned_ = (com == S_OK || com == S_FALSE);
            if (SUCCEEDED(com) || com == RPC_E_CHANGED_MODE) {
                watcher_ = std::make_unique<EndpointWatcher>();
                watcher_->start([this]() { invoke_device_changed(); });
            }
        }
#endif
    }

    ~MiniaudioOutput() override
    {
        close();
#if defined(MP3_HAVE_ENDPOINT_WATCHER)
        if (watcher_) {
            watcher_->stop();
            watcher_.reset();
        }
        if (com_owned_) {
            CoUninitialize();
            com_owned_ = false;
        }
#endif
        if (context_ready_) {
            ma_context_uninit(&context_);
            context_ready_ = false;
        }
    }

    MiniaudioOutput(const MiniaudioOutput&) = delete;
    MiniaudioOutput& operator=(const MiniaudioOutput&) = delete;

    // -- enumeration --------------------------------------------------------

    std::vector<DeviceInfo> devices() const override
    {
        std::vector<DeviceInfo> result;
        if (!context_ready_) return result;

        // ma_context_get_devices() takes a non-const context because it caches
        // the enumeration internally, although it changes nothing we observe.
        // That is why context_ is mutable rather than sprinkled with
        // const_cast here.
        ma_device_info* playback = nullptr;
        ma_uint32 count = 0;
        if (ma_context_get_devices(&context_, &playback, &count, nullptr,
                                   nullptr) != MA_SUCCESS) {
            return result;
        }

        result.reserve(count);
        for (ma_uint32 i = 0; i < count; ++i) {
            DeviceInfo info;
            info.id = device_id_to_string(playback[i].id, context_.backend);
            info.name = playback[i].name;
            info.is_default = playback[i].isDefault != 0;

            // Enumeration only guarantees id/name/isDefault, so the format
            // table has to be queried per device.
            ma_device_info detailed{};
            if (ma_context_get_device_info(&context_, ma_device_type_playback,
                                           &playback[i].id, &detailed) == MA_SUCCESS) {
                int max_channels = 0;
                int min_rate = 0;
                int max_rate = 0;
                for (ma_uint32 f = 0; f < detailed.nativeDataFormatCount; ++f) {
                    const auto& natives = detailed.nativeDataFormats[f];
                    max_channels = std::max(max_channels, static_cast<int>(natives.channels));
                    if (natives.sampleRate != 0) {
                        const int rate = static_cast<int>(natives.sampleRate);
                        min_rate = (min_rate == 0) ? rate : std::min(min_rate, rate);
                        max_rate = std::max(max_rate, rate);
                    }
                }
                if (max_channels > 0) info.max_channels = max_channels;
                if (min_rate > 0) {
                    info.min_sample_rate = min_rate;
                    info.max_sample_rate = max_rate;
                }
                if (detailed.nativeDataFormatCount > 0) {
                    const auto& first = detailed.nativeDataFormats[0];
                    info.preferred_format.sample_rate =
                        static_cast<int>(first.sampleRate != 0 ? first.sampleRate : 48000);
                    info.preferred_format.channels =
                        layout_from_channel_count(static_cast<int>(first.channels));
                    info.preferred_format.sample_format = from_ma_format(first.format);
                }
            }
            result.push_back(std::move(info));
        }
        return result;
    }

    // -- open / close -------------------------------------------------------

    Status open(const std::string& device_id, const AudioFormat& request,
                OutputMode mode) override
    {
        if (!context_ready_) {
            return status_from(context_result_, "audio backend unavailable");
        }
        if (is_open_) {
            return make_error(ErrorCode::InvalidState, "the output is already open");
        }
        if (request.sample_rate <= 0) {
            return make_error(ErrorCode::InvalidArgument,
                              "sample rate must be positive");
        }
        if (is_planar(request.sample_format)) {
            return make_error(ErrorCode::InvalidArgument,
                              "planar formats cannot be handed to a device; "
                              "interleave before calling open()");
        }
        const ma_format sample_format = to_ma_format(request.sample_format);
        if (sample_format == ma_format_unknown) {
            return make_error(ErrorCode::NotSupported, "unsupported sample format");
        }
        const int channels = request.channel_count();
        if (channels <= 0) {
            return make_error(ErrorCode::InvalidArgument, "unsupported channel layout");
        }
        if (channels > static_cast<int>(MA_MAX_CHANNELS)) {
            return make_error(ErrorCode::InvalidArgument, "too many channels");
        }

        // Resolve the device id against a fresh enumeration.  Ids are our own
        // opaque strings, so the only safe way back to a ma_device_id is to
        // find the one that encodes to the same text.
        const ma_device_id* p_device_id = nullptr;
        ma_device_id resolved_id{};
        if (!device_id.empty()) {
            if (!resolve_device_id(device_id, resolved_id)) {
                return make_error(ErrorCode::NotFound,
                                  "no such audio device: " + device_id);
            }
            p_device_id = &resolved_id;
        }

        ma_device_config config = ma_device_config_init(ma_device_type_playback);
        config.sampleRate = static_cast<ma_uint32>(request.sample_rate);
        config.playback.format = sample_format;
        config.playback.channels = static_cast<ma_uint32>(channels);
        config.playback.shareMode = (mode == OutputMode::Shared) ? ma_share_mode_shared
                                                                 : ma_share_mode_exclusive;
        config.playback.pDeviceID = p_device_id;
        config.periodSizeInMilliseconds = 10;
        config.dataCallback = &MiniaudioOutput::on_data;
        config.notificationCallback = &MiniaudioOutput::on_notification;
        config.pUserData = this;

        // Bit perfect means untouched samples, so do not let the f32 path clip
        // and do not let miniaudio scale by a master volume (it stays 1.0, but
        // saying so explicitly documents the intent).
        if (mode == OutputMode::BitPerfect) {
            config.noClip = MA_TRUE;
        }

        ma_channel* map = channel_map_for(request.channels, channel_map_);
        config.playback.pChannelMap = map;

        const ma_result init_result = ma_device_init(&context_, &config, &device_);
        if (init_result != MA_SUCCESS) {
            std::string what = "cannot open the audio device";
            if (mode != OutputMode::Shared) {
                what += " in exclusive mode (another application may hold it)";
            }
            return status_from(init_result, what);
        }

        // From here on the device exists and must be torn down on every exit
        // path, so validate first and report afterwards.
        device_ready_ = true;

        const auto internal_rate = static_cast<int>(device_.playback.internalSampleRate);
        const auto internal_channels = static_cast<int>(device_.playback.internalChannels);
        const auto internal_format = device_.playback.internalFormat;

        const bool exact = internal_rate == request.sample_rate &&
                           internal_channels == channels &&
                           internal_format == sample_format;

        if (mode != OutputMode::Exclusive && !exact) {
            // The contract says: no silent conversion.  Undo and refuse.
            const AudioFormat internal{internal_rate,
                                       layout_from_channel_count(internal_channels),
                                       from_ma_format(internal_format)};
            teardown_device();

            std::string message =
                "the device cannot be opened at the requested format without "
                "conversion (requested ";
            message += std::to_string(request.sample_rate) + " Hz/";
            message += std::to_string(channels) + "ch/";
            message += std::string(to_string(request.sample_format));
            message += ", device uses ";
            message += std::to_string(internal.sample_rate) + " Hz/";
            message += std::to_string(internal.channel_count()) + "ch/";
            message += std::string(to_string(internal.sample_format));
            message += ")";
            return make_error(ErrorCode::NotSupported, std::move(message));
        }

        format_ = request;
        mode_ = mode;
        is_open_ = true;

#if defined(MP3_HAVE_ENDPOINT_WATCHER)
        // Tell the watcher which endpoint we ended up on, so it can ignore
        // events about every other device on the machine.  When no explicit
        // device was requested miniaudio bound to the default one, and the
        // default can only be resolved here (after the fact it may have moved).
        if (watcher_ && context_.backend == ma_backend_wasapi) {
            std::wstring watched;
            if (p_device_id != nullptr) {
                watched.assign(resolved_id.wasapi);
            } else {
                watched = watcher_->current_default_id();
            }
            watcher_->set_watched_id(std::move(watched));
        }
#endif

        return Status::success();
    }

    void close() override
    {
        stop();
        teardown_device();
        is_open_ = false;
        format_ = AudioFormat{};
        mode_ = OutputMode::Shared;
#if defined(MP3_HAVE_ENDPOINT_WATCHER)
        if (watcher_) watcher_->set_watched_id(std::wstring());
#endif
    }

    [[nodiscard]] bool is_open() const noexcept override { return is_open_; }

    // -- rendering ----------------------------------------------------------

    Status set_render_callback(RenderCallback callback) override
    {
        if (is_running_.load(std::memory_order_acquire)) {
            return make_error(ErrorCode::InvalidState,
                              "set_render_callback() while the device is running");
        }
        if (!callback) {
            return make_error(ErrorCode::InvalidArgument, "empty render callback");
        }
        render_ = std::move(callback);
        return Status::success();
    }

    Status start() override
    {
        if (!is_open_ || !device_ready_) {
            return make_error(ErrorCode::InvalidState, "start() before open()");
        }
        if (is_running_.load(std::memory_order_acquire)) return Status::success();
        if (!render_) {
            return make_error(ErrorCode::InvalidState,
                              "start() before set_render_callback()");
        }

        const ma_result result = ma_device_start(&device_);
        if (result != MA_SUCCESS) {
            return status_from(result, "cannot start playback");
        }
        is_running_.store(true, std::memory_order_release);
        return Status::success();
    }

    void stop() override
    {
        if (!device_ready_) return;
        if (!is_running_.exchange(false, std::memory_order_acq_rel)) return;

        // ma_device_stop() waits for the callback to be off the audio thread
        // before returning, which is exactly the guarantee our contract gives.
        const ma_result result = ma_device_stop(&device_);
        if (result != MA_SUCCESS && result != MA_DEVICE_NOT_STARTED) {
            xruns_.fetch_add(1, std::memory_order_relaxed);
        }
    }

    Status flush() override
    {
        if (!device_ready_) {
            return make_error(ErrorCode::InvalidState, "flush() before open()");
        }
        // Nothing is queued because nothing is running.
        if (!is_running_.load(std::memory_order_acquire)) return Status::success();

        // See the file header: neither miniaudio nor WASAPI can drop frames that
        // were already handed to the driver, so the honest approximation is a
        // stop/start cycle.  Frames written by the mixer from now on belong to
        // the post-seek position.
        stop();
        return start();
    }

    [[nodiscard]] const AudioFormat& format() const noexcept override { return format_; }

    [[nodiscard]] int buffer_frames() const noexcept override
    {
        if (!device_ready_) return 0;
        return static_cast<int>(device_.playback.internalPeriodSizeInFrames);
    }

    [[nodiscard]] OutputStats stats() const noexcept override
    {
        OutputStats stats;
        stats.frames_rendered = frames_rendered_.load(std::memory_order_relaxed);
        stats.underruns = underruns_.load(std::memory_order_relaxed);
        stats.xruns = xruns_.load(std::memory_order_relaxed);
        stats.latency_frames = static_cast<int64_t>(buffer_frames());
        stats.clock_drift_ppm = 0.0;
        return stats;
    }

    void set_device_changed_callback(std::function<void()> callback) override
    {
        std::lock_guard<std::mutex> lock(callback_mutex_);
        device_changed_ = std::move(callback);
    }

    [[nodiscard]] bool can_detect_device_changes() const noexcept override
    {
#if defined(MP3_HAVE_ENDPOINT_WATCHER)
        return watcher_ != nullptr;
#else
        return false;
#endif
    }

    /// True when the miniaudio context came up; the factory uses this to decide
    /// whether the object is worth handing back.
    [[nodiscard]] bool is_context_ready() const noexcept { return context_ready_; }

    /// The failure that prevented the context from initialising.
    [[nodiscard]] Status context_status() const
    {
        if (context_ready_) return Status::success();
        return status_from(context_result_, "cannot initialise the audio backend");
    }

private:
    // -- helpers ------------------------------------------------------------

    /// Call the owner's device-changed hook from whichever platform thread saw
    /// the event (COM worker for endpoint notifications, the audio thread for
    /// miniaudio's rerouted notification).
    ///
    /// The hook is copied under a lock instead of being called through the
    /// member: set_device_changed_callback() runs on the application thread
    /// while those two may fire at any moment, and a std::function being
    /// assigned while another thread invokes it is a data race.  Holding the
    /// lock across the call would deadlock if the hook re-entered this object,
    /// so the copy is released before invoking.
    void invoke_device_changed()
    {
        std::function<void()> callback;
        {
            std::lock_guard<std::mutex> lock(callback_mutex_);
            callback = device_changed_;
        }
        if (callback) callback();
    }

    bool resolve_device_id(const std::string& wanted, ma_device_id& out)
    {
        ma_device_info* playback = nullptr;
        ma_uint32 count = 0;
        if (ma_context_get_devices(&context_, &playback, &count, nullptr, nullptr) !=
            MA_SUCCESS) {
            return false;
        }
        for (ma_uint32 i = 0; i < count; ++i) {
            if (device_id_to_string(playback[i].id, context_.backend) == wanted) {
                // Copy the id out of the context: the enumeration arrays are
                // owned by the context and may be rebuilt by a later call.
                out = playback[i].id;
                return true;
            }
        }
        return false;
    }

    void teardown_device()
    {
        if (!device_ready_) return;
        ma_device_uninit(&device_);
        device_ready_ = false;
    }

    // -- miniaudio callbacks ------------------------------------------------

    static void on_data(ma_device* device, void* output, const void* input,
                        ma_uint32 frame_count)
    {
        (void)input;
        auto* self = static_cast<MiniaudioOutput*>(device->pUserData);
        if (self == nullptr || output == nullptr) return;

        if (!self->render_) {
            // miniaudio pre-silences the buffer unless we asked it not to, so
            // there is nothing to write.  Count it: the caller forgot to supply
            // a renderer while the device was running.
            self->underruns_.fetch_add(1, std::memory_order_relaxed);
            return;
        }

        self->render_(static_cast<uint8_t*>(output), static_cast<int>(frame_count),
                      self->format_);
        self->frames_rendered_.fetch_add(static_cast<uint64_t>(frame_count),
                                         std::memory_order_relaxed);
    }

    static void on_notification(const ma_device_notification* notification)
    {
        if (notification == nullptr || notification->pDevice == nullptr) return;
        auto* self = static_cast<MiniaudioOutput*>(notification->pDevice->pUserData);
        if (self == nullptr) return;

        switch (notification->type) {
            case ma_device_notification_type_rerouted:
                // The OS moved us to another endpoint (default device changed,
                // headset unplugged).  The stream keeps living, but the mixer
                // may want to re-read the format, so tell the owner.
                self->invoke_device_changed();
                break;

            case ma_device_notification_type_interruption_began:
                // Android: another app took the audio focus.  Recorded so the
                // platform layer can pause without guessing; not exposed yet
                // because nothing on Windows produces it.
                self->interrupted_.store(true, std::memory_order_release);
                break;

            case ma_device_notification_type_interruption_ended:
                self->interrupted_.store(false, std::memory_order_release);
                break;

            default:
                // started / stopped / unlocked: no action.  In particular we do
                // NOT treat "stopped" as a device change, otherwise every
                // deliberate stop() would fire the callback.
                break;
        }
    }

    // Mutable because the miniaudio enumeration/detail APIs take a non-const
    // context: they fill their internal cache.  Nothing we observe through the
    // public interface is modified.
    mutable ma_context context_{};
    bool context_ready_ = false;
    ma_result context_result_ = MA_NO_BACKEND;
    ma_backend forced_backend_ = ma_backend_null;

    ma_device device_{};
    bool device_ready_ = false;

    ma_channel channel_map_[MA_MAX_CHANNELS]{};
    AudioFormat format_{};
    OutputMode mode_ = OutputMode::Shared;
    bool is_open_ = false;

    RenderCallback render_;
    // Guards device_changed_ against the platform threads that invoke it; see
    // invoke_device_changed().
    mutable std::mutex callback_mutex_;
    std::function<void()> device_changed_;

#if defined(MP3_HAVE_ENDPOINT_WATCHER)
    // Subscribes to WASAPI endpoint notifications.  This is what makes
    // "unplug the headphones" observable at all -- see the class comment.
    std::unique_ptr<EndpointWatcher> watcher_;
    bool com_owned_ = false;
#endif

    std::atomic<bool> is_running_{false};
    std::atomic<bool> interrupted_{false};
    std::atomic<uint64_t> frames_rendered_{0};
    std::atomic<uint64_t> underruns_{0};
    std::atomic<uint64_t> xruns_{0};
};

}  // namespace

std::unique_ptr<AudioOutput> create_miniaudio_output(OutputBackend backend,
                                                     Status& status)
{
    auto output = std::make_unique<MiniaudioOutput>(backend);
    if (!output->is_context_ready()) {
        status = output->context_status();
        return nullptr;
    }

    status = Status::success();
    return output;
}

}  // namespace mp3::detail
