#pragma once
#include <juce_audio_devices/juce_audio_devices.h>
#include <memory>

// Druhy vystup: zvuk z Korgusa priamo do AKAI MPC cez USB (MPC ho nasampluje v Sample Record, zdroj USB).
// Vlastne zariadenie Windows Audio (WASAPI), nezavisle od hlavnej karty (ASIO).
class MpcOut final : private juce::AudioIODeviceCallback
{
public:
    ~MpcOut() override { close(); }
    // prehra zvuk do MPC; vrati dlzku v sekundach, alebo < 0 a chybu
    double play (const juce::AudioBuffer<float>& src, int start, int len, double srcRate, juce::String& error);
    void stop();
    void close();
    juce::String deviceName() const { return devName; }

private:
    bool ensureOpen (juce::String& error);
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int numOut, int n, const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override {}
    void audioDeviceStopped() override {}

    std::unique_ptr<juce::AudioIODeviceType> type;
    std::unique_ptr<juce::AudioIODevice> device;
    juce::String devName;
    juce::SpinLock lock;
    std::shared_ptr<juce::AudioBuffer<float>> buf;   // uz prevzorkovane na vzorkovanie zariadenia
    int pos = 0;
};
