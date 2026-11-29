#include "MpcOut.h"
juce::String sk (const char* utf8);

bool MpcOut::ensureOpen (juce::String& error)
{
    if (device != nullptr && device->isOpen()) return true;
   #if JUCE_WINDOWS
    if (type == nullptr) type.reset (juce::AudioIODeviceType::createAudioIODeviceType_WASAPI (juce::WASAPIDeviceMode::shared));
   #elif JUCE_ALSA
    if (type == nullptr) type.reset (juce::AudioIODeviceType::createAudioIODeviceType_ALSA());
   #endif
    if (type == nullptr) { error = sk ("Windows Audio nie je dostupné."); return false; }
    type->scanForDevices();
    juce::String name;
    for (auto& d : type->getDeviceNames (false)) if (d.containsIgnoreCase ("MPC")) { name = d; break; }
    if (name.isEmpty()) { error = sk ("Výstup MPC sa nenašiel – zapoj MPC cez USB."); return false; }
    std::unique_ptr<juce::AudioIODevice> d (type->createDevice (name, {}));
    if (d == nullptr) { error = sk ("Výstup MPC sa nedá otvoriť."); return false; }
    juce::BigInteger outs; outs.setRange (0, juce::jmax (1, juce::jmin (2, d->getOutputChannelNames().size())), true);
    const auto rates = d->getAvailableSampleRates();
    double rate = 48000.0;
    if (! rates.isEmpty() && ! rates.contains (rate)) rate = rates.contains (44100.0) ? 44100.0 : rates.getLast();
    error = d->open ({}, outs, rate, d->getDefaultBufferSize());
    if (error.isNotEmpty()) return false;
    devName = name;
    device = std::move (d);
    device->start (this);
    return true;
}

double MpcOut::play (const juce::AudioBuffer<float>& src, int start, int len, double srcRate, juce::String& error)
{
    if (! ensureOpen (error)) return -1.0;
    start = juce::jlimit (0, juce::jmax (0, src.getNumSamples() - 1), start);
    len = juce::jlimit (0, src.getNumSamples() - start, len);
    if (len <= 0) { error = sk ("Zvuk je prázdny."); return -1.0; }
    const double dr = device->getCurrentSampleRate(), ratio = srcRate / juce::jmax (1.0, dr);
    const int outLen = (int) std::ceil (len / ratio) + 8;
    auto b = std::make_shared<juce::AudioBuffer<float>> (2, outLen);
    b->clear();
    for (int c = 0; c < 2; ++c)
    {
        juce::LagrangeInterpolator li;
        li.process (ratio, src.getReadPointer (juce::jmin (c, src.getNumChannels() - 1), start), b->getWritePointer (c), outLen - 8, len, 0);
    }
    {
        const juce::SpinLock::ScopedLockType l (lock);
        buf = b; pos = 0;
    }
    return len / srcRate;
}

void MpcOut::stop()
{
    const juce::SpinLock::ScopedLockType l (lock);
    buf.reset(); pos = 0;
}

void MpcOut::close()
{
    if (device != nullptr) { device->stop(); device->close(); device.reset(); }
    stop();
    devName.clear();
}

void MpcOut::audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int numOut, int n, const juce::AudioIODeviceCallbackContext&)
{
    for (int c = 0; c < numOut; ++c) if (out[c] != nullptr) juce::FloatVectorOperations::clear (out[c], n);
    const juce::SpinLock::ScopedTryLockType l (lock);
    if (! l.isLocked() || buf == nullptr) return;
    const int k = juce::jmin (n, buf->getNumSamples() - pos);
    if (k > 0)
        for (int c = 0; c < numOut; ++c)
            if (out[c] != nullptr) juce::FloatVectorOperations::copy (out[c], buf->getReadPointer (juce::jmin (c, 1), pos), k);
    pos += juce::jmax (0, k);
    if (pos >= buf->getNumSamples()) buf.reset();
}
