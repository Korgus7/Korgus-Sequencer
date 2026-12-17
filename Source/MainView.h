#pragma once
#include <set>
#include <thread>
#include "UiCommon.h"

// meranie startu: casy krokov do start-log.txt v priecinku nastaveni
void bootLog (const juce::String& what);
void bootLogDir (const juce::File& dir);
#include "Engine.h"
#include "MpcOut.h"
#include <juce_gui_extra/juce_gui_extra.h>

// Okno s nastavenim zvuku (zvukova karta, ASIO, MIDI vstupy, latencia)
class SettingsComponent : public juce::Component, private juce::Timer
{
public:
    struct SecondInputUi { std::function<juce::StringArray()> list; std::function<juce::String()> current; std::function<void (const juce::String&)> set;
                           std::function<juce::Array<int>()> buffers; std::function<int()> curBuf; std::function<double()> rate; std::function<void (int)> setBuf; };
    SettingsComponent (juce::AudioDeviceManager&, std::function<void()> onPlugins, SecondInputUi second = {});
    void paint (juce::Graphics&) override;
    void resized() override;
private:
    void timerCallback() override;
    juce::AudioDeviceManager& dm;
    juce::AudioDeviceSelectorComponent selector;
    juce::Label info, hint;
    juce::TextButton pluginsButton;
    std::function<void()> onPluginsFn;
    SecondInputUi sec;
    juce::Label secLabel;
    juce::ComboBox secBox;
    juce::TextButton secHelp { "?" };
    juce::Label secBufLabel;
    juce::ComboBox secBufBox;
    void fillSecondBuf();
    void fillSecond();
    int lastSelH = -1;
};

// Hlavne okno: rozhranie sekvencera (HTML) + prepojenie so zvukovym motorom
juce::var readMidiFile (const juce::File&);

class MainView : public juce::Component,
                 private juce::ChangeListener,
                 private juce::Timer
{
public:
    // klavesnica do WebView2 (F3, medzernik...) - aj ked ju JUCE uz ma, MoveFocus sa zavola znova
    void focusWeb()
    {
        if (web == nullptr || ! web->isShowing()) return;
        if (web->hasKeyboardFocus (true)) web->giveAwayKeyboardFocus();
        web->grabKeyboardFocus();
    }
    explicit MainView (juce::ApplicationProperties&);
    ~MainView() override;
    void resized() override;
    // "Nauc sa zvuk" (beh na pozadi)
    void learnProgressMsg (int pct, const juce::String& msg);
    void learnFinished();

private:
    juce::WebBrowserComponent::Options makeOptions();
    std::optional<juce::WebBrowserComponent::Resource> getResource (const juce::String& url);
    void emit (const juce::String& id, const juce::var& v);

    // udalosti z rozhrania
    void onSong (const juce::var&);
    void onTransport (const juce::var&);
    void onNote (const juce::var&);
    void onTrackPlugin (const juce::var&);
    void onTrackFx (const juce::var&);
    void onFxMove (const juce::var&);
    void onAiContinue (const juce::var&);   // AI: pokracuj v mojej melodii
    std::atomic<bool> aiCancel { false }, aiBusy { false };   // presun / kopia efektu tahanim v mixpulte (ako v Cubase)
    void onOpenFx (const juce::var&);
    void onSelTrack (const juce::var&);
    void sendDevices();
    std::unique_ptr<juce::AudioPluginInstance> createInstance (const juce::PluginDescription&, const juce::MemoryBlock* state, bool instrument);
    bool loadFxForTrack (const juce::String& trackId, int idx, const juce::PluginDescription&, const juce::MemoryBlock* state, const juce::var& params = {});
    void openWindow (const juce::String& key, juce::AudioPluginInstance*, const juce::String& title);
    void onOpenPlugin (const juce::var&);
    void onSaveFile (const juce::var&);
    void onOpenSong (const juce::var&);
    void onReady();
    // sledovanie pohybu gombikov v pluginoch (nahravanie automatizacie)
    struct ParamWatch : juce::AudioProcessorListener
    {
        ParamWatch (MainView& m, juce::String t, int w, juce::AudioProcessor* p) : mv (m), track (std::move (t)), which (w), proc (p) {}
        void audioProcessorParameterChanged (juce::AudioProcessor*, int i, float v) override
        {
            if (i == captureIdx) mv.inspireCaptured (track);
            if (i == learnIdx) mv.inspireLearnReq (track);     // tlacidlo "Nauc sa zvuk" v Inspirii   // "Inspiracia" v Korgus Inspire (skryty parameter capture_seq)
            if (i == vocSrcIdx) mv.vocSrcChanged (track, v);   // vocoder v Inspirii: vybrana spevova stopa
            if (i == fxIdx) mv.inspFxChanged();                // FX v Inspirii zap / vyp - tlacidlo v hlavicke stopy
            mv.paramTouched (track, which, i, v, 0);
        }
        void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override {}
        void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int i) override { mv.paramTouched (track, which, i, -1, 1); }
        void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int i) override { mv.paramTouched (track, which, i, -1, 2); }
        MainView& mv; juce::String track; int which; juce::AudioProcessor* proc; int captureIdx = -1, vocSrcIdx = -1, learnIdx = -1, fxIdx = -1;
    };
    void inspireCaptured (const juce::String& track);
    void inspireLearnReq (const juce::String& track);          // z ktoreho kolvek vlakna; spracuje sa na hlavnom
    void vocSrcChanged (const juce::String& track, float v01);
    void inspFxChanged();
    static int inspFxIndex (juce::AudioProcessor* p);   // parameter "fx_all" v Inspirii, inak -1
    juce::String vocTracksTxt;
    void onInspireCapture (const juce::String& track);
    std::map<juce::String, int> inspLast;
    // len to, co hrac zahral (MIDI klavesy, klavesnica pocitaca) - nie prehravanie piesne; pre "Inspiraciu"
    struct LiveEv { double t; int k; float v; bool on; double pos; };
    std::map<juce::String, std::vector<LiveEv>> liveHist;
    juce::String selTrackId;
    void recordLive (const juce::String& track, int k, float v, bool on, double pos);
    juce::Array<juce::var> livePhrase (const juce::String& track, double& ppqOut);                      // posledne spracovane id zachytenia pre stopu
    void paramTouched (const juce::String& track, int which, int index, float v, int kind);
    void watchPlugin (const juce::String& track, int which, juce::AudioProcessor* p);
    void unwatchPlugin (const juce::String& track, int which);
    void onMoveFx (const juce::var& v);
    void bgLoad (const juce::StringArray& ids);
    std::map<juce::String, std::unique_ptr<ParamWatch>> watches;
    std::atomic<bool> autoRecOn { false };
    void runBootStep();
    void bootStatus (const juce::String& text, double progress);
    bool trackInSong (const juce::String& key) const;
    void onAiRequest (const juce::var&);
    void sendAiState();
    void onImportAudio (const juce::var&);
    void onAudioChunk (const juce::var&);
    void onNeedPeaks (const juce::var&);
    void onRecAudio (const juce::var&);
    void onExportWav (const juce::var&);
    void onExportStems (const juce::var&);
    void onChopClip (const juce::var&);
    void onBounce (const juce::var&);
    void sendMeters();
    bool metersLive = false;
    void onExportMp3 (const juce::var&);
    void onExportVideo (const juce::var&);
    void onMastering (const juce::var&);
    void onAnalyze (const juce::var&);
    void onRefLoad (const juce::String& path = {});
    void onRefMatch (const juce::var&);
    juce::File backupDir() const;
    void backupMaybe (const juce::String& text);
    void sendBackups();
    void loadBackup (const juce::String& name);
    juce::String lastBackupText;
    juce::Time lastBackupTime;
    void onSeparate (const juce::var&);
    void onAutotune (const juce::var&);
    void onDenoise (const juce::var&);
    void onFsList (const juce::var&);
    void onPackProject (const juce::var&);
    void sendMidiCc();
    void finishImport (const juce::File&, const juce::String& track, double bar, bool deleteAfter);
    void finishRecording();
    std::unique_ptr<SongData> parseCurrent (const juce::var&);
    AudioBufPtr clipBuffer (const juce::String& id, double alpha, int semi);
    std::set<juce::String> stretchPending;
    std::set<juce::String> bgLoading;   // zvuky, ktore sa prave nacitavaju na pozadi (start)

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;

    void sendPluginList();
    juce::Array<juce::PluginDescription> allPluginTypes() const;
    void sendTrackPlugins();
    bool loadPluginForTrack (const juce::String& trackId, const juce::PluginDescription&, const juce::MemoryBlock* state);
    void showSettings();
    void showPluginManager();
    juce::var collectPluginStates();
    void restorePluginStates (const juce::var& vst);
    void saveSession();
    void loadSession();
    void saveSettings();

    juce::ApplicationProperties& props;
    KorgusLookAndFeel lnf;
    juce::AudioDeviceManager deviceManager;
    Engine engine;
    std::unique_ptr<SecondInput> secondIn = std::make_unique<SecondInput>();
    juce::String mpcTrackId;
    std::unique_ptr<MpcOut> mpcOut = std::make_unique<MpcOut>();   // druhy vystup: zvuk do MPC na samplovanie
    static juce::File myKitsDir() { return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Korgus").getChildFile ("Moje sady"); }   // stopa MPC (externy nastroj)   // druhy zvukovy vstup (Windows Audio)
    void openSecondInput (const juce::String& name, bool save, int bufferSize = -1);
    juce::AudioPluginFormatManager formatManager;
    juce::KnownPluginList knownPlugins;
    juce::File dataDir;
    std::unique_ptr<AudioStore> store;
    juce::var lastSong;
    std::map<juce::String, juce::MemoryBlock> uploads;
    struct RecTrack { juce::String id; int a = 0, b = -1; bool noLat = false; std::vector<float> l, r; size_t pkDone = 0; };
    void sendLivePeaks();
    std::vector<RecTrack> recTracks;
    bool recOn = false, recFinishing = false;
    struct { bool on = false; double L = 0, R = 0, tempo = 120; } recLoop;   // cyklus pocas nahravania (takes)
    juce::uint32 recStopTime = 0;
    std::atomic<bool> exporting { false };

    std::unique_ptr<juce::WebBrowserComponent> web;
    std::map<juce::String, std::unique_ptr<PluginWindow>> pluginWindows;
    // klavesnica pocitaca hra aj v oknach pluginov (system posiela klavesy natívnemu oknu, nie JUCE)
    struct KbdPoll;
    std::unique_ptr<KbdPoll> kbdPoll;
    void onKbdState (const juce::var&);
    std::unique_ptr<juce::DocumentWindow> settingsWindow;
    std::unique_ptr<PluginManagerWindow> managerWindow;
    std::unique_ptr<juce::FileChooser> chooser;
    std::function<void (const juce::File&)> pendingFileCb;   // sampler caka na subor z prehliadaca

    std::map<juce::String, juce::PluginDescription> trackDesc;   // ktory plugin ma ktora stopa
    std::map<juce::String, std::map<int, juce::PluginDescription>> fxDesc;   // efekty stop
    std::set<juce::String> arpTracks;                                        // stopy s Korgus Arp
    bool setArp (const juce::String& trackId, bool on, const juce::MemoryBlock* state);
    juce::var pendingSession;                                    // pluginy z minulého spustenia
    int tunerTick = 0;                                           // ladicka (posiela vysku tonu 15x za sekundu)
    void sendTuner();
    void checkForUpdate (bool manual = false);
    void updateByFiles();
    juce::String currentVersion();   // verzia programu alebo novsieho rozhrania korgus-ui.html
    void onLearnSound (const juce::var&);
    struct LearnJob;
    std::unique_ptr<LearnJob> learnJob;
    juce::MemoryBlock learnPrev;      // stav Inspire pred ucenim (na vratenie)
    juce::String learnTarget;
    void addRecent (const juce::File& f);
    void sendRecent();
    // ochrana pred padajucimi pluginmi
    bool isHeld (const juce::PluginDescription& d) const;
    bool isOwnPlugin (const juce::PluginDescription& d) const;
    void unblockPlugin (const juce::String& uid);   // vstavany alebo Korgus plugin dodany s programom
    juce::StringArray enabledPlugins;          // povolene cudzie pluginy (uid); ostatne sa nenacitaju
    void holdEntry (const juce::String& trackId, const juce::var& t, int fxIdx);
    void mergeHeld (juce::var& states) const;
    void sendCrashInfo();
    juce::StringArray blockedPlugins;          // "uid\tnazov"
    juce::String crashSkipUid, crashName, crashWhere;
    bool crashed = false;
    juce::var held;                            // pluginy, ktore sa po pade nenacitali (stav zostava ulozeny)
    void onUpdateNow();
    juce::String updUrl, updVer;
    juce::var updFiles;   // subory na vymenu bez instalatora (latest.json "files")
    std::atomic<bool> updBusy { false };
    bool sessionApplied = false;
    bool booting = true, booted = false;
    bool restoringPlugins = false;          // nastroje stop sa dociitavaju po zobrazeni piesne
    std::thread audioInit;                  // zvukova karta sa otvara popri nacitani (nie pri ASIO)
    std::atomic<bool> audioBusy { false };
    void finishAudioInit();
    std::vector<std::pair<juce::String, std::function<void()>>> bootSteps;
    size_t bootIndex = 0;
    double lastSentPos = -1;
    bool lastPlaying = false, lastCounting = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainView)
};
