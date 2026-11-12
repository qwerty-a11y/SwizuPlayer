#include "NullOutput.h"

bool NullOutput::open(int sampleRate, int channels, SampleFormat format, QString *error)
{
    Q_UNUSED(error)
    /* 无设备可协商，直接采用调用方给出的参数 */
    m_rate = sampleRate > 0 ? sampleRate : 44100;
    m_channels = channels > 0 ? channels : 2;
    m_format = format == SampleFormat::Unknown ? SampleFormat::F32 : format;
    m_frames = 0;
    m_open = true;
    return true;
}

void NullOutput::close()
{
    stop();
    m_open = false;
    m_rate = 0;
    m_channels = 0;
}

bool NullOutput::start()
{
    if (!m_open)
        return false;
    m_timer.start();
    m_frames = 0;
    m_running = true;
    return true;
}

void NullOutput::stop()
{
    m_running = false;
}

qint64 NullOutput::framesRendered() const
{
    if (!m_running || m_rate <= 0)
        return m_frames;
    return (m_timer.elapsed() * m_rate) / 1000;
}
