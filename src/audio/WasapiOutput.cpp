#include "WasapiOutput.h"

#include <QDebug>
#include <QByteArray>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <ksmedia.h>
#include <avrt.h>

#include <cstring>
#include "../core/EngineConfig.h"

namespace {
constexpr DWORD kEventWaitTimeoutMs = 200;      // 等待设备缓冲事件的超时
constexpr float kVolumeUnity = 0.999f;          // 视为"无需缩放"的音量阈值

/* PKEY_Device_FriendlyName：{A45C254E-DF1C-4EFD-8020-67D146A850E0}, 14。
   本地定义避免为取一个属性键额外链接 propsys。 */
const PROPERTYKEY kPkeyDeviceFriendlyName = {
    { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } },
    14
};
}

struct WasapiOutput::Impl {
    IMMDeviceEnumerator *enumerator = nullptr;
    IMMDevice *device = nullptr;
    IAudioClient *client = nullptr;
    IAudioRenderClient *render = nullptr;
    HANDLE bufferEvent = nullptr;
    WAVEFORMATEX *mixFormat = nullptr;
    UINT32 bufferFrames = 0;
    int bytesPerFrame = 0;
    bool comInitialized = false;
};

namespace {

SampleFormat fromWaveFormat(const WAVEFORMATEX *wf)
{
    if (!wf)
        return SampleFormat::Unknown;

    const int bits = wf->wBitsPerSample;

    if (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT)
        return bits == 64 ? SampleFormat::F64 : SampleFormat::F32;

    if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
        const auto *ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE *>(wf);
        if (IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT))
            return bits == 64 ? SampleFormat::F64 : SampleFormat::F32;
        if (IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_PCM)) {
            if (bits <= 8)  return SampleFormat::U8;
            if (bits <= 16) return SampleFormat::S16;
            return SampleFormat::S32;
        }
    }

    if (bits <= 8)
        return SampleFormat::U8;
    if (bits <= 16)
        return SampleFormat::S16;
    return SampleFormat::S32;
}

} // namespace

QVector<AudioBackendOption> WasapiOutput::renderDevices(QString *defaultId)
{
    QVector<AudioBackendOption> devices;
    if (defaultId)
        defaultId->clear();

    const HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator *enumerator = nullptr;
    const HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                        __uuidof(IMMDeviceEnumerator),
                                        reinterpret_cast<void **>(&enumerator));
    if (FAILED(hr) || !enumerator) {
        if (SUCCEEDED(coHr))
            CoUninitialize();
        return devices;
    }

    if (defaultId) {
        IMMDevice *def = nullptr;
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &def)) && def) {
            LPWSTR raw = nullptr;
            if (SUCCEEDED(def->GetId(&raw)) && raw) {
                *defaultId = QString::fromWCharArray(raw);
                CoTaskMemFree(raw);
            }
            def->Release();
        }
    }

    IMMDeviceCollection *collection = nullptr;
    if (SUCCEEDED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &collection)) && collection) {
        UINT count = 0;
        collection->GetCount(&count);
        for (UINT i = 0; i < count; ++i) {
            IMMDevice *device = nullptr;
            if (FAILED(collection->Item(i, &device)) || !device)
                continue;

            QString id;
            LPWSTR rawId = nullptr;
            if (SUCCEEDED(device->GetId(&rawId)) && rawId) {
                id = QString::fromWCharArray(rawId);
                CoTaskMemFree(rawId);
            }

            QString label;
            IPropertyStore *store = nullptr;
            if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &store)) && store) {
                PROPVARIANT value;
                PropVariantInit(&value);
                if (SUCCEEDED(store->GetValue(kPkeyDeviceFriendlyName, &value))
                    && value.vt == VT_LPWSTR && value.pwszVal) {
                    label = QString::fromWCharArray(value.pwszVal);
                }
                PropVariantClear(&value);
                store->Release();
            }
            if (label.isEmpty())
                label = id.isEmpty() ? QStringLiteral("未知设备") : id;
            if (!id.isEmpty())
                devices.append({ id, label });
            device->Release();
        }
        collection->Release();
    }

    enumerator->Release();
    if (SUCCEEDED(coHr))
        CoUninitialize();
    return devices;
}

WasapiOutput::WasapiOutput()
    : d(new Impl)
{
}

WasapiOutput::~WasapiOutput()
{
    close();
    delete d;
}

bool WasapiOutput::open(int sampleRate, int channels, SampleFormat format, QString *error)
{
    close();

    auto fail = [&](const QString &msg) {
        if (error)
            *error = msg;
        releaseAll();
        return false;
    };

    /* 每线程 COM 初始化：这里是调用 open 的线程（音频线程随后会自己初始化） */
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    d->comInitialized = SUCCEEDED(hr);

    hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                          __uuidof(IMMDeviceEnumerator),
                          reinterpret_cast<void **>(&d->enumerator));
    if (FAILED(hr))
        return fail(QStringLiteral("无法创建音频设备枚举器"));

    /* 用户指定了输出端点就打开它；设备被拔掉或 id 失效时退回系统默认，不让播放直接失败。 */
    if (!m_deviceId.isEmpty()) {
        hr = d->enumerator->GetDevice(reinterpret_cast<LPCWSTR>(m_deviceId.utf16()), &d->device);
        if (FAILED(hr) || !d->device) {
            if (d->device) {
                d->device->Release();
                d->device = nullptr;
            }
            qWarning().noquote() << "[output] 指定的输出设备不可用，改用系统默认:" << m_deviceId;
        }
    }
    if (!d->device) {
        hr = d->enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &d->device);
        if (FAILED(hr))
            return fail(QStringLiteral("没有默认音频输出设备"));
    }

    hr = d->device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                             reinterpret_cast<void **>(&d->client));
    if (FAILED(hr))
        return fail(QStringLiteral("无法激活音频客户端"));

    /* 共享模式必须采用设备混音格式，这里读取实际值，不做任何假设 */
    hr = d->client->GetMixFormat(&d->mixFormat);
    if (FAILED(hr) || !d->mixFormat)
        return fail(QStringLiteral("无法获取设备混音格式"));

    const SampleFormat deviceFormat = fromWaveFormat(d->mixFormat);
    m_sampleRate = static_cast<int>(d->mixFormat->nSamplesPerSec);
    m_channels = static_cast<int>(d->mixFormat->nChannels);
    m_format = deviceFormat;
    d->bytesPerFrame = static_cast<int>(d->mixFormat->nBlockAlign);

    if (deviceFormat == SampleFormat::Unknown)
        return fail(QStringLiteral("不支持的设备采样格式"));

    /* 请求的采样率 / 声道 / 格式一律不交给引擎协商。

       AUTOCONVERTPCM 允许引擎代做转换，但那是黑盒：算法不透明、版本之间
       不可复现，而且它会把 actualSampleRate() 报成请求值，上层从此看不出
       真实输出规格。这里只接受设备混音格式，所有转换由重采样器完成——
       交给引擎的永远是能直接播的 PCM。请求值只作愿望记录，真实规格一律
       以 actualXxx() 为准。 */
    Q_UNUSED(sampleRate)
    Q_UNUSED(channels)
    Q_UNUSED(format)

    const REFERENCE_TIME requested =
        REFERENCE_TIME(EngineConfig::instance().playback.deviceBufferDuration100ns);

    hr = d->client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                               AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                               requested, requested, d->mixFormat, nullptr);
    /* 请求的缓冲时长可能超出设备支持范围，退回由引擎决定 */
    if (FAILED(hr) && requested != 0)
        hr = d->client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                   AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                   0, 0, d->mixFormat, nullptr);

    if (FAILED(hr))
        return fail(QStringLiteral("WASAPI 初始化失败 hr=0x%1")
                        .arg(quint32(hr), 8, 16, QLatin1Char('0')));

    qInfo().noquote() << QStringLiteral("[output] 设备原生 %1 Hz / %2 ch / %3，缓冲 %4 × 100ns")
                             .arg(m_sampleRate).arg(m_channels)
                             .arg(m_format == SampleFormat::F32 ? QStringLiteral("f32")
                                  : m_format == SampleFormat::S16 ? QStringLiteral("s16")
                                  : QStringLiteral("其它"))
                             .arg(requested);

    d->bufferEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!d->bufferEvent)
        return fail(QStringLiteral("无法创建音频事件"));

    hr = d->client->SetEventHandle(d->bufferEvent);
    if (FAILED(hr))
        return fail(QStringLiteral("无法设置事件句柄"));

    hr = d->client->GetService(__uuidof(IAudioRenderClient),
                               reinterpret_cast<void **>(&d->render));
    if (FAILED(hr))
        return fail(QStringLiteral("无法获取渲染客户端"));

    d->client->GetBufferSize(&d->bufferFrames);

    m_framesRendered.store(0);
    m_open = true;
    return true;
}

void WasapiOutput::releaseAll()
{
    if (d->render) {
        d->render->Release();
        d->render = nullptr;
    }
    if (d->client) {
        d->client->Release();
        d->client = nullptr;
    }
    if (d->device) {
        d->device->Release();
        d->device = nullptr;
    }
    if (d->enumerator) {
        d->enumerator->Release();
        d->enumerator = nullptr;
    }
    if (d->bufferEvent) {
        CloseHandle(d->bufferEvent);
        d->bufferEvent = nullptr;
    }
    if (d->mixFormat) {
        CoTaskMemFree(d->mixFormat);
        d->mixFormat = nullptr;
    }
    if (d->comInitialized) {
        CoUninitialize();
        d->comInitialized = false;
    }
    m_open = false;
}

void WasapiOutput::close()
{
    stop();
    releaseAll();
    m_sampleRate = 0;
    m_channels = 0;
    m_format = SampleFormat::Unknown;
}

bool WasapiOutput::start()
{
    if (!m_open || m_running.load())
        return false;

    HRESULT hr = d->client->Start();
    if (FAILED(hr))
        return false;

    /* 平滑器直接对齐当前音量，否则起播头几十毫秒会以满音量输出 */
    m_smoothedVolume = m_volume.load();

    m_stopRequested.store(false);
    m_running.store(true);
    m_thread = std::thread([this] { runLoop(); });
    return true;
}

void WasapiOutput::stop()
{
    if (!m_running.load())
        return;

    m_stopRequested.store(true);
    if (d->bufferEvent)
        SetEvent(d->bufferEvent);

    if (m_thread.joinable())
        m_thread.join();

    if (d->client)
        d->client->Stop();

    m_running.store(false);
}

void WasapiOutput::runLoop()
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    /* 把这条线程登记成音频线程。登记之后系统按多媒体类的调度策略对待它，
       优先级抬到最高一档，并削掉普通线程的调度抖动。不登记的话，界面重绘、
       图片解码、磁盘读写都能把它挤开——缓冲填不及时，听感就是一声断续。
       这条正是「界面不卡但声音卡」的典型成因。 */
    DWORD mmTaskIndex = 0;
    HANDLE mmTask = AvSetMmThreadCharacteristicsW(L"Pro Audio", &mmTaskIndex);

    /* 缓冲按设备容量一次分配到位，回调里不再碰堆。
       堆分配要拿堆锁，和别的线程抢；实时线程上这是必须避免的动作。 */
    QByteArray buffer;
    buffer.resize(int(d->bufferFrames) * d->bytesPerFrame);

    const qint64 bytesPerSecond = qint64(m_sampleRate) * qint64(d->bytesPerFrame);

    while (!m_stopRequested.load()) {
        DWORD wait = WaitForSingleObject(d->bufferEvent, kEventWaitTimeoutMs);
        if (m_stopRequested.load())
            break;
        if (wait != WAIT_OBJECT_0)
            continue;

        UINT32 padding = 0;
        if (FAILED(d->client->GetCurrentPadding(&padding)))
            break;

        const UINT32 available = d->bufferFrames - padding;
        if (available == 0)
            continue;

        BYTE *data = nullptr;
        if (FAILED(d->render->GetBuffer(available, &data)))
            break;

        const qint64 need = qint64(available) * qint64(d->bytesPerFrame);
        qint64 got = 0;

        if (m_pull)
            got = m_pull(buffer.data(), need);

        if (got < need)
            memset(buffer.data() + got, 0, need - got);

        /* 块级平滑：每块向前逼近目标音量，避免增益跳变造成爆音 */
        const float targetVol = m_volume.load();
        const float step = EngineConfig::instance().playback.volumeSmoothingStep;
        if (m_smoothedVolume < targetVol)
            m_smoothedVolume = qMin(targetVol, m_smoothedVolume + step);
        else if (m_smoothedVolume > targetVol)
            m_smoothedVolume = qMax(targetVol, m_smoothedVolume - step);

        const float vol = m_smoothedVolume;
        if (vol < kVolumeUnity && got > 0) {
            switch (m_format) {
            case SampleFormat::F32: {
                auto *p = reinterpret_cast<float *>(buffer.data());
                const qsizetype n = got / qsizetype(sizeof(float));
                for (qsizetype i = 0; i < n; ++i)
                    p[i] *= vol;
                break;
            }
            case SampleFormat::F64: {
                auto *p = reinterpret_cast<double *>(buffer.data());
                const qsizetype n = got / qsizetype(sizeof(double));
                for (qsizetype i = 0; i < n; ++i)
                    p[i] *= vol;
                break;
            }
            case SampleFormat::S16: {
                auto *p = reinterpret_cast<qint16 *>(buffer.data());
                const qsizetype n = got / qsizetype(sizeof(qint16));
                for (qsizetype i = 0; i < n; ++i)
                    p[i] = qint16(p[i] * vol);
                break;
            }
            case SampleFormat::S32: {
                auto *p = reinterpret_cast<qint32 *>(buffer.data());
                const qsizetype n = got / qsizetype(sizeof(qint32));
                for (qsizetype i = 0; i < n; ++i)
                    p[i] = qint32(double(p[i]) * vol);
                break;
            }
            case SampleFormat::U8: {
                auto *p = reinterpret_cast<quint8 *>(buffer.data());
                const qsizetype n = got;
                for (qsizetype i = 0; i < n; ++i)
                    p[i] = quint8(128 + (int(p[i]) - 128) * vol);
                break;
            }
            default:
                break;
            }
        }

        memcpy(data, buffer.constData(), size_t(need));
        d->render->ReleaseBuffer(available, 0);

        m_framesRendered.fetch_add(qint64(available), std::memory_order_relaxed);
        Q_UNUSED(bytesPerSecond)
    }

    if (mmTask)
        AvRevertMmThreadCharacteristics(mmTask);
    CoUninitialize();
}