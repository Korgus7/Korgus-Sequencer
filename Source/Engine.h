#pragma once
#include "SecondInput.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include <atomic>
#include <array>
#include "AudioStore.h"
#include "BuiltinFx.h"

// Jedna nota na casovej osi (v krokoch = 1/16)
struct CcEv
{
    double start = 0;
    int ctrl = 1;      // 0..127 = CC, 128 = pitch bend
    int value = 0;     // CC 0..127, pitch bend 0..16383
};

struct NoteEv
{
    double start = 0, end = 0;
    int pitch = 60;
    float vel = 0.8f;
};

// Zvukovy klip na audio stope
struct ClipEv
{
    double start = 0;     // krok zaciatku
    double off = 0;       // posun v subore (s)
    double dur = 0;       // dlzka (s)
    double fi = 0, fo = 0; // nabeh / dobeh (s)
    double fic = 0, foc = 0; // tvar nabehu / dobehu: -1 pomaly .. 0 rovno .. +1 rychlo
    bool xfi = false, xfo = false;   // automaticke prelinanie s inym klipom (krivka s rovnakym vykonom)
    float gain = 1;
    AudioBufPtr buf;
};

// Uder bicich zo samplu
// Uprava zvuku nastroja bicich (editor samplu): vyska, filter, obalky, hlasitost
struct DrumSet
{
    bool on = false;
    float tr = 0, tune = 0, pEnv = 0, pA = 0, pH = 0, pD = 0.3f, pVel = 0;                 // vyska (poltony, centy), obalka vysky
    bool fOn = false, soft = true; int fType = 0;                                          // filter: 0 dolny, 1 horny, 2 pasmovy
    float cut = 20000, res = 0, fEnv = 0, fA = 0, fH = 0, fD = 0.3f, fVel = 0, drive = 0, punch = 0;
    float gain = 0, pan = 0, aA = 0, aH = 2, aD = 4, aVel = 1;                              // hlasitost (dB), panorama, obalka (aH>=2 / aD>=4 = bez konca)
};

struct HitEv
{
    double start = 0;
    AudioBufPtr buf;
    float gain = 1;
    int lane = 0;
};

// Krivka automatizacie: type 0 = hlasitost, 1 = panorama, 2 = parameter pluginu (which 0 = nastroj, 1..4 = efekt)
struct AutoLane
{
    int type = 0, which = 0, param = 0;
    std::vector<std::pair<double, float>> pts;   // krok, hodnota 0..1 (zoradene)
    float valueAt (double step) const
    {
        if (pts.empty()) return 0;
        if (step <= pts.front().first) return pts.front().second;
        if (step >= pts.back().first) return pts.back().second;
        auto it = std::upper_bound (pts.begin(), pts.end(), step, [] (double v, const std::pair<double, float>& p) { return v < p.first; });
        const auto& b = *it; const auto& a = *(it - 1);
        const double t = (step - a.first) / juce::jmax (1.0e-9, b.first - a.first);
        return (float) (a.second + (b.second - a.second) * t);
    }
};

struct TrackData
{
    float vol = 0.8f, pan = 0;  // zakladna hlasitost a panorama (pre automatizaciu)
    std::vector<AutoLane> autos;
    std::vector<HitEv> hits;    // zoradene podla start
    std::array<DrumSet, 16> dset {};   // uprava zvuku nastrojov bicich
    bool isAudio = false;
    bool monitor = false;       // odposluch vstupu (audio stopa)
    int inA = 0, inB = -1;      // vstupne kanaly zvukovky (inB = -1 -> mono)
    std::vector<ClipEv> clips;
    int slot = -1;              // index slotu s pluginom v Engine
    int channel = 1;            // MIDI kanal pre VST nastroj
    float gainL = 1, gainR = 1; // hlasitost + panorama
    bool audible = true;        // nie je stlmena / je solo
    float send[2] { 0, 0 };     // posielanie do FX 1 / FX 2 (za hlasitostou)
    bool isKey = false;         // klucova stopa pre sidechain
    int group = -1;             // index skupiny v SongData::groups (-1 = rovno na master)
    unsigned fxOff = 0;         // vypnute efekty (bity 0..3)
    std::vector<NoteEv> notes;  // zoradene podla start
    std::vector<CcEv> ccs;      // MIDI CC a pitch bend, zoradene podla start
    bool frozen = false;        // zmrazena stopa: hra sa nahrane audio, nastroj a efekty sa nepocitaju
    int midiOutCh = 0;          // hra aj na externom MIDI zariadeni (AKAI MPC) na tomto kanali (0 = nie)
    int retA = -1, retB = -1;   // navrat zvuku externeho nastroja (vstupne kanaly) - stopa MPC
    bool isDrum = false;
};

// Skupinova stopa (zbernica): stopy sa do nej scitaju, potom jej efekty, hlasitost a panorama -> master
struct GroupData
{
    int slot = -1;
    float gainL = 1, gainR = 1;
    bool audible = true;
    unsigned fxOff = 0;
    float send[2] { 0, 0 };
};

struct SongData
{
    double tempo = 120, endStep = 512, locL = 0, locR = 64;
    // zmeny tempa: body (krok, BPM), linearne prechody; prazdne = stale tempo
    std::vector<std::pair<double, double>> tempoPts;
    double tempoAt (double step) const
    {
        if (tempoPts.empty() || step <= tempoPts.front().first) return tempoPts.empty() ? tempo : tempoPts.front().second;
        for (size_t i = 0; i + 1 < tempoPts.size(); ++i)
        {
            const auto& a = tempoPts[i]; const auto& b = tempoPts[i + 1];
            if (step < b.first) return a.second + (b.second - a.second) * (step - a.first) / juce::jmax (1.0e-9, b.first - a.first);
        }
        return tempoPts.back().second;
    }
    // sekundy medzi krokmi a < b
    double secondsBetween (double a, double b) const
    {
        if (b <= a) return 0;
        if (tempoPts.size() < 2) return (b - a) * 15.0 / tempoAt (a);
        double t = 0, x = a;
        while (x < b - 1.0e-12)
        {
            double segEnd = b;   // koniec useku s linearnym tempom
            for (const auto& q : tempoPts) if (q.first > x + 1.0e-12) { segEnd = juce::jmin (b, q.first); break; }
            const double b0 = tempoAt (x), b1 = tempoAt (segEnd), len = segEnd - x;
            if (std::abs (b1 - b0) < 1.0e-9) t += len * 15.0 / b0;
            else t += 15.0 * len / (b1 - b0) * std::log (b1 / b0);
            x = segEnd;
        }
        return t;
    }
    // krok, na ktory sa pride z kroku a za 'secs' sekund
    double advance (double a, double secs) const
    {
        if (tempoPts.size() < 2) return a + secs * tempoAt (a) / 15.0;
        double x = a, left = secs;
        for (int guard = 0; guard < 1000 && left > 1.0e-12; ++guard)
        {
            double segEnd = 1.0e12;
            for (const auto& q : tempoPts) if (q.first > x + 1.0e-12) { segEnd = q.first; break; }
            const double need = segEnd < 1.0e11 ? secondsBetween (x, segEnd) : 1.0e18;
            if (need >= left)
            {
                const double b0 = tempoAt (x);
                if (segEnd >= 1.0e11) return x + left * b0 / 15.0;
                const double k = (tempoAt (segEnd) - b0) / (segEnd - x);   // BPM na krok
                if (std::abs (k) < 1.0e-12) return x + left * b0 / 15.0;
                return x + b0 / k * (std::exp (k * left / 15.0) - 1.0);
            }
            left -= need; x = segEnd;
        }
        return x;
    }
    int keyTonic = -1, keyScale = -1;            // tonina piesne (tonika 0..11, 0 dur / 1 moll), -1 = nezname
    std::vector<BuiltinFx::ChordSpan> chords;    // akordova stopa (zoradene podla kroku)
    float masterGain = 1;
    float auxGain[2] { 1, 1 };  // navrat FX 1 / FX 2
    unsigned masterFxOff = 0, auxFxOff[2] { 0, 0 };   // vypnute efekty mastra a FX 1/2
    bool loopOn = false, click = false;
    std::vector<TrackData> tracks;
    std::vector<GroupData> groups;
};

// Zvukovy motor: prehrava piesen cez VST nastroje stop, ziva hra z MIDI, metronom a odpocet
class Engine : public juce::AudioIODeviceCallback,
               public juce::MidiInputCallback
{
public:
    Engine();
    ~Engine() override;

    //== volane z hlavneho vlakna
    int  getOrCreateSlot (const juce::String& trackId);
    void setSong (std::unique_ptr<SongData>);
    // okamzita zmena zvuku nastroja bicich z editora (plati, kym nepride nova verzia piesne)
    void setDrumSetLive (int slot, int lane, const DrumSet& d);
    void killSlotVoices (int slot) { if (juce::isPositiveAndBelow (slot, (int) slots.size())) slots[(size_t) slot]->killVoices.store (true); }
    void play (double fromStep, int countInBars);
    void stop();
    void panic();   // Reset MIDI
    void setPosition (double step);
    void liveNote (int slot, int pitch, float vel, bool on);
    void setSelectedSlot (int slot)                 { selectedSlot = slot; }
    // druhy vstup (ina karta cez Windows Audio) - jeho kanaly sa pridaju za vstupy hlavnej karty
    void setSecondInput (SecondInput* si)           { second.store (si); }
    int  secondInputBase() const                    { return secBase.load(); }   // index prveho kanala druheho vstupu (-1 = nie je)
    void setInTranspose (int semi)                  { inTranspose = juce::jlimit (-48, 48, semi); }   // transpozicia vstupu z klaves (vybrana stopa)
    int  getInTranspose() const                     { return inTranspose.load(); }
    // dalsie zapnute stopy, na ktorych MIDI klavesy hraju naraz (ako v Cubase); max 8
    void setExtraSlots (const std::vector<int>& v)
    {
        const juce::SpinLock::ScopedLockType l (filterLock);
        numExtra = 0;
        for (int x : v) if (numExtra < 8) extraSlots[(size_t) numExtra++] = x;
    }
    void setTrackPlugin (int slot, std::unique_ptr<juce::AudioPluginInstance>);
    juce::AudioPluginInstance* getPlugin (int slot);
    static constexpr int numFx = 4;
    void setTrackFx (int slot, int index, std::unique_ptr<juce::AudioPluginInstance>);
    juce::AudioPluginInstance* getFx (int slot, int index);
    void moveTrackFx (int slot, int from, int to);   // zmena poradia efektov (instancie aj s nastavenim)
    void notifyNewSong();     // nova / nacitana pieseň: efekty zabudnu naucene (Korgus Master)
    void setTrackMidiFx (int slot, std::unique_ptr<juce::AudioPluginInstance> p);   // arpeggiator pred nastrojom
    // referencna piesen (A/B): pri zapnuti a prehravani znie namiesto mixu
    void setReference (AudioBufPtr buf, float gain) { const juce::SpinLock::ScopedLockType l (refLock); refBuf = std::move (buf); refGain = gain; }
    std::atomic<bool> refOn { false };
    // metronom: zapnuty, hlasitost 0..1, zvuk 0-3, zvyraznit 1. dobu, delenie v krokoch (4 = stvrtove, 2 = osminove, 1 = sestnastinove)
    std::atomic<bool> metroOn { false }, metroAcc { true }, metroTest { false };
    std::atomic<float> metroVol { 0.8f };
    std::atomic<int> metroSnd { 0 }, metroSub { 4 };
    juce::AudioPluginInstance* getMidiFx (int slot);
    void setMidiFilter (const juce::String& deviceId);
    // vysky, ktore sa z MIDI kláves nemaju posielat do stopy (bicie s vlastnymi samplami – tie zahra program sam)
    void setSkipPitches (const std::vector<int>& v)
    {
        const juce::SpinLock::ScopedLockType l (filterLock);
        skipPitch.fill (false);
        for (int x : v) if (juce::isPositiveAndBelow (x, 128)) skipPitch[(size_t) x] = true;
    }
    void triggerSample (int slot, AudioBufPtr buf, float gain, int lane);   // ziva hra / nahlad samplu
    juce::String getSlotTrackId (int slot);
    int  getNumSlots();

    // nahravanie zo vstupu zvukovky (aj viac stop naraz)
    struct RecSpec { int a = 0, b = -1; };
    void   startRecording (const std::vector<RecSpec>&);
    void   stopRecording()           { recArmed = false; }
    bool   hasRecStarted() const     { return recActive.load(); }
    double getRecStartStep() const   { return recStartStep.load(); }
    void   drainRecording (int index, std::vector<float>& left, std::vector<float>& right);

    // export do WAV (zvukovka musi byt odpojena)
    std::atomic<double> exportStart { 0.0 };   // zaciatok exportu (krok) - lokator L, ak sa exportuje len usek
    bool renderOffline (const SongData&, double endStep, double tailSec, juce::AudioFormatWriter&,
                        const std::function<bool (double)>& progress);
    double getSampleRate() const     { return sampleRate; }
    int    getBlockSize() const      { return blockSize; }

    double getPosition() const       { return publicPos.load(); }
    bool   isPlaying() const         { return state.load() == playing; }
    bool   isCounting() const        { return state.load() == counting; }
    int    getCountBeat() const      { return countBeat.load(); }
    int    getCountTotal() const     { return countTotal.load(); }

    // MIDI z klaves - zavolane na hlavnom vlakne (pre nahravanie a krokovy vstup)
    std::function<void (int pitch, float vel, bool on, double pos, bool fromMpc)> onMidiIn;
    // stopa MPC (externy nastroj): udery z MPC idu len do nej, nikam inam
    void setMpcSlot (int s) { mpcSlot.store (s); }
    // meranie oneskorenia MPC: posle uder a caka na zvuk na druhom vstupe; vysledok v ms (-1 = nic neprislo)
    void startMpcPing (int note);
    void setPingChannel (int ch) { pingCh.store (ch); }
    double takeMpcPing() { return pingResult.exchange (-2.0); }
    // synchronizacia MIDI Clock: 0 vypnuta, 1 Korgus vedie (posiela clock, start, stop), 2 ovladac vedie (Korgus nasleduje)
    void setSync (int mode, const juce::String& outId);
    // noty stop s midiOutCh idu na MIDI vystup (MPC ako zvukovy modul); drumMap = nota bicich -> nota padu MPC
    void setNoteOut (const juce::String& outId);
    void setDrumOutMap (const juce::Array<int>& m) { for (int k = 0; k < 128; ++k) drumOutMap[(size_t) k].store (k < m.size() ? m[k] : k); }
    // prichadzajuca synchronizacia: kind 0 tempo (v = BPM), 1 start, 2 pokracovat, 3 stop, 4 pozicia (v = 16-tiny)
    std::function<void (int kind, double v)> onSyncIn;

    //== AudioIODeviceCallback
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const*, int, int,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override;
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;

    // MIDI learn: prijate CC (kanal 1..16, cislo, hodnota) pre UI a CC, ktore uz nejdu do nastroja
    struct CcIn { uint8_t ch, cc, val; };
    int takeCcIn (CcIn* out, int max)
    {
        const auto sc = ccFifo.read (juce::jmin (max, ccFifo.getNumReady()));
        int n = 0;
        for (int k = 0; k < sc.blockSize1; ++k) out[n++] = ccBuf[(size_t) (sc.startIndex1 + k)];
        for (int k = 0; k < sc.blockSize2; ++k) out[n++] = ccBuf[(size_t) (sc.startIndex2 + k)];
        return n;
    }
    // kluce: (kanal-1)*128 + CC; noty (pady ako tlacidla) 2048 + (kanal-1)*128 + nota
    void setCcMapped (const juce::Array<int>& keys)
    {
        for (auto& a : ccMapped) a.store (false);
        for (int k : keys) if (juce::isPositiveAndBelow (k, 2 * 16 * 128)) ccMapped[(size_t) k].store (true);
    }
    // pady MPC -> bicie: nota z ovladaca -> nota bicich (-1 = bez zmeny); prazdne = vypnute
    void setPadMap (const juce::Array<int>& m)
    {
        for (int k = 0; k < 128; ++k) padMap[(size_t) k].store (k < m.size() ? m[k] : -1);
    }
    juce::AbstractFifo ccFifo { 512 };
    std::array<CcIn, 512> ccBuf {};
    std::array<std::atomic<bool>, 2 * 16 * 128> ccMapped {};
    std::atomic<bool> learnNotes { false };
    std::atomic<bool> monitorNotes { false };   // okno MIDI ovladacov: udery padov sa ukazu (nota hra normalne)   // pocas MIDI learn idu aj noty do rozhrania (nehraju)
    // MIDI Clock von: audio vlakno zapise spravy s casom, vlakno ich posle presne v case
    struct ClockMsg { uint8_t status; int16_t spp; double atMs; };
    struct ClockSender : juce::Thread
    {
        ClockSender (Engine& e) : juce::Thread ("Korgus MIDI Clock"), en (e) {}
        void run() override;
        Engine& en;
    };
    juce::AbstractFifo clkFifo { 1024 };
    std::array<ClockMsg, 1024> clkBuf {};
    std::unique_ptr<juce::MidiOutput> clockOut;
    struct NoteMsg { uint8_t b0, b1, b2; double atMs; };
    juce::AbstractFifo noteFifo { 4096 };
    std::array<NoteMsg, 4096> noteBuf {};
    std::unique_ptr<juce::MidiOutput> noteOut;
    juce::CriticalSection noteOutLock;
    std::array<std::atomic<int>, 128> drumOutMap {};
    std::atomic<bool> noteOutOn { false };
    struct NoteSender : juce::Thread { explicit NoteSender (Engine& e) : Thread ("Korgus MIDI out"), en (e) {} void run() override; Engine& en; };
    std::unique_ptr<NoteSender> noteThread;
    void pushNoteOut (const juce::MidiBuffer& mb, int n, int ch, bool drum, const juce::MidiBuffer& skip, bool offsOnly = false);
    std::atomic<double> mpcLatMs { 0.0 };
    std::atomic<int> mpcSlot { -1 };
    std::atomic<int> pingState { 0 };        // 0 nic, 1 caka na zvuk
    std::atomic<double> pingSentMs { 0 }, pingResult { -2.0 };
    std::atomic<int> pingCh { 1 };   // oneskorenie zvuku MPC - noty sa poslu o tolko skor
public:
    void setMpcLatency (double ms) { mpcLatMs = juce::jlimit (0.0, 100.0, ms); }
private:
    std::unique_ptr<ClockSender> clockThread;
    juce::CriticalSection clockOutLock;
    std::atomic<int> syncMode { 0 };
    double clkPhase = 0; int clkLastState = 0;
    int preRollLeft = 0;   // Korgus vedie MPC: Korgus zacne o oneskorenie MPC neskor, nech zvuk MPC sedi
public:
    std::atomic<double> clockLeadMs { 0.0 };
private:
    double inLastTick = 0, inIntSum = 0; int inIntN = 0; double inLastBpm = 0;
    void clockPush (uint8_t st, int spp, double atMs)
    {
        const auto sc = clkFifo.write (1);
        if (sc.blockSize1 > 0) clkBuf[(size_t) sc.startIndex1] = { st, (int16_t) spp, atMs };
        else if (sc.blockSize2 > 0) clkBuf[(size_t) sc.startIndex2] = { st, (int16_t) spp, atMs };
    }
    std::array<std::atomic<int>, 128> padMap {};
    juce::MidiInput* lastPadSrc = nullptr; bool lastPadIsMpc = false;   // len MIDI vlakno

private:
    enum State { stopped, counting, playing };

    // merace hlasitosti (spicka od posledneho citania) podla indexu slotu
    static constexpr int maxMeters = 512;
    std::array<std::atomic<float>, maxMeters * 2> meters {};
    void meterPut (int slot, float l, float r)
    {
        if (! juce::isPositiveAndBelow (slot, maxMeters)) return;
        auto& a = meters[(size_t) slot * 2]; auto& b = meters[(size_t) slot * 2 + 1];
        if (l > a.load (std::memory_order_relaxed)) a.store (l, std::memory_order_relaxed);
        if (r > b.load (std::memory_order_relaxed)) b.store (r, std::memory_order_relaxed);
    }
public:
    // spicka L/R od posledneho volania (a vynuluje ju)
    std::pair<float, float> takeMeter (int slot)
    {
        if (! juce::isPositiveAndBelow (slot, maxMeters)) return { 0.0f, 0.0f };
        return { meters[(size_t) slot * 2].exchange (0.0f), meters[(size_t) slot * 2 + 1].exchange (0.0f) };
    }
private:
    struct Slot
    {
        juce::String trackId;
        int channel = 1;
        std::unique_ptr<juce::AudioPluginInstance> plugin;
        std::array<std::unique_ptr<juce::AudioPluginInstance>, numFx> fx;
        juce::MidiBuffer midi;
        juce::MidiBuffer extIn;   // zive udery z MPC v tomto bloku (MPC ich uz zahralo samo)
        juce::AudioBuffer<float> buf;
        std::vector<std::pair<int, double>> active; // pitch, koniec
        float curL = -1, curR = -1;                        // posledne zosilnenie (plynuly prechod)
        std::vector<std::pair<int, float>> lastParams;     // posledne nastavene parametre z automatizacie
        std::unique_ptr<juce::AudioPluginInstance> midiFx;   // MIDI efekt pred nastrojom (Korgus Arp)
        struct Voice { AudioBufPtr buf; juce::int64 pos = 0; float gain = 1; int lane = 0; int fade = -1; int fadeLen = 64;
                       DrumSet ds; double rpos = 0; float t = 0, fc = 0, s1[4] {}, s2[4] {}; float g = 0, k = 2; int cnt = 0; };
        std::array<DrumSet, 16> dset {};   // aktualne upravy nastrojov (z piesne)
        std::atomic<bool> killVoices { false };   // "Vsetky noty vyp." z editora zvuku
        double sr = 48000;
        std::vector<Voice> voices;
        void addVoice (AudioBufPtr b, juce::int64 pos, float gain, int lane);
        void renderVoices (juce::AudioBuffer<float>& dst, int n);
        static bool renderEdited (Voice& v, float* oL, float* oR, int n, double sr);
        void prepare (double sr, int bs);
        int  numChans() const;
    };
    struct Rec
    {
        explicit Rec (int cap) : fifo (cap), l ((size_t) cap), r ((size_t) cap) {}
        int a = 0, b = -1;
        juce::AbstractFifo fifo;
        std::vector<float> l, r;
    };

    struct Live { int slot; juce::MidiMessage msg; bool ext = false; };   // ext = prislo z MPC (neposielat spat)
    struct Cmd  { int type; double a; int b; };   // 1=play 2=stop 3=setPos

    void process (const float* const* in, int numIn, float* const* out, int numOut, int n, const SongData* forced);
    void renderSegment (const SongData&, double p0, double p1, int off, int len, double samplesPerStep);
    void mixClips (const TrackData&, juce::AudioBuffer<float>& dst, double p0, int off, int len, double samplesPerStep);
    void forEachPlugin (const std::function<void (juce::AudioPluginInstance&)>&);
    void captureInput (int off, int len, double p0);
    void allNotesOff (int sampleOffset, bool hard);
    void addClick (int offset, int level);   // 0 = prva doba taktu, 1 = doba, 2 = delenie
    void renderClicks (float* const* out, int numOut, int n);

    juce::CriticalSection slotLock;
    std::vector<std::unique_ptr<Slot>> slots;

    std::atomic<SongData*> song { nullptr };
    struct LiveDrumSet { int slot, lane; DrumSet ds; };
    juce::SpinLock liveLock; std::vector<LiveDrumSet> liveSets;
    std::vector<std::unique_ptr<SongData>> songHistory;   // stare verzie sa mazu neskor (nie v audio vlakne)

    juce::AbstractFifo liveFifo { 512 };
    std::vector<Live> liveBuf { 512 };
    juce::SpinLock cmdLock;
    std::vector<Cmd> cmds;

    std::atomic<int> inTranspose { 0 };
    std::atomic<SecondInput*> second { nullptr };
    std::atomic<int> secBase { -1 };
    std::vector<float> secL, secR;
    std::array<const float*, 66> inPtrs {};
    std::array<int, 128> inHeld {};   // ktory tón hra drzana klavesa (pre spravne pustenie po zmene transpozicie)
    std::atomic<int> state { stopped }, selectedSlot { -1 }, countBeat { 0 }, countTotal { 0 };
    std::atomic<double> publicPos { 0 };
    std::atomic<double> publicMs { 0 }, publicSps { 8.0 }, outLatSec { 0.01 };   // pre presny cas MIDI noty pri nahravani
    double pos = 0, sampleRate = 44100, startAfterCount = 0;

    // poloha a tempo pre pluginy (synchronizacia s tempom)
    struct HostHead : juce::AudioPlayHead
    {
        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo i;
            i.setBpm (bpm);
            i.setTimeSignature (TimeSignature { 4, 4 });
            i.setPpqPosition (ppq);
            i.setPpqPositionOfLastBarStart (std::floor (ppq / 4.0) * 4.0);
            i.setTimeInSamples (samples);
            i.setTimeInSeconds (sr > 0 ? (double) samples / sr : 0.0);
            i.setIsPlaying (playing);
            return i;
        }
        double bpm = 120, ppq = 0, sr = 44100;
        juce::int64 samples = 0;
        bool playing = false;
    } head;
    int blockSize = 512;
    double countSamples = 0, beatSamples = 0;
    int countBeatsLeft = 0;

    // nahravanie
    std::atomic<bool> recArmed { false }, recActive { false }, recStopped { false };
    std::atomic<double> recStartStep { 0 };
    std::vector<std::unique_ptr<Rec>> recs;
    std::atomic<int> numRecs { 0 };
    juce::MidiBuffer fxMidi, trackMidi;   // trackMidi: MIDI stopy pre efekty s acceptsMidi (Korgus Vocoder)
    juce::SpinLock filterLock, trigLock;
    struct Trig { int slot; AudioBufPtr buf; float gain; int lane; };
    std::vector<Trig> trigs;
    juce::String midiFilter;
    const float* const* curIn = nullptr;
    int curNumIn = 0;
    float* const* curOut = nullptr;
    int curNumOut = 0;
    std::atomic<bool> offline { false };
    std::atomic<int> postFade { 0 };   // po exporte plynuly nabeh vystupu (vzorky)
    int masterSlot = -1;
    std::array<int, 8> extraSlots {}; int numExtra = 0;
    std::array<bool, 128> skipPitch {};
public:
    std::atomic<int> velCurve { 1 };
private:
    int auxSlot[2] { -1, -1 };
    juce::AudioBuffer<float> keyBuf { 2, 512 };   // sidechain kluc
    AudioBufPtr refBuf;
    float refGain = 1.0f;
    juce::SpinLock refLock;
    std::vector<int> order;                       // poradie spracovania stop
    const SongData* curSongData = nullptr;        // piesen v aktualnom bloku  // sloty "__aux1", "__aux2" (spolocne efekty)
public:
    std::atomic<bool> bypassMaster { false };   // export stop: bez efektov a hlasitosti mastra
    // ladicka: posledne vzorky zvoleneho vstupu (zapisuje audio vlakno)
    static constexpr int tunerSize = 8192;
    std::atomic<int> tunerCh { -1 };
    std::atomic<unsigned> tunerW { 0 };
    float tunerBuf[tunerSize] {};
private:   // slot "__master" s efektmi celej piesne

    // metronom
    int clickLeft = 0, clickLen = 0, clickDelay = 0;
    double clickPhase = 0, clickInc = 0, clickPhase2 = 0, clickInc2 = 0;
    float clickAmp = 0, clickNoise = 0; int clickSndCur = 0; juce::Random clickRnd;
    double lastBeatStep = -1;
};
