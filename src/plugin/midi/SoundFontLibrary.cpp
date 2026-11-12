#include "SoundFontLibrary.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>

#include <QElapsedTimer>
#include <QDebug>
#include <QMutex>
#include <QMutexLocker>

#include <cmath>

#include <fluidsynth.h>

namespace {

/*! 音色库目录名，程序目录与用户数据目录下都会找 */
const char *const kSearchDir = "soundfonts";

/*! 首选文件名，其次按扩展名取第一个可用的 */
const char *const kPreferredNames[] = { "default.sf3", "default.sf2", "gm.sf3", "gm.sf2" };
const char *const kExtensions[] = { "sf3", "sf2" };

/*! 池子里保留的实例数。播放中的一首 + 预载的下一首，再多没有意义。 */
constexpr int kMaxPooled = 3;

/*! 合成器参数。全部来自插件自己的配置项，由宿主持久化。 */
struct SynthConfig {
    int sampleRate = 44100;
    double gainDb = -6.0;
    int interpolation = 3;
    bool reverb = true;
    bool chorus = false;
    int polyphony = 256;
};

SynthConfig readSynthConfig(const SwizuHost *host)
{
    SynthConfig c;
    if (!host)
        return c;
    if (host->getInt) {
        c.sampleRate = host->getInt(host->ctx, "sampleRate", c.sampleRate);
        c.interpolation = host->getInt(host->ctx, "interpolation", c.interpolation);
        c.polyphony = host->getInt(host->ctx, "polyphony", c.polyphony);
    }
    if (host->getDouble)
        c.gainDb = host->getDouble(host->ctx, "gainDb", c.gainDb);
    if (host->getBool) {
        c.reverb = host->getBool(host->ctx, "reverb", c.reverb ? 1 : 0) != 0;
        c.chorus = host->getBool(host->ctx, "chorus", c.chorus ? 1 : 0) != 0;
    }
    return c;
}

/*! 生成 settings 时用到的配置指纹。任何一项变化都要重建配置。 */
QString signatureOf(const SynthConfig &c)
{
    return QStringLiteral("%1|%2|%3|%4|%5|%6")
        .arg(c.sampleRate)
        .arg(c.gainDb)
        .arg(c.interpolation)
        .arg(c.reverb ? 1 : 0)
        .arg(c.chorus ? 1 : 0)
        .arg(c.polyphony);
}

} // namespace

SoundFontLibrary &SoundFontLibrary::instance()
{
    static SoundFontLibrary lib;
    return lib;
}

void SoundFontLibrary::setHost(const SwizuHost *host)
{
    m_host = host;
    /* 宿主换了，之前按旧配置建的实例全部作废 */
    invalidateSettings();
}

QString SoundFontLibrary::soundFontOverride() const
{
    if (!m_host || !m_host->getString)
        return {};
    char buf[1024] = {0};
    m_host->getString(m_host->ctx, "soundFont", buf, int32_t(sizeof(buf)), "");
    return QString::fromUtf8(buf);
}

int SoundFontLibrary::outputSampleRate() const
{
    return qBound(8000, readSynthConfig(m_host).sampleRate, 192000);
}

int SoundFontLibrary::preRenderBufferMs() const
{
    if (!m_host || !m_host->getInt)
        return 200;
    return qBound(50, m_host->getInt(m_host->ctx, "bufferMs", 200), 4000);
}

int SoundFontLibrary::tailSilenceMs() const
{
    if (!m_host || !m_host->getInt)
        return 1200;
    return qBound(0, m_host->getInt(m_host->ctx, "tailSilenceMs", 1200), 10000);
}

SoundFontLibrary::~SoundFontLibrary()
{
    clearPool();
    dropSettings();
    delete m_lock;
}

QStringList SoundFontLibrary::candidates() const
{
    QStringList dirs;
    dirs << QDir(QCoreApplication::applicationDirPath()).filePath(QString::fromLatin1(kSearchDir));
    const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (!appData.isEmpty())
        dirs << QDir(appData).filePath(QString::fromLatin1(kSearchDir));
    dirs.removeDuplicates();

    QStringList out;
    for (const QString &dir : dirs) {
        QDir d(dir);
        if (!d.exists())
            continue;
        for (const char *name : kPreferredNames) {
            const QString p = d.filePath(QString::fromLatin1(name));
            if (QFileInfo::exists(p))
                out << p;
        }
        for (const char *ext : kExtensions) {
            const QStringList found = d.entryList({ QStringLiteral("*.") + QString::fromLatin1(ext) },
                                                  QDir::Files, QDir::Name);
            for (const QString &f : found)
                out << d.filePath(f);
        }
    }
    out.removeDuplicates();
    return out;
}

QString SoundFontLibrary::resolve() const
{
    const QString configured = soundFontOverride();
    if (!configured.isEmpty() && QFileInfo::exists(configured))
        return configured;
    const QStringList list = candidates();
    return list.isEmpty() ? QString() : list.first();
}

QString SoundFontLibrary::activePath() const
{
    if (!m_masterPath.isEmpty())
        return m_masterPath;
    if (m_resolved.isEmpty())
        m_resolved = resolve();
    return m_resolved;
}

void SoundFontLibrary::rescan()
{
    m_resolved.clear();
}

bool SoundFontLibrary::setActivePath(const QString &path)
{
    /* 持久化由宿主负责，插件只管自己的内存状态 */
    m_resolved.clear();
    m_masterPath = path;
    m_lastError.clear();
    return path.isEmpty() || QFileInfo::exists(path);
}

bool SoundFontLibrary::isAvailable()
{
    return !activePath().isEmpty();
}

void SoundFontLibrary::dropSettings()
{
    if (m_settings) {
        delete_fluid_settings(m_settings);
        m_settings = nullptr;
    }
    m_settingsSignature.clear();
}

void SoundFontLibrary::clearPool()
{
    for (fluid_synth_t *s : m_pool) {
        if (s)
            delete_fluid_synth(s);
    }
    m_pool.clear();
}

void SoundFontLibrary::invalidateSettings()
{
    if (m_lock) {
        QMutexLocker lock(m_lock);
        clearPool();
        dropSettings();
        return;
    }
    /* 尚未创建锁，说明还没有任何实例，直接清即可 */
    clearPool();
    dropSettings();
}

bool SoundFontLibrary::ensureSettings(QString *error)
{
    const SynthConfig mc = readSynthConfig(m_host);
    const QString wanted = signatureOf(mc);

    if (m_settings && m_settingsSignature == wanted)
        return true;

    dropSettings();

    fluid_settings_t *s = new_fluid_settings();
    if (!s) {
        m_lastError = QStringLiteral("无法创建合成器配置");
        if (error)
            *error = m_lastError;
        return false;
    }

    const int rate = qBound(8000, mc.sampleRate, 192000);

    /* synth.sample-rate 与 synth.gain 是浮点参数，必须用 setnum：
       用 setint 会被当成未知参数静默丢弃，采样率就落回默认值。 */
    fluid_settings_setnum(s, "synth.sample-rate", double(rate));
    fluid_settings_setnum(s, "synth.gain", std::pow(10.0, mc.gainDb / 20.0));

    fluid_settings_setint(s, "synth.interpolation-method", mc.interpolation);
    fluid_settings_setint(s, "synth.reverb.active", mc.reverb ? 1 : 0);
    fluid_settings_setint(s, "synth.chorus.active", mc.chorus ? 1 : 0);
    fluid_settings_setint(s, "synth.polyphony", mc.polyphony);
    fluid_settings_setint(s, "synth.midi-channels", 16);
    /* 每个实例只被一个线程驱动，去掉内部的互斥开销 */
    fluid_settings_setint(s, "synth.threadsafe-api", 0);

    m_settings = s;
    m_settingsSignature = wanted;
    return true;
}

fluid_synth_t *SoundFontLibrary::acquire(QString *error)
{
    if (!m_lock)
        m_lock = new QMutex();
    QMutexLocker lock(m_lock);

    const QString path = activePath();
    if (path.isEmpty()) {
        m_lastError = QStringLiteral("未找到 SoundFont 音色库");
        if (error)
            *error = m_lastError;
        return nullptr;
    }

    /* 池里有就直接复用：音色库已经加载在里面了，不必再解析一遍 */
    while (!m_pool.isEmpty()) {
        fluid_synth_t *reused = m_pool.takeLast();
        if (!reused)
            continue;

        /* 上一首留下的音符、踏板、弯音全部清掉，回到干净的初始状态 */
        fluid_synth_all_notes_off(reused, -1);
        fluid_synth_all_sounds_off(reused, -1);
        fluid_synth_system_reset(reused);
        qInfo().noquote() << "[midi] 复用已加载的合成器实例，池剩余" << m_pool.size();
        return reused;
    }

    if (!ensureSettings(error))
        return nullptr;

    fluid_synth_t *synth = new_fluid_synth(m_settings);
    if (!synth) {
        m_lastError = QStringLiteral("无法创建合成器实例");
        if (error)
            *error = m_lastError;
        return nullptr;
    }

    /* FluidSynth 用窄字符路径读文件，走本地编码以兼容中文目录 */
    QElapsedTimer timer;
    timer.start();
    const QByteArray native = QFile::encodeName(path);
    const int sfid = fluid_synth_sfload(synth, native.constData(), 1);
    if (sfid < 0) {
        delete_fluid_synth(synth);
        m_lastError = QStringLiteral("音色库加载失败: %1").arg(path);
        if (error)
            *error = m_lastError;
        return nullptr;
    }

    m_masterPath = path;
    m_lastError.clear();

    qInfo().noquote() << "[midi] 新建合成器实例，解析音色库耗时" << timer.elapsed() << "ms";
    return synth;
}

void SoundFontLibrary::release(fluid_synth_t *synth)
{
    if (!synth)
        return;

    QMutexLocker lock(m_lock);

    /* 归还而不是销毁：销毁意味着下次要重新解析几十 MB 的音色库 */
    if (m_pool.size() < kMaxPooled)
        m_pool.append(synth);
    else
        delete_fluid_synth(synth);
}
