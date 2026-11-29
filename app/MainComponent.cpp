#include "MainComponent.h"

#if SUBGUARD_HAS_LOGO
 #include <SubGuardAssets.h>
#endif

namespace subguard
{

namespace
{
    constexpr double preferredSampleRate = 48000.0;
    constexpr double lfeInBandGainDb = 10.0;    // cinema B-chain: LFE plays 10 dB above a screen channel
    constexpr int headerHeight = 170, barHeight = 38;
}

//==============================================================================
LabelledSlider::LabelledSlider (const juce::String& text, double min, double max, double step, double initial)
{
    caption.setText (text, juce::dontSendNotification);
    caption.setFont (uiFont (13.0f));
    valueLabel.setFont (uiFont (13.0f));
    valueLabel.setJustificationType (juce::Justification::centredRight);

    slider.setSliderStyle (juce::Slider::LinearHorizontal);
    slider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    slider.setRange (min, max, step);
    slider.setValue (initial, juce::dontSendNotification);
    slider.onValueChange = [this]
    {
        refresh();

        if (onChange)
            onChange();
    };

    addAndMakeVisible (caption);
    addAndMakeVisible (valueLabel);
    addAndMakeVisible (slider);
}

void LabelledSlider::setEvidence (bool sourced, const juce::String& why)
{
    // Green: the default comes from a published source; amber: it is a choice, still to be confirmed
    const auto colour = sourced ? juce::Colour (0xff4caf50) : juce::Colour (0xffffb347);
    evidence.setText (sourced ? tr ("sourced") : tr ("hypothesis"), juce::dontSendNotification);
    evidence.setFont (uiFont (10.5f, true));
    evidence.setJustificationType (juce::Justification::centred);
    evidence.setColour (juce::Label::textColourId, colour);
    evidence.setColour (juce::Label::outlineColourId, colour.withAlpha (0.6f));
    evidence.setTooltip (why);
    addAndMakeVisible (evidence);
    setTooltip (getTooltip().isEmpty() ? why : getTooltip() + "\n" + why);
    resized();
}

void LabelledSlider::refresh()
{
    valueLabel.setText (format ? format (slider.getValue()) : juce::String (slider.getValue()), juce::dontSendNotification);
}

void LabelledSlider::paint (juce::Graphics& g)
{
    if (highlightTo <= highlightFrom)
        return;

    // A lighter stretch behind the track
    const auto track = slider.getBounds().toFloat();
    const float x0 = track.getX() + (float) slider.getPositionOfValue (highlightFrom);
    const float x1 = track.getX() + (float) slider.getPositionOfValue (highlightTo);
    g.setColour (juce::Colours::white.withAlpha (0.16f));
    g.fillRoundedRectangle (x0, track.getCentreY() - 8.0f, x1 - x0, 16.0f, 4.0f);
}

void LabelledSlider::resized()
{
    auto area = getLocalBounds();
    auto top = area.removeFromTop (20);
    valueLabel.setBounds (top.removeFromRight (84));

    if (evidence.isVisible())
        evidence.setBounds (top.removeFromRight (72).reduced (2, 2));

    caption.setBounds (top);
    slider.setBounds (area);
}

//==============================================================================
MainComponent::MainComponent (const LaunchOptions& launchOptions)
    : options (launchOptions)
{
    juce::PropertiesFile::Options storage;
    storage.applicationName = "SubGuard";
    storage.filenameSuffix = ".settings";
    storage.osxLibrarySubFolder = "Application Support";
    properties.setStorageParameters (storage);

   #if SUBGUARD_HAS_LOGO
    header.setLogo (juce::ImageCache::getFromMemory (SubGuardAssets::logo_png, SubGuardAssets::logo_pngSize));
   #endif

    addAndMakeVisible (header);
    addAndMakeVisible (languageFlag);
    addAndMakeVisible (spectrum);
    addAndMakeVisible (transientStrip);
    addAndMakeVisible (correlation);
    addAndMakeVisible (history);
    roomViewport.setViewedComponent (&roomView, false);
    roomViewport.setScrollBarsShown (true, false);
    roomViewport.setScrollBarThickness (10);
    addChildComponent (roomViewport);

    roomButton.setClickingTogglesState (true);
    roomButton.setTooltip (tr ("Room Sim: the bass seat by seat in fifteen cinema rooms, from a live corridor room to a treated IMAX."));
    roomButton.onClick = [this] { showMode (roomButton.getToggleState() ? 1 : 0); };
    addAndMakeVisible (roomButton);

    // Test: the built-in test signals, played as an input
    addChildComponent (testView);
    testButton.setClickingTogglesState (true);
    testButton.setTooltip (tr ("The built-in test signals: choose \"SubGUARD test signals\" as the input device, then click a signal."));
    testButton.onClick = [this] { showMode (testButton.getToggleState() ? 3 : 0); };
    addAndMakeVisible (testButton);
    testView.onPlay = [this] (int index) { analysis.playTest (index); };
    testView.onUseTestSource = [this] { useTestSource (true); };

    // Stage: the room's subwoofer / screen alignment, with a microphone
    addChildComponent (stageView);
    stageButton.setClickingTogglesState (true);
    stageButton.setTooltip (tr ("Your stage: a sweep on a screen speaker and on the subwoofer, a microphone at the mixing seat; "
                                "how they add up around the crossover, and the delay and polarity that would make it right."));
    stageButton.onClick = [this] { showMode (stageButton.getToggleState() ? 5 : 0); };
    addAndMakeVisible (stageButton);

    analyseFilesButton.setTooltip (tr ("Analyse reels or mixes from files, faster than real time, in a window of their own; the report reads there."));
    analyseFilesButton.onClick = [this] { openReportWindow(); };
    addAndMakeVisible (analyseFilesButton);
    // A click on the spectrum freezes what is shown (curves, score, its reasons, the playback
    // systems); the analysis and the log go on. Another click resumes.
    spectrum.onClick = [this]
    {
        displayFrozen = ! displayFrozen;
        spectrum.setFrozen (displayFrozen);
        correlation.setFrozen (displayFrozen);
    };
    correlation.onClick = [this] { spectrum.onClick(); };

    stageView.onMeasure = [this] (const StageView::Choice& c) { startStageMeasurement (c); };
    stageView.onStop = [this] { endStageMeasurement (tr ("Stopped.")); };

    // Log: what was seen, stamped with the timeline's timecode
    addChildComponent (logView);
    logButton.setClickingTogglesState (true);
    logButton.setTooltip (tr ("The event log: every alert with its timecode (LTC read on an input, or a session clock), exported as CSV or markers."));
    logButton.onClick = [this] { showMode (logButton.getToggleState() ? 4 : 0); };
    addAndMakeVisible (logButton);
    logView.onTimecodeSource = [this] (int channel)
    {
        ltcChannel = channel;
        input.setLtcChannel (channel);
        saveState();
    };
    logView.onRate = [this] (int rate) { logRateChoice = rate; saveState(); };
    logView.onStart = [this] (double seconds) { sessionStart = seconds; sessionZero = streamSeconds; saveState(); };
    logView.onClear = [this] { eventLog.clear(); sessionZero = streamSeconds; };
    logView.onExportCsv = [this] { exportLog (false); };
    logView.onExportEdl = [this] { exportLog (true); };
    logView.onAnalyseFiles = [this] { analyseFiles(); };
    logView.onCancelAnalysis = [this] { if (offlineJob != nullptr) offlineJob->signalThreadShouldExit(); };

    languageFlag.setTooltip (currentLanguage() == Language::french ? tr ("Interface en français. Cliquer : English.")
                                                                   : tr ("Interface in English. Click: français."));
    languageFlag.onClick = [this] { if (onLanguageToggle) onLanguageToggle(); };
    setWantsKeyboardFocus (true);
    buildCards();

    for (int g = 0; g < HeaderBar::numGroups; ++g)
    {
        auto& speaker = header.group (g);
        speaker.onToggle = [this] { updateSpeakers(); };
        speaker.setTooltip (tr ("Click: solo. Option-click: mute."));
    }

    loadState();
    applyFormat();
    analysis.start (options.demoSignal, preferredSampleRate, windowSeconds());

    if (! options.demoSignal)
    {
        deviceManager.addChangeListener (this);
        deviceManager.addAudioCallback (&input);

        juce::RuntimePermissions::request (juce::RuntimePermissions::recordAudio,
                                           [safe = juce::Component::SafePointer<MainComponent> (this)] (bool granted)
                                           {
                                               if (safe == nullptr)
                                                   return;

                                               if (granted)
                                                   safe->openDevices();
                                               else
                                                   safe->updateStatus (tr ("Audio input permission denied"));
                                           });
    }
    else
    {
        statusLabel.setText (tr ("Demo signal (no audio device)"), juce::dontSendNotification);
    }

    setSize (1200, 1000);

    const juce::StringArray cardNames { "source", "spectrum", "alert", "transients", "chains", "dev" };
    showCard (cardNames.indexOf (options.openCard));

    if (options.openCard == "rooms")
        roomButton.setToggleState (true, juce::sendNotificationSync);

    lastTick = juce::Time::getMillisecondCounterHiRes() * 0.001;
    startTimerHz (fpsBox.getSelectedId());
}

MainComponent::~MainComponent()
{
    stopTimer();
    analysis.stop();
    saveState();
    deviceManager.removeAudioCallback (&input);
    deviceManager.removeChangeListener (this);
    deviceManager.closeAudioDevice();
}

const ChannelFormat& MainComponent::format() const
{
    const auto& formats = channelFormats();
    return formats[(size_t) juce::jlimit (0, (int) formats.size() - 1, formatBox.getSelectedId() - 1)];
}

//==============================================================================
void MainComponent::buildCards()
{
    for (auto* label : { &formatLabel, &deviceLabel, &fpsLabel, &windowLabel, &rangeLabel, &statusLabel })
        label->setFont (uiFont (13.0f));

    statusLabel.setMinimumHorizontalScale (0.7f);

    int id = 1;

    for (const auto& f : channelFormats())
        formatBox.addItem (f.name, id++);

    formatBox.setSelectedId (1, juce::dontSendNotification);
    formatBox.onChange = [this]
    {
        applyFormat();

        if (! restoring && ! options.demoSignal && ! analysis.isTestSource())
            selectDevice (deviceBox.getText());
    };

    deviceBox.setTextWhenNothingSelected (tr ("No input device"));
    deviceBox.onChange = [this]
    {
        if (restoring || deviceBox.getSelectedId() <= 0)
            return;

        if (deviceBox.getSelectedId() == testDeviceId)
        {
            useTestSource (true);
            return;
        }

        useTestSource (false);
        selectDevice (deviceBox.getText());
    };

    fpsBox.addItem (tr ("90 FPS"), 90);
    fpsBox.addItem (tr ("60 FPS"), 60);
    fpsBox.addItem (tr ("30 FPS"), 30);
    fpsBox.setSelectedId (60, juce::dontSendNotification);
    fpsBox.onChange = [this] { startTimerHz (fpsBox.getSelectedId()); };

    windowBox.addItem (tr (juce::String::fromUTF8 ("Fast (0.5 s \xc2\xb7 4 Hz)")), 1);
    windowBox.addItem (tr (juce::String::fromUTF8 ("Normal (1 s \xc2\xb7 2 Hz)")), 2);
    windowBox.addItem (tr (juce::String::fromUTF8 ("Ultra (2 s \xc2\xb7 1 Hz)")), 3);
    windowBox.setSelectedId (2, juce::dontSendNotification);
    windowBox.onChange = [this] { analysis.setWindow (windowSeconds()); };

    for (int db : { 72, 96, 120, 144 })
        rangeBox.addItem ("0 to -" + juce::String (db) + " dB", db);

    rangeBox.setSelectedId (96, juce::dontSendNotification);
    rangeBox.onChange = [this] { spectrum.setFloorDb (-(double) rangeBox.getSelectedId()); };

    alertModeBox.addItem (tr ("In phase and out of phase"), 1);
    alertModeBox.addItem (tr ("Out of phase only"), 2);
    alertModeBox.setSelectedId (1, juce::dontSendNotification);
    alertModeBox.setTooltip (tr ("Out of phase only: alert just where the LFE works against the screen channel."));


    peakHoldToggle.setToggleState (true, juce::dontSendNotification);
    peakHoldToggle.onClick = [this] { spectrum.setPeakHold (peakHoldToggle.getToggleState()); };
    tiltToggle.setTooltip (tr ("Display tilt of the first version: -12 dB at 20 Hz. Off: levels are true dBFS."));
    tiltToggle.onClick = [this] { spectrum.setTilt (tiltToggle.getToggleState()); };
    levelWeightToggle.setTooltip (tr ("Off: the alert follows the correlation alone, however quiet the LFE is.\n"
                                  "On: an LFE much quieter (or louder) than the screen channel counts less."));


    lfeGainToggle.setTooltip (tr ("On: the LFE counts 10 dB louder than a screen channel, as a cinema plays it. Off: as recorded.\n"
                              "It applies everywhere: spectrum, alerts, playback chains and score."));
    lfeGainToggle.setToggleState (true, juce::dontSendNotification);
    zwickerToggle.setTooltip (tr ("Off: each band rated by the dB that double its loudness (ISO 226:2023, ISO 532-1 sone / phon). "
                                  "On: the whole bass rated by its loudness in sone, Zwicker method of ISO 532-1 (diffuse field): "
                                  "one more loudness calculation per playback system and per Room Sim seat. The stereo downmix keeps the band rating."));
    zwickerToggle.onClick = [this] { applyDevSettings(); };
    header.setAnimationEnabled (false);       // a still picture: nothing moves in the corner of the eye

    inertia.format = [] (double v) { return juce::String ((int) v) + "%"; };
    integration.format = [] (double v) { return juce::String (v, 1) + " s"; };
    // Level selector, above the spectrum on the right: one choice sets both
    // the phase alert threshold and how strict the robustness score is.
    const juce::String levelNames[] = { tr ("Soft"), tr ("Medium"), tr ("Strong") };
    const juce::String levelTips[] = {
        tr ("Soft: phase alert from a correlation of 0.90; the score tolerates 3 dB of change before counting it (SMPTE ST 202, third octaves)."),
        tr ("Medium, the reference: phase alert from 0.75; the score tolerates 2 dB (SMPTE ST 202, octave bands). The verdict and the conformance vectors are given at this level."),
        tr ("Strong: phase alert from 0.50; the score counts changes from 1 dB (SMPTE ST 202, level match of the screen channels).")
    };

    for (int i = 0; i < 3; ++i)
    {
        auto& button = levelButtons[(size_t) i];
        button.setButtonText (levelNames[i]);
        button.setTooltip (levelTips[i]);
        button.setClickingTogglesState (true);
        button.setRadioGroupId (41);
        button.setConnectedEdges ((i > 0 ? juce::Button::ConnectedOnLeft : 0) | (i < 2 ? juce::Button::ConnectedOnRight : 0));
        button.setToggleState (i == 1, juce::dontSendNotification);
        addAndMakeVisible (button);
    }
    decay.format = [] (double v) { return juce::String (v, 2) + " s"; };

    scoreSpeed.format = [] (double v) { return v <= 0.0 ? juce::String (tr ("0 (fast)")) : juce::String (v, 2); };
    scoreSpeed.setTooltip (tr ("0: the score follows the mix as it does now. Towards 1: more and more inertia, up to about ten seconds."));

    for (auto* slider : { &inertia, &integration, &decay, &scoreSpeed })
        slider->refresh();

    const auto percentAnd = [] (double percent, double ms)
    {
        return juce::String ((int) percent) + " %  (" + (ms >= 1000.0 ? juce::String (ms / 1000.0, 1) + " s" : juce::String ((int) std::lround (ms)) + " ms") + ")";
    };

    tAttack.format = [percentAnd] (double v)        { return percentAnd (v, TransientSettings::attackMs (v)); };
    tHoldProfile.format = [percentAnd] (double v)   { return percentAnd (v, TransientSettings::holdMs (v)); };
    tRelease.format = [percentAnd] (double v)       { return percentAnd (v, TransientSettings::releaseMs (v)); };
    tSensitivity.format = [] (double v)             { return juce::String ((int) v) + " %  (" + juce::String (TransientSettings::riseDb (v), 1) + " dB)"; };
    tSearch.format = [] (double v)      { return juce::String::fromUTF8 ("\xc2\xb1") + juce::String ((int) v) + " ms"; };
    tMatch.format = [] (double v)       { return juce::String (v, 2); };
    tHold.format = [] (double v)        { return juce::String (v, 1) + " s"; };

    transientToggle.setTooltip (tr ("Off by default. Solo in your DAW what you want to check (a kick and its LFE send, for instance), then switch this on."));
    tAttack.setTooltip (tr ("How fast a rise must be to count as a transient: the time over which the peak is watched. "
                        "Low: only sharp hits. High: slower swells count too."));
    tHoldProfile.setTooltip (tr ("After a transient, no new one for this long: a kick, its click and its cymbal stay one hit."));
    tRelease.setTooltip (tr ("How long the tail of a hit hides what follows. Higher: a ringing tail is not taken for new transients. "
                         "Lower: quieter hits soon after a loud one are found."));
    tSensitivity.setTooltip (tr ("How small a rise counts as a transient. Higher: more transients found, and more false ones."));
    tSearch.setTooltip (tr ("The LFE is looked for this far before and after each attack of the mix. Wider finds a very late LFE; "
                        "narrower is more precise on dense music and on weak hits."));
    tMatch.setTooltip (tr ("Above this likeness between mix and LFE, the delay and polarity come from the correlation (precise). "
                       "Below, the two attacks are timed against each other (coarse, no phase)."));
    tHold.setTooltip (tr ("How long a verdict stays on screen."));

    for (auto* slider : { &tAttack, &tHoldProfile, &tRelease, &tSensitivity, &tSearch, &tMatch, &tHold })
    {
        slider->refresh();
        slider->onChange = [this] { applyTransientSettings(); };
    }

    transientToggle.onClick = [this] { applyTransientSettings(); };

    // The built-in demo has a late kick to show: start with the check on
    if (options.demoSignal)
        transientToggle.setToggleState (true, juce::dontSendNotification);

    applyTransientSettings();

    transientDefaultsButton.onClick = [this]
    {
        const TransientSettings d;
        tAttack.setValue (d.attack);
        tHoldProfile.setValue (d.hold);
        tRelease.setValue (d.release);
        tSensitivity.setValue (d.sensitivity);
        tSearch.setValue (d.searchMs);
        tMatch.setValue (d.minMatch);
        tHold.setValue (4.0);
    };



    // Reset: the history strip and the score start afresh
    resetButton.setTooltip (tr ("Clears the history strip and restarts the score."));
    resetButton.onClick = [this]
    {
        history.clear();
        waveClock = waveMin = waveMax = waveSumSquares = 0.0;
        waveCount = 0;
        historySample = {};
        historyClock = 0.0;

        for (auto& filter : readoutInertia)
            filter.reset();

        chainInertia.clear();
        slowScore = -1.0;
        displayedScore = -1;

        analysis.requestReset();
        shownFacade.clear();
        shownLfe.clear();
    };
    addAndMakeVisible (resetButton);

    listeningButton.setTooltip (tr ("Listening level: the sound pressure a screen channel gives with the calibration signal at -20 dBFS RMS "
                                "(85 dB(C) in a cinema). It sets what is audible and how loud the bass is heard, which the score follows."));
    listeningButton.onClick = [this] { showListeningMenu(); };
    setListeningLevel (listeningDbC);
    addAndMakeVisible (listeningButton);

    // What each card holds, its size and how it lays its content out
    const auto populate = [this] (int cardIndex, int width, int height, std::initializer_list<juce::Component*> children,
                                  std::function<void (juce::Rectangle<int>)> layout)
    {
        auto& card = cards[(size_t) cardIndex];

        for (auto* child : children)
            card.add (*child);

        card.onLayout = std::move (layout);
        card.setDesignSize (width, height);
        addChildComponent (card);
    };

    populate (sourceCard, 400, 284, { &formatLabel, &formatBox, &deviceLabel, &deviceBox, &statusLabel, &lfeGainToggle, &zwickerToggle },
              [this] (juce::Rectangle<int> r)
              {
                  formatLabel.setBounds (r.removeFromTop (20));
                  formatBox.setBounds (r.removeFromTop (26));
                  r.removeFromTop (6);
                  deviceLabel.setBounds (r.removeFromTop (20));
                  deviceBox.setBounds (r.removeFromTop (26));
                  r.removeFromTop (4);
                  statusLabel.setBounds (r.removeFromTop (36));
                  lfeGainToggle.setBounds (r.removeFromTop (34));
                  zwickerToggle.setBounds (r.removeFromTop (34));
              });

    populate (spectrumCard, 380, 380, { &rangeLabel, &rangeBox, &peakHoldToggle, &tiltToggle, &inertia, &integration,
                                        &fpsLabel, &fpsBox, &windowLabel, &windowBox },
              [this] (juce::Rectangle<int> r)
              {
                  rangeLabel.setBounds (r.removeFromTop (20));
                  rangeBox.setBounds (r.removeFromTop (26));
                  r.removeFromTop (6);
                  peakHoldToggle.setBounds (r.removeFromTop (32));
                  tiltToggle.setBounds (r.removeFromTop (32));
                  r.removeFromTop (6);
                  inertia.setBounds (r.removeFromTop (46));
                  r.removeFromTop (4);
                  integration.setBounds (r.removeFromTop (46));
                  r.removeFromTop (8);
                  auto combos = r.removeFromTop (46);
                  auto fps = combos.removeFromLeft (150);
                  fpsLabel.setBounds (fps.removeFromTop (20));
                  fpsBox.setBounds (fps.withTrimmedRight (6));
                  windowLabel.setBounds (combos.removeFromTop (20));
                  windowBox.setBounds (combos);
                  r.removeFromTop (8);
              });

    populate (alertCard, 380, 230, { &decay, &alertModeBox, &levelWeightToggle, &scoreSpeed },
              [this] (juce::Rectangle<int> r)
              {
                  decay.setBounds (r.removeFromTop (46));
                  r.removeFromTop (8);
                  alertModeBox.setBounds (r.removeFromTop (26));
                  r.removeFromTop (4);
                  levelWeightToggle.setBounds (r.removeFromTop (32));
                  r.removeFromTop (8);
                  scoreSpeed.setBounds (r.removeFromTop (46));
              });

    populate (transientsCard, 420, 470, { &transientToggle, &tAttack, &tHoldProfile, &tRelease, &tSensitivity, &tSearch, &tMatch, &tHold,
                                          &transientDefaultsButton },
              [this] (juce::Rectangle<int> r)
              {
                  transientToggle.setBounds (r.removeFromTop (32));
                  r.removeFromTop (6);

                  for (auto* slider : { &tAttack, &tHoldProfile, &tRelease, &tSensitivity, &tSearch, &tMatch, &tHold })
                  {
                      slider->setBounds (r.removeFromTop (46));
                      r.removeFromTop (4);
                  }

                  transientDefaultsButton.setBounds (r.removeFromTop (26).removeFromRight (juce::roundToInt (textWidth (uiFont (13.5f), transientDefaultsButton.getButtonText()) + 30.0f)));
              });

    populate (chainsCard, 820, 760, { &chainsView },
              [this] (juce::Rectangle<int> r) { chainsView.setBounds (r.removeFromTop (chainsView.preferredHeight (r.getWidth()))); });

    // The card is as tall as the table (its text wraps)
    cards[(size_t) chainsCard].contentHeightFor = [this] (int width) { return chainsView.preferredHeight (width) + 4; };
    chainsView.onHeightChanged = [this]
    {
        positionCards();
        cards[(size_t) chainsCard].resized();
    };

    // Dev panel
    {
        const auto db = [] (double v) { return juce::String (v, 1) + " dB"; };
        const auto plain = [] (double v) { return juce::String (v, 2); };
        dTolSoft.format = dTolMedium.format = dTolStrong.format = db;
        dLate.format = dEarly.format = dCeiling.format = dLevelWeight.format = dWorstWeight.format = dDips.format = plain;
        dWorstShare.format = [] (double v) { return juce::String (juce::roundToInt (100.0 * v)) + " %"; };
        const juce::String sectionTitles[] = { tr ("Tolerances (Soft, Medium, Strong)"), tr ("Cinema subwoofer off its place"), tr ("LFE dependence"),
                                               juce::String(),      // no longer used (the infra-bass is judged by its audibility)
                                               tr ("Rooms (Room Sim)") };

        for (size_t i = 0; i < devSections.size(); ++i)
        {
            devSections[i].setText (sectionTitles[i], juce::dontSendNotification);
            devSections[i].setFont (uiFont (12.5f, true));
            devSections[i].setColour (juce::Label::textColourId, juce::Colour (0xff7fb8ea));
        }

        dTolSoft.setTooltip (tr ("How many dB a band may change on a playback system before it starts to count, at each level."));
        dCeiling.setTooltip (tr ("How much of the score a bass entirely in the LFE can take away. At 1.00 'LFE alone' scores near 2; about 0.80 puts it near 20."));
        dLevelWeight.setTooltip (tr ("How much the LFE level dependence counts in the score (1: as any playback system)."));
        dWorstWeight.setTooltip (tr ("Room Sim: room score = (1 - weight) x mean seat score + weight x score of the worst seats. "
                                 "0 is the plain mean."));
        dWorstShare.setTooltip (tr ("Which seats count as the worst ones: this share of the seats, at least one."));
        dDips.setTooltip (tr ("Room Sim: a dip is heard less than a peak of the same size. 1: dips get the published "
                              "difference (Bharitkar, Robinson & Poulain 2016; Toole & Olive), about 2.6 dB more below 63 Hz, "
                              "2.2 dB at 125 Hz; 0: dips count as peaks."));

        // Where each default comes from: sourced only when the value itself is published
        {
            dTolSoft.setEvidence (true, tr ("Sourced: 3 dB is the tolerance of a calibrated cinema in third octaves around 25-120 Hz (SMPTE ST 202 6.3, "
                                            "RP 2096-1 8.6): a change within it is one a conforming room may already make."));
            dTolMedium.setEvidence (true, tr ("Sourced: 2 dB, the ST 202 tolerance for octave bands (the third-octave one less 1 dB, SMPTE ST 202 note to 6.3)."));
            dTolStrong.setEvidence (true, tr ("Sourced: 1 dB, the level match of the screen channels between themselves (SMPTE ST 202 A.8)."));
            const auto place = tr ("Sourced: every placement a conforming cinema allows counts fully, the score keeps the worst. Offsets of T/4 and T/2 at "
                                   "100 Hz (Mouterde et al., AES 2024: T/2 rated worst); calibration aligns the LFE with the centre (SMPTE RP 200 A.4, "
                                   "RP 2096-1 7.11), without saying how often rooms miss it, so no system is weighted down.");
            dLate.setEvidence (true, place);
            dEarly.setEvidence (true, place);
            dCeiling.setEvidence (true, tr ("Sourced: the dependence is what the downmix without LFE loses, with no factor added (1). The LFE is optional "
                                            "at reception and must not carry the programme's bass (ITU-R BS.775, Dolby)."));
            dLevelWeight.setEvidence (true, tr ("Sourced: a subwoofer 1 to 3 dB off its level is within the 3 dB a calibrated cinema allows (SMPTE ST 202 6.3, "
                                                "RP 2096-1 8.6); each case is rated as a playback system, weight 1."));
            const auto worst = tr ("Sourced: a room is judged on the spatial average of its listening area (SMPTE ST 202 A.3.5): weight 0. Room Sim is not in the score.");
            dWorstWeight.setEvidence (true, worst);
            dWorstShare.setEvidence (true, worst);
            dDips.setEvidence (true, tr ("Sourced: 0, dips count as peaks, as the ST 202 tolerance is symmetric (+/- 3 dB). A dip is detected at a larger size "
                                         "than a peak (Bharitkar, Robinson & Poulain 2016), measured above 63 Hz only."));
        }

        for (auto* slider : devSliders())
        {
            slider->refresh();
            slider->onChange = [this] { applyDevSettings(); };
        }

        devDefaultsButton.onClick = [this]
        {
            const PlaybackSimulator::Tuning d;
            dTolSoft.setValue (d.toleranceDb[0]);
            dTolMedium.setValue (d.toleranceDb[1]);
            dTolStrong.setValue (d.toleranceDb[2]);
            dLate.setValue (d.lateRelevance);
            dEarly.setValue (d.earlyRelevance);
            dCeiling.setValue (d.dependenceCeiling);
            dLevelWeight.setValue (d.levelDependenceWeight);
            dWorstWeight.setValue (d.roomWorstWeight);
            dWorstShare.setValue (d.roomWorstShare);
            dDips.setValue (d.dipAllowance);
        };

        auto& card = cards[(size_t) devCard];

        for (auto* slider : devSliders())
            card.add (*slider);

        card.add (devDefaultsButton);
        card.add (devLoudness);

        for (auto& section : devSections)
            card.add (section);

        card.onLayout = [this] (juce::Rectangle<int> r)
        {
            // Two columns of titled groups, then the table of the bass playing now
            auto bottom = r.removeFromBottom (100);
            devDefaultsButton.setBounds (bottom.removeFromRight (juce::roundToInt (textWidth (uiFont (13.5f), devDefaultsButton.getButtonText()) + 40.0f))
                                             .removeFromBottom (26).withTrimmedLeft (10));
            devLoudness.setBounds (bottom.withTrimmedRight (12));
            r.removeFromBottom (8);
            auto left = r.removeFromLeft (r.getWidth() / 2).withTrimmedRight (14);
            auto right = r.withTrimmedLeft (14);

            const auto group = [this] (juce::Rectangle<int>& column, size_t title, std::initializer_list<LabelledSlider*> sliders)
            {
                devSections[title].setBounds (column.removeFromTop (22));

                for (auto* slider : sliders)
                {
                    slider->setBounds (column.removeFromTop (40));
                    column.removeFromTop (2);
                }

                column.removeFromTop (8);
            };

            group (left, 0, { &dTolSoft, &dTolMedium, &dTolStrong });
            group (left, 1, { &dLate, &dEarly });
            group (left, 2, { &dCeiling, &dLevelWeight });
            group (right, 4, { &dWorstWeight, &dWorstShare, &dDips });
        };
        card.setDesignSize (780, 610);
        addChildComponent (card);
    }

    const juce::String names[] = { tr ("Source"), tr ("Spectrum"), tr ("Phase Alert"), tr ("Transients"), tr ("Playback chains"), tr ("Dev") };

    for (int i = 0; i < numCards; ++i)
    {
        auto& button = cardButtons[(size_t) i];
        button.setButtonText (names[i]);
        button.setClickingTogglesState (false);
        button.onClick = [this, i] { showCard (openCard == i ? -1 : i); };
        addAndMakeVisible (button);
    }
}

void MainComponent::showCard (int index)
{
    openCard = index >= 0 && index < numCards ? index : -1;

    for (int i = 0; i < numCards; ++i)
    {
        cards[(size_t) i].setVisible (i == openCard);
        cardButtons[(size_t) i].setToggleState (i == openCard, juce::dontSendNotification);
    }

    positionCards();
}

void MainComponent::positionCards()
{
    // Each card hangs under its button, kept inside the window; too tall for it, it scrolls
    for (int i = 0; i < numCards; ++i)
    {
        auto& card = cards[(size_t) i];
        const auto button = cardButtons[(size_t) i].getBounds();
        const int top = button.getBottom() + 6;
        const int width = juce::jmin (card.getDesignWidth(), getWidth() - 16);
        const int height = juce::jmax (120, juce::jmin (card.getDesignHeight(), getHeight() - top - 8));
        const int x = juce::jlimit (8, juce::jmax (8, getWidth() - width - 8), button.getX());
        card.setBounds (x, top, width, height);
        card.toFront (false);
    }
}

void LoudnessTable::set (const Translation& t)
{
    hasBass = t.hasBass;

    for (size_t b = 0; b < 4; ++b)
    {
        spl[b] = t.bandSplDb[b];
        phon[b] = t.bandPhon[b];
        doubling[b] = t.bandDoublingDb[b];
    }

    repaint();
}

void LoudnessTable::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().toFloat();
    g.setColour (juce::Colour (0xff222428));
    g.fillRoundedRectangle (area, 5.0f);
    area = area.reduced (10.0f, 6.0f);

    g.setColour (juce::Colour (0xff7fb8ea));
    g.setFont (uiFont (12.5f, true));
    g.drawText (tr ("Bass playing now, at the listening level"), area.removeFromTop (18.0f), juce::Justification::centredLeft);

    // A header row, then one row per band
    const juce::String headers[] = { tr ("Band"), tr ("Level"), tr ("Loudness"), tr ("dB to double it") };
    const char* bands[] = { "20-30 Hz", "30-60 Hz", "60-90 Hz", "90-120 Hz" };
    // The first column a little wider (its names are longer); text wraps on two lines rather than being cut
    const float firstWidth = area.getWidth() * 0.24f, columnWidth = (area.getWidth() - firstWidth) / 4.0f, rowHeight = (area.getHeight() - 2.0f) / 3.0f;

    const auto cell = [&] (int row, int column, const juce::String& text, bool header)
    {
        g.setColour (header ? theme::dimText : theme::text);
        g.setFont (uiFont (header ? 11.5f : 12.0f, ! header));
        const float x = column == 0 ? area.getX() : area.getX() + firstWidth + columnWidth * (float) (column - 1);
        const auto r = juce::Rectangle<float> (x, area.getY() + rowHeight * (float) row, column == 0 ? firstWidth : columnWidth, rowHeight).reduced (2.0f, 0.0f);
        g.drawFittedText (text, r.toNearestInt(), column == 0 ? juce::Justification::centredLeft : juce::Justification::centred, 2, 0.75f);
    };

    // Transposed: bands across, quantities down, so that four bands fit on one line
    cell (0, 0, headers[0], true);

    for (int b = 0; b < 4; ++b)
        cell (0, b + 1, bands[b], true);

    const juce::String rowNames[] = { headers[1], headers[2] + " / " + headers[3] };

    for (int row = 0; row < 2; ++row)
    {
        cell (row + 1, 0, rowNames[row], true);

        for (int b = 0; b < 4; ++b)
        {
            juce::String text = "--";

            if (hasBass)
                text = row == 0 ? juce::String (juce::roundToInt (spl[(size_t) b])) + " dB SPL"
                                : (phon[(size_t) b] < 20.0 ? tr ("under 20 phon") : juce::String (juce::roundToInt (phon[(size_t) b])) + tr (" phon"))
                                    + " / " + juce::String (doubling[(size_t) b], 1) + " dB";

            cell (row + 1, b + 1, text, false);
        }
    }
}

void LanguageFlag::paint (juce::Graphics& g)
{
    // The flag of the language shown: France, or the United Kingdom for English
    auto r = getLocalBounds().toFloat().reduced (1.0f);
    juce::Path clip;
    clip.addRoundedRectangle (r, 2.5f);
    g.saveState();
    g.reduceClipRegion (clip);

    if (currentLanguage() == Language::french)
    {
        const float w = r.getWidth() / 3.0f;
        g.setColour (juce::Colour (0xff0055a4));
        g.fillRect (r.withWidth (w));
        g.setColour (juce::Colours::white);
        g.fillRect (r.withX (r.getX() + w).withWidth (w));
        g.setColour (juce::Colour (0xffef4135));
        g.fillRect (r.withX (r.getX() + 2.0f * w).withWidth (w));
    }
    else
    {
        g.setColour (juce::Colour (0xff012169));
        g.fillRect (r);
        const auto diagonal = [&] (float thickness, juce::Colour colour)
        {
            g.setColour (colour);
            g.drawLine (r.getX(), r.getY(), r.getRight(), r.getBottom(), thickness);
            g.drawLine (r.getX(), r.getBottom(), r.getRight(), r.getY(), thickness);
        };
        diagonal (4.0f, juce::Colours::white);
        diagonal (1.5f, juce::Colour (0xffc8102e));
        g.setColour (juce::Colours::white);
        g.fillRect (r.withSizeKeepingCentre (r.getWidth(), 6.0f));
        g.fillRect (r.withSizeKeepingCentre (6.0f, r.getHeight()));
        g.setColour (juce::Colour (0xffc8102e));
        g.fillRect (r.withSizeKeepingCentre (r.getWidth(), 3.0f));
        g.fillRect (r.withSizeKeepingCentre (3.0f, r.getHeight()));
    }

    g.restoreState();
    g.setColour (juce::Colours::black.withAlpha (isMouseOver() ? 0.2f : 0.6f));
    g.drawRoundedRectangle (r, 2.5f, 1.0f);
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (theme::window);
}

void MainComponent::resized()
{
    auto area = getLocalBounds();
    header.setBounds (area.removeFromTop (juce::jmax (110, juce::jmin (headerHeight, getHeight() / 6))));
    languageFlag.setBounds (header.getX() + 10, header.getY() + 8, 30, 20);
    languageFlag.toFront (false);

    auto bar = area.removeFromTop (barHeight).reduced (10, 6);

    // The bar: each button as wide as its text, the whole squeezed (text shrinking) when the window is narrow
    {
        struct Item { juce::Component* button; juce::String text; float gapBefore; };
        std::vector<Item> left, right;

        for (int i = 0; i < numCards; ++i)
            left.push_back ({ &cardButtons[(size_t) i], cardButtons[(size_t) i].getButtonText(), i == 0 ? 0.0f : (i == chainsCard ? 14.0f : 6.0f) });

        left.push_back ({ &roomButton, roomButton.getButtonText(), 14.0f });

        for (juce::TextButton* b : { &testButton, &logButton, &stageButton, &analyseFilesButton })
            left.push_back ({ b, b->getButtonText(), 6.0f });

        right.push_back ({ &listeningButton, listeningButton.getButtonText(), 0.0f });
        right.push_back ({ &resetButton, resetButton.getButtonText(), 6.0f });

        const auto font = uiFont (13.5f);
        float wanted = 14.0f;       // between the two groups

        for (auto* group : { &left, &right })
            for (const auto& item : *group)
                wanted += item.gapBefore + textWidth (font, item.text) + 22.0f;

        const float scale = juce::jlimit (0.55f, 1.0f, (float) bar.getWidth() / wanted);
        float x = (float) bar.getX();

        for (const auto& item : left)
        {
            x += item.gapBefore * scale;
            const float w = (textWidth (font, item.text) + 22.0f) * scale;
            item.button->setBounds (juce::roundToInt (x), bar.getY(), juce::roundToInt (w), bar.getHeight());
            x += w;
        }

        float xr = (float) bar.getRight();

        for (auto it = right.rbegin(); it != right.rend(); ++it)
        {
            const float w = (textWidth (font, it->text) + 22.0f) * scale;
            xr -= w;
            it->button->setBounds (juce::roundToInt (xr), bar.getY(), juce::roundToInt (w), bar.getHeight());
            xr -= it->gapBefore * scale;
        }
    }

    history.setBounds (area.removeFromBottom (48));
    roomViewport.setBounds (area);
    roomViewport.setVisible (roomMode);
    layoutRoomView();
    testView.setBounds (area);
    testView.setVisible (testMode);
    logView.setBounds (area);
    logView.setVisible (logMode);
    stageView.setBounds (area);
    stageView.setVisible (stageMode);
    const bool analyzer = ! roomMode && ! testMode && ! logMode && ! stageMode;
    spectrum.setVisible (analyzer);
    transientStrip.setVisible (analyzer);
    correlation.setVisible (analyzer);
    correlation.setBounds (area.removeFromBottom (juce::jmax (150, area.getHeight() * 2 / 7)));
    transientStrip.setBounds (area.removeFromBottom (68));
    spectrum.setBounds (area);

    // Level selector over the title row of the spectrum, on the right
    auto levels = juce::Rectangle<int> (area.getRight() - 22 - 3 * 66, area.getY() + 4, 3 * 66, 22);

    for (auto& button : levelButtons)
        button.setBounds (levels.removeFromLeft (66));

    positionCards();
}

//==============================================================================
void MainComponent::applyFormat()
{
    input.setChannelIndices (format().analysisIndices());
    updateSpeakers();
}

void MainComponent::openDevices()
{
    std::unique_ptr<juce::XmlElement> saved;

    if (auto* settings = properties.getUserSettings())
        saved = settings->getXmlValue ("audioDevice");

    deviceManager.initialise (16, 0, saved.get(), true);
    refreshDeviceList();

    // The test signals were the input last time: again
    if (auto* settings = properties.getUserSettings(); settings != nullptr && settings->getBoolValue ("testSource", false))
    {
        useTestSource (true);
        return;
    }

    if (auto* device = deviceManager.getCurrentAudioDevice())
        selectDevice (device->getName());       // enables exactly the channels the format needs
    else
        updateStatus();
}

void MainComponent::refreshDeviceList()
{
    juce::StringArray names;

    if (auto* type = deviceManager.getCurrentDeviceTypeObject())
    {
        type->scanForDevices();
        names = type->getDeviceNames (true);
    }

    const auto current = deviceManager.getAudioDeviceSetup().inputDeviceName;
    deviceBox.clear (juce::dontSendNotification);
    deviceBox.addItemList (names, 1);
    deviceBox.addSeparator();
    deviceBox.addItem (tr ("SubGUARD test signals"), testDeviceId);      // built in: see the Test tab
    deviceBox.setSelectedId (analysis.isTestSource() ? testDeviceId : names.indexOf (current) + 1, juce::dontSendNotification);
}

void MainComponent::selectDevice (const juce::String& name)
{
    if (name.isEmpty())
        return;

    auto setup = deviceManager.getAudioDeviceSetup();
    setup.inputDeviceName = name;
    setup.outputDeviceName = {};
    setup.useDefaultInputChannels = false;
    setup.useDefaultOutputChannels = false;
    setup.inputChannels.clear();
    setup.inputChannels.setRange (0, channelsNeeded(), true);
    setup.outputChannels.clear();
    setup.sampleRate = preferredSampleRate;     // JUCE picks the closest rate the device offers
    setup.bufferSize = 512;

    updateStatus (deviceManager.setAudioDeviceSetup (setup, true));
}

void MainComponent::useTestSource (bool on)
{
    if (on == analysis.isTestSource())
        return;

    analysis.setTestSource (on);

    if (on)
        deviceManager.closeAudioDevice();       // the signals are made inside the app

    if (auto* settings = properties.getUserSettings())
        settings->setValue ("testSource", on);

    refreshDeviceList();
    updateStatus();
}

void MainComponent::showMode (int mode)
{
    roomMode = mode == 1;
    testMode = mode == 3;
    logMode = mode == 4;
    stageMode = mode == 5;
    logButton.setToggleState (logMode, juce::dontSendNotification);
    stageButton.setToggleState (stageMode, juce::dontSendNotification);

    if (stageMode)
        refreshStageDevices();
    roomButton.setToggleState (roomMode, juce::dontSendNotification);
    testButton.setToggleState (testMode, juce::dontSendNotification);

    resized();
}

void MainComponent::layoutRoomView()
{
    const int width = roomViewport.getWidth();
    int height = roomView.preferredHeight (width);
    const bool scrolls = height > roomViewport.getHeight();

    if (scrolls)
        height = roomView.preferredHeight (width - roomViewport.getScrollBarThickness());

    const int w = width - (scrolls ? roomViewport.getScrollBarThickness() : 0), h = juce::jmax (height, roomViewport.getHeight());

    if (roomView.getWidth() != w || roomView.getHeight() != h)
        roomView.setSize (w, h);
}

void MainComponent::refreshStageDevices()
{
    juce::StringArray outputs;

    if (auto* type = deviceManager.getCurrentDeviceTypeObject())
        outputs = type->getDeviceNames (false);

    auto* device = deviceManager.getCurrentAudioDevice();
    const auto setup = deviceManager.getAudioDeviceSetup();
    stageView.setDevices (outputs, setup.outputDeviceName.isNotEmpty() ? setup.outputDeviceName : setup.inputDeviceName,
                          device != nullptr ? device->getOutputChannelNames().size() : 0,
                          device != nullptr ? device->getInputChannelNames().size() : 0);
}

void MainComponent::startStageMeasurement (const StageView::Choice& c)
{
    if (stageRun != nullptr)
        return;

    if (analysis.isTestSource() || deviceManager.getCurrentAudioDevice() == nullptr)
    {
        stageView.setStatus (tr ("Choose your audio interface as the input device (Source) first."), false);
        return;
    }

    if (c.screenOutput < 0 || c.subOutput < 0 || c.micInput < 0 || c.screenOutput == c.subOutput)
    {
        stageView.setStatus (tr ("Choose two different outputs and the microphone's input."), false);
        return;
    }

    // The device opened with its outputs as well, for the time of the measurement
    auto run = std::make_unique<StageRun>();
    run->choice = c;
    auto setup = deviceManager.getAudioDeviceSetup();
    run->inputDevice = setup.inputDeviceName;
    setup.outputDeviceName = c.outputDevice.isNotEmpty() ? c.outputDevice : setup.inputDeviceName;
    setup.useDefaultOutputChannels = false;
    setup.outputChannels.clear();
    setup.outputChannels.setRange (0, juce::jmax (c.screenOutput, c.subOutput) + 1, true);
    setup.useDefaultInputChannels = false;
    setup.inputChannels.clear();
    setup.inputChannels.setRange (0, juce::jmax (channelsNeeded(), c.micInput + 1), true);
    const auto error = deviceManager.setAudioDeviceSetup (setup, true);

    if (error.isNotEmpty())
    {
        stageView.setStatus (tr ("Could not open the outputs: ") + error, false);
        selectDevice (run->inputDevice);
        return;
    }

    run->sweep.sampleRate = input.sampleRate();
    run->sweep.levelDbfs = c.levelDbfs;
    run->signal = StageAlignment::makeSweep (run->sweep);
    run->step = 1;
    run->wait = 0.7;
    stageRun = std::move (run);
    stageView.setResult ({});
    stageView.setStatus (tr ("Getting ready..."), true);
}

void MainComponent::stageTick (double dt)
{
    if (stageRun == nullptr)
        return;

    auto& r = *stageRun;
    r.wait -= dt;
    const auto recordFrames = (int) r.signal.size() + (int) (r.sweep.tailSeconds * r.sweep.sampleRate);

    if (r.wait > 0.0)
        return;

    switch (r.step)
    {
        case 1:
        case 3:
            if (input.startMeasurement (r.signal, recordFrames, r.step == 1 ? r.choice.screenOutput : r.choice.subOutput, r.choice.micInput))
                ++r.step;
            break;

        case 2:
        case 4:
        {
            const bool screen = r.step == 2;
            stageView.setStatus ((screen ? tr ("Sweep on the screen speaker: ") : tr ("Sweep on the subwoofer: "))
                                     + juce::String (juce::roundToInt (100.0 * input.measurementProgress())) + " %", true);

            if (! input.measurementDone())
                break;

            (screen ? r.screen : r.sub) = input.takeRecording();
            r.wait = 0.7;
            ++r.step;

            if (! screen)
            {
                // Both recorded: back to listening, then the analysis on its own thread
                const auto signal = r.signal;
                const auto screenRec = r.screen, subRec = r.sub;
                const double rate = r.sweep.sampleRate;
                juce::Component::SafePointer<MainComponent> safe (this);
                stageView.setStatus (tr ("Working it out..."), true);
                selectDevice (r.inputDevice);

                juce::Thread::launch ([safe, signal, screenRec, subRec, rate]
                {
                    const auto result = StageAlignment::analyse (StageAlignment::impulseResponse (signal, screenRec),
                                                                 StageAlignment::impulseResponse (signal, subRec), rate);

                    juce::MessageManager::callAsync ([safe, result]
                    {
                        if (safe == nullptr)
                            return;

                        safe->stageView.setResult (result);
                        safe->stageRun.reset();
                        safe->stageView.setStatus (result.valid ? tr ("Measured.") : tr ("Nothing usable was recorded: check the microphone input and the level."), false);
                    });
                });
            }
            break;
        }

        default:
            break;
    }
}

void MainComponent::endStageMeasurement (const juce::String& text)
{
    if (stageRun == nullptr)
        return;

    input.cancelMeasurement();

    if (stageRun->step < 5)
        selectDevice (stageRun->inputDevice);

    stageRun.reset();
    stageView.setStatus (text, false);
}

FrameRate MainComponent::logRate() const
{
    if (logRateChoice >= 0 && logRateChoice < (int) FrameRate::numRates)
        return (FrameRate) logRateChoice;

    const auto a = input.ltc();
    return ltcChannel >= 0 && a.valid ? a.rate : FrameRate::fps25;
}

bool MainComponent::logClock (double& seconds, juce::String& source) const
{
    if (ltcChannel < 0)
    {
        seconds = sessionStart + (streamSeconds - sessionZero);
        source = tr ("session clock, from the start time below");
        return true;
    }

    // LTC: the last frame read, moved on by the audio analysed since it ended
    const auto a = input.ltc();

    if (! input.isRunning() || ! a.valid)
    {
        source = tr ("waiting for LTC on input ") + juce::String (ltcChannel + 1);
        return false;
    }

    const double since = (double) (input.framesRead() - a.startSample) / juce::jmax (1.0, input.sampleRate());

    if (since > 1.0 || since < -1.0)
    {
        source = tr ("LTC stopped on input ") + juce::String (ltcChannel + 1) + tr (": nothing is logged until it runs again");
        return false;
    }

    seconds = (double) a.labelFrames / Timecode::real (a.rate) + (a.reverse ? -since : since);
    source = tr ("LTC on input ") + juce::String (ltcChannel + 1) + ", " + Timecode::name (a.rate) + (a.reverse ? tr (", reverse") : "");
    return true;
}

void MainComponent::analyseFiles()
{
    if (offlineJob != nullptr)
        return;

    auto chooser = std::make_shared<juce::FileChooser> (tr ("Files to analyse (reels, mixes)"),
                                                        juce::File::getSpecialLocation (juce::File::userDocumentsDirectory), "*.wav;*.bwf;*.aif;*.aiff");
    juce::Component::SafePointer<MainComponent> safe (this);

    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems,
                          [safe, chooser] (const juce::FileChooser& fc)
                          {
                              if (safe == nullptr || fc.getResults().isEmpty())
                                  return;

                              auto& self = *safe;
                              const auto& formats = channelFormats();
                              const auto& format = formats[(size_t) juce::jlimit (0, (int) formats.size() - 1, self.formatBox.getSelectedId() - 1)];
                              auto reels = ReelSource::fromFiles (fc.getResults(), format);

                              if (reels.empty())
                              {
                                  juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, tr ("Analyse files"),
                                                                          tr ("None of these files could be read as audio."));
                                  return;
                              }

                              // A file whose layout says nothing and does not match the chosen format: ask which channels are
                              // L, C, R and the LFE rather than guess (a wrong guess makes the whole analysis wrong)
                              self.assignChannels (std::make_shared<std::vector<ReelSource>> (std::move (reels)), 0);
                          });
}

void MainComponent::assignChannels (std::shared_ptr<std::vector<ReelSource>> reels, size_t next)
{
    while (next < reels->size() && ! (*reels)[next].assumed)
        ++next;

    if (next >= reels->size())
    {
        startOfflineAnalysis (std::move (*reels));
        return;
    }

    auto& reel = (*reels)[next];
    const int n = reel.numChannels;
    auto window = std::make_shared<juce::AlertWindow> (tr ("Which channels are the screen and the LFE?"),
                                                       reel.name + "\n" + juce::String (n) + tr (" channels. ") + reel.why + "\n" + tr ("Choose L, C, R and LFE."),
                                                       juce::MessageBoxIconType::QuestionIcon);
    const char* names[] = { "L", "C", "R", "LFE" };
    juce::StringArray choices;

    for (int ch = 0; ch < n; ++ch)
        choices.add (tr ("Channel ") + juce::String (ch + 1));

    for (int c = 0; c < 4; ++c)
    {
        window->addComboBox (names[c], choices, names[c]);
        window->getComboBoxComponent (names[c])->setSelectedItemIndex (juce::jlimit (0, n - 1, reel.channel[(size_t) c]), juce::dontSendNotification);
    }

    window->addButton (tr ("Analyse"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton (tr ("Cancel"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<MainComponent> safe (this);

    window->enterModalState (true, juce::ModalCallbackFunction::create ([safe, window, reels, next, names] (int result)
    {
        if (safe == nullptr || result == 0)
            return;

        auto& r = (*reels)[next];

        // The chosen channels, and their names for the deliverable checks (the others keep a number)
        if (! r.labels.empty())
            for (int ch = 0; ch < r.numChannels && ch < (int) r.labels.front().size(); ++ch)
                r.labels.front()[(size_t) ch] = "ch " + std::to_string (ch + 1);

        for (int c = 0; c < 4; ++c)
        {
            r.file[(size_t) c] = 0;
            r.channel[(size_t) c] = window->getComboBoxComponent (names[c])->getSelectedItemIndex();

            if (! r.labels.empty() && r.channel[(size_t) c] < (int) r.labels.front().size())
                r.labels.front()[(size_t) r.channel[(size_t) c]] = names[c];
        }

        r.assumed = false;
        safe->assignChannels (reels, next + 1);
    }), false);
}

void MainComponent::startOfflineAnalysis (std::vector<ReelSource> reels)
{
    if (offlineJob != nullptr || reels.empty())
        return;

    // The same settings as the live analysis
    ReelSettings rs;
    rs.engine = engineSettings;
    rs.engine.mute = { { false, false, false } };      // the monitoring mutes are for listening, never for the file's analysis
    rs.engine.tauCorrelation = integration.value();
    rs.transients = currentTransientSettings();
    rs.alert = alertOptions();
    rs.tuning = simulator.tuning;
    rs.level = currentLevel();
    rs.lfeGainDb = lfeGainToggle.getToggleState() ? lfeInBandGainDb : 0.0;

    // The analysis window's own settings, when it is open
    if (reportWindow != nullptr)
    {
        rs.level = (PlaybackSimulator::Level) juce::jlimit (0, 2, reportWindow->view.levelChoice());
        rs.lfeGainDb = reportWindow->view.lfeGainChoice() ? lfeInBandGainDb : 0.0;
        rs.tuning.listeningLevelDbC = reportWindow->view.listeningChoice();
    }
    rs.windowSeconds = windowSeconds();
    rs.rules = eventLog.rules;
    rs.rules.minMatch = tMatch.value();
    rs.rules.french = currentLanguage() == Language::french;

    offlineJob = std::make_unique<OfflineJob> (std::move (reels), rs);
    offlineJob->startThread();
    openReportWindow();
    reportWindow->view.showProgress (tr ("Starting..."), 0.0);
}

void MainComponent::openReportWindow()
{
    if (reportWindow == nullptr)
    {
        reportWindow = std::make_unique<ReportWindow>();
        reportWindow->view.onAnalyse = [this] { analyseFiles(); };
        reportWindow->view.onSave = [this] { saveReport(); };
        reportWindow->view.onCancel = [this] { if (offlineJob != nullptr) offlineJob->signalThreadShouldExit(); };
        reportWindow->view.setChoices ((int) currentLevel(), lfeGainToggle.getToggleState(), simulator.tuning.listeningLevelDbC);
    }

    reportWindow->setVisible (true);
    reportWindow->toFront (true);
}

void MainComponent::finishOfflineAnalysis()
{
    auto job = std::move (offlineJob);
    job->stopThread (2000);
    auto reports = job->reports;
    logView.setProgress (false, {}, 0.0);
    openReportWindow();

    if (reports.empty())
    {
        reportWindow->view.stopped (tr ("Stopped: nothing analysed."));
        return;
    }

    const bool french = currentLanguage() == Language::french;
    const auto stamp = juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M");
    const auto title = (french ? "SubGUARD - rapport par bobine, " : "SubGUARD - report per reel, ") + stamp;
    lastReportHtml = OfflineAnalyzer::htmlReport (reports, logRate(), title.toStdString(), french);
    lastReports = reports;

    // Shown at once in the window, from a temporary file; saved where the user wants with Save
    const auto shown = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("SubGUARD report " + stamp + ".html");
    shown.replaceWithText (juce::String::fromUTF8 (lastReportHtml.c_str()));
    reportWindow->view.showReport (shown, title);
}

void MainComponent::saveReport()
{
    if (lastReportHtml.empty())
        return;

    // What to export: the report, and next to it each reel's events as CSV and as EDL markers
    auto window = std::make_shared<juce::AlertWindow> (tr ("Save the report"), tr ("What to export:"), juce::MessageBoxIconType::NoIcon);
    auto htmlBox = std::make_shared<juce::ToggleButton> (tr ("Report (HTML, opens in any browser)"));
    auto csvBox = std::make_shared<juce::ToggleButton> (tr ("Events of each reel (CSV)"));
    auto edlBox = std::make_shared<juce::ToggleButton> (tr ("Markers of each reel (EDL, for the timeline)"));

    for (auto& box : { htmlBox, csvBox, edlBox })
    {
        box->setToggleState (true, juce::dontSendNotification);
        box->setSize (360, 26);
        window->addCustomComponent (box.get());
    }

    window->addButton (tr ("Save..."), 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton (tr ("Cancel"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<MainComponent> safe (this);

    window->enterModalState (true, juce::ModalCallbackFunction::create ([safe, window, htmlBox, csvBox, edlBox] (int result)
    {
        if (safe == nullptr || result == 0)
            return;

        safe->saveReportFiles (htmlBox->getToggleState(), csvBox->getToggleState(), edlBox->getToggleState());
    }), false);
}

void MainComponent::saveReportFiles (bool withHtml, bool withCsv, bool withEdl)
{
    if (! (withHtml || withCsv || withEdl))
        return;

    const auto stamp = juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M");
    const auto rate = logRate();
    const auto rules = eventLog.rules;
    const auto html = lastReportHtml;
    const auto reports = lastReports;
    auto chooser = std::make_shared<juce::FileChooser> (tr ("Save the report"),
                                                        juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                                                            .getChildFile ("SubGUARD report " + stamp + ".html"),
                                                        "*.html");

    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                          [chooser, html, reports, rate, rules, withHtml, withCsv, withEdl] (const juce::FileChooser& fc)
                          {
                              auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              // Always an .html file, whatever name was typed
                              if (! file.hasFileExtension ("html;htm"))
                                  file = file.withFileExtension ("html");

                              bool ok = ! withHtml || file.replaceWithText (juce::String::fromUTF8 (html.c_str()));

                              for (const auto& r : reports)
                              {
                                  EventLog reelLog;
                                  reelLog.rules = rules;

                                  for (const auto& e : r.events)
                                      reelLog.add (e);

                                  const auto base = file.getFileNameWithoutExtension() + " - " + juce::File::createLegalFileName (juce::String::fromUTF8 (r.name.c_str()));

                                  if (withCsv)
                                      ok = file.getSiblingFile (base + ".csv").replaceWithText (juce::String::fromUTF8 (reelLog.toCsv (rate, r.name).c_str())) && ok;

                                  if (withEdl)
                                      ok = file.getSiblingFile (base + ".edl").replaceWithText (juce::String::fromUTF8 (reelLog.toEdlMarkers (rate, r.name).c_str())) && ok;
                              }

                              if (! ok)
                                  juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, tr ("Export"),
                                                                          tr ("Could not write ") + file.getFullPathName());
                              else
                                  file.getParentDirectory().revealToUser();     // shows where the files are
                          });
}

void MainComponent::exportLogCsv()  { exportLog (false); }
void MainComponent::exportLogEdl()  { exportLog (true); }

void MainComponent::exportLog (bool edl)
{
    eventLog.flush();
    const auto stamp = juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M");
    const auto name = "SubGUARD log " + stamp + (edl ? ".edl" : ".csv");
    auto chooser = std::make_shared<juce::FileChooser> (edl ? tr ("Export markers (EDL)") : tr ("Export the event log (CSV)"),
                                                        juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (name),
                                                        edl ? "*.edl" : "*.csv");
    const auto rate = logRate();
    const auto title = "SubGUARD " + stamp.toStdString();
    const auto text = edl ? eventLog.toEdlMarkers (rate, title) : eventLog.toCsv (rate, title);

    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                          [chooser, text] (const juce::FileChooser& fc)
                          {
                              const auto file = fc.getResult();

                              if (file != juce::File() && ! file.replaceWithText (juce::String::fromUTF8 (text.c_str())))
                                  juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, tr ("Export"),
                                                                          tr ("Could not write ") + file.getFullPathName());
                          });
}

void MainComponent::updateStatus (const juce::String& error)
{
    juce::String text;
    auto colour = theme::text;

    if (analysis.isTestSource() && error.isEmpty())
    {
        statusLabel.setText (tr ("Built-in test signals, 48 kHz (Test tab)"), juce::dontSendNotification);
        statusLabel.setColour (juce::Label::textColourId, juce::Colour (0xff7ed957));
        return;
    }

    if (error.isNotEmpty())
    {
        text = tr ("Error: ") + error;
        colour = juce::Colour (0xffff6b6b);
    }
    else if (auto* device = deviceManager.getCurrentAudioDevice())
    {
        const int active = device->getActiveInputChannels().countNumberOfSetBits();
        text = juce::String (active) + " ch @ " + juce::String ((int) device->getCurrentSampleRate()) + " Hz";

        if (active < channelsNeeded())
        {
            text = tr ("Needs ") + juce::String (channelsNeeded()) + tr (" channels, device gives ") + juce::String (active);
            colour = juce::Colour (0xffffb347);
        }
    }
    else
    {
        text = tr ("No input device open");
        colour = juce::Colour (0xffffb347);
    }

    statusLabel.setText (text, juce::dontSendNotification);
    statusLabel.setColour (juce::Label::textColourId, colour);
}

void MainComponent::changeListenerCallback (juce::ChangeBroadcaster*)
{
    refreshDeviceList();
    updateStatus();
}

PlaybackSimulator::Level MainComponent::currentLevel() const
{
    if (levelButtons[0].getToggleState())   return PlaybackSimulator::Level::soft;
    if (levelButtons[1].getToggleState())   return PlaybackSimulator::Level::medium;
    return PlaybackSimulator::Level::strong;
}

AlertTracker::Options MainComponent::alertOptions() const
{
    AlertTracker::Options o;
    o.threshold = PlaybackSimulator::alertThreshold (currentLevel());
    o.decaySeconds = decay.value();
    o.outOfPhaseOnly = alertModeBox.getSelectedId() == 2;
    o.levelWeighted = levelWeightToggle.getToggleState();
    return o;
}

TransientSettings MainComponent::currentTransientSettings() const
{
    TransientSettings t;
    t.enabled = transientToggle.getToggleState();
    t.attack = tAttack.value();
    t.hold = tHoldProfile.value();
    t.release = tRelease.value();
    t.sensitivity = tSensitivity.value();
    t.searchMs = tSearch.value();
    t.minMatch = tMatch.value();
    return t;
}

void MainComponent::applyTransientSettings()
{
    const auto t = currentTransientSettings();
    analysis.setTransientSettings (t);

    transientStrip.setActive (t.enabled);
    transientStrip.setMinMatch (t.minMatch);
    transientStrip.setHoldSeconds (tHold.value());
}

double MainComponent::windowSeconds() const
{
    const double windows[] = { 0.5, 1.0, 2.0 };
    return windows[juce::jlimit (0, 2, windowBox.getSelectedId() - 1)];
}

void MainComponent::setListeningLevel (double dbC)
{
    listeningDbC = juce::jlimit (60.0, 100.0, std::round (dbC));
    listeningButton.setButtonText (tr ("Listening ") + juce::String ((int) listeningDbC) + " dB(C)");
    simulator.tuning.listeningLevelDbC = listeningDbC;
    resized();      // the button's width follows its text
}

void MainComponent::showListeningMenu()
{
    // 76 to 85 dB(C), the levels of dubbing stages, stand out; the rest is dimmed. From 60 (a shop) to 100
    // (a loud venue); above 90 the ISO 226 contours are extrapolated (the standard stops at 90 phon)
    juce::PopupMenu menu;
    menu.addSectionHeader (tr ("Listening level: a screen channel at -20 dBFS RMS gives"));

    for (int db : { 100, 95, 92, 91, 90, 89, 88, 87, 86, 85, 84, 83, 82, 81, 80, 79, 78, 77, 76, 75, 74, 73, 72, 71, 70, 68, 65, 62, 60 })
    {
        juce::PopupMenu::Item item (juce::String (db) + " dB(C)" + (db == 85 ? tr ("   cinema calibration") : ""));
        item.itemID = db;
        item.isTicked = db == (int) listeningDbC;
        item.colour = (db >= 76 && db <= 85) ? juce::Colours::white : juce::Colour (0xff8a8a8a);
        menu.addItem (item);
    }

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&listeningButton),
                        [safe = juce::Component::SafePointer<MainComponent> (this)] (int chosen)
                        {
                            if (safe != nullptr && chosen > 0)
                                safe->setListeningLevel (chosen);
                        });
}

//==============================================================================
std::vector<LabelledSlider*> MainComponent::devSliders()
{
    return { &dTolSoft, &dTolMedium, &dTolStrong, &dLate, &dEarly, &dCeiling,
             &dLevelWeight, &dWorstWeight, &dWorstShare, &dDips };
}

void MainComponent::applyDevSettings()
{
    auto& t = simulator.tuning;
    t.toleranceDb = { { dTolSoft.value(), dTolMedium.value(), dTolStrong.value() } };
    t.lateRelevance = dLate.value();
    t.earlyRelevance = dEarly.value();
    t.dependenceCeiling = dCeiling.value();
    t.levelDependenceWeight = dLevelWeight.value();
    t.roomWorstWeight = dWorstWeight.value();
    t.roomWorstShare = dWorstShare.value();
    t.dipAllowance = dDips.value();
    t.listeningLevelDbC = listeningDbC;
    t.zwicker = zwickerToggle.getToggleState();
}

void MainComponent::updateSpeakers()
{
    // A soloed group leaves the other out, a muted one is out whatever happens.
    // L and R go together: muting LR mutes L and R.
    bool anySolo = false;

    for (int g = 0; g < HeaderBar::numGroups; ++g)
        anySolo = anySolo || (header.group (g).isAvailable() && header.group (g).isSolo());

    std::array<bool, HeaderBar::numGroups> out {};

    for (int g = 0; g < HeaderBar::numGroups; ++g)
    {
        auto& speaker = header.group (g);
        out[(size_t) g] = ! speaker.isAvailable() || speaker.isMuted() || (anySolo && ! speaker.isSolo());
        speaker.setDimmed (out[(size_t) g] && speaker.isAvailable());
    }

    engineSettings.mute[0] = engineSettings.mute[2] = out[HeaderBar::groupLR];
    engineSettings.mute[1] = out[HeaderBar::groupCentre];
}

void MainComponent::timerCallback()
{
    const double nowSeconds = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const double dt = juce::jlimit (0.001, 0.25, nowSeconds - lastTick);
    lastTick = nowSeconds;

    if (testMode)
        testView.setState (analysis.isTestSource(), analysis.playingTest(), analysis.testSeconds());

    stageTick (dt);

    // Offline analysis: progress, then the report
    if (offlineJob != nullptr)
    {
        if (offlineJob->finished.load())
        {
            finishOfflineAnalysis();
        }
        else
        {
            const int reel = offlineJob->reel.load();

            if (reportWindow != nullptr)
                reportWindow->view.showProgress (tr ("Reel ") + juce::String (reel + 1) + " / " + juce::String (offlineJob->numReels()) + ": "
                                                     + offlineJob->reelName (reel) + "  " + juce::String (juce::roundToInt (100.0 * offlineJob->fraction.load())) + " %",
                                                 offlineJob->fraction.load());

            logView.setProgress (true, tr ("Reel ") + juce::String (reel + 1) + " / " + juce::String (offlineJob->numReels()) + ": "
                                           + offlineJob->reelName (reel) + "  " + juce::String (juce::roundToInt (100.0 * offlineJob->fraction.load())) + " %",
                                 offlineJob->fraction.load());
        }
    }

    if (logMode)
    {
        // The inputs LTC can be read on: the device's active inputs
        auto* device = deviceManager.getCurrentAudioDevice();
        const int inputs = device != nullptr ? device->getActiveInputChannels().countNumberOfSetBits() : 0;

        if (inputs != knownInputs)
        {
            knownInputs = inputs;
            logView.setChoices (ltcChannel, logRateChoice, sessionStart, inputs);
        }

        double now = 0.0;
        juce::String source;
        const bool ok = logClock (now, source);
        const auto rate = logRate();
        logView.setState (eventLog.events(), rate, ok ? juce::String (Timecode::labelOfSeconds (now, rate)) : juce::String ("--:--:--:--"), source, ok);
    }

    // Settings for the analysis thread: they apply from its next 20 ms step.
    // The spectrum is measured with a fixed 150 ms average; the Inertia
    // slider only smooths what is displayed.
    engineSettings.lfeGainDb = lfeGainToggle.getToggleState() ? lfeInBandGainDb : 0.0;
    engineSettings.tauSpectrum = 0.15;
    engineSettings.tauCorrelation = integration.value();
    analysis.setSettings (engineSettings);

    // A new analysis (other device rate, other window): the display starts afresh
    if (analysis.generation() != runnerGeneration)
    {
        runnerGeneration = analysis.generation();
        haveData = false;
        eventLog.flush();
        sessionStart += streamSeconds - sessionZero;     // the session clock carries on from where it was
        streamSeconds = sessionZero = 0.0;
        alerts.reset (0);
        shownFacade.clear();
        shownLfe.clear();

        for (auto& channel : curveInertia)
            channel.clear();

        updateStatus();
    }

    // The latest state the analysis published, and what accumulated since
    const auto runner = analysis.runner();
    const bool fresh = runner != nullptr && runner->take (snapshot);
    haveData = haveData || fresh;

    if (fresh)
    {
        streamSeconds += snapshot.audioSeconds;
        framePeak = snapshot.screenPeak;
        anyFramePeak = juce::jmax (snapshot.lfePeak, snapshot.screenPeak[0], snapshot.screenPeak[1], snapshot.screenPeak[2]);
        bassFramePeak = snapshot.bassPeak;
        waveMin = juce::jmin (waveMin, snapshot.waveMin);
        waveMax = juce::jmax (waveMax, snapshot.waveMax);
        waveSumSquares += snapshot.waveSumSquares;
        waveCount += snapshot.waveCount;
    }

    // Waveform of the history strip: one point every 125 ms
    waveClock += dt;

    if (waveClock >= HistoryStrip::secondsPerWavePoint)
    {
        waveClock -= HistoryStrip::secondsPerWavePoint;
        HistoryStrip::WavePoint point;
        point.lo = (float) waveMin;
        point.hi = (float) waveMax;
        point.rms = waveCount > 0 ? (float) std::sqrt (waveSumSquares / (double) waveCount) : 0.0f;
        history.pushWave (point);
        waveMin = waveMax = waveSumSquares = 0.0;
        waveCount = 0;
    }

    const double level = options.demoSignal ? 0.6
                       : input.isRunning() ? juce::jlimit (0.0, 1.0, (juce::Decibels::gainToDecibels ((double) input.level(), -200.0) + 60.0) / 60.0)
                                           : 0.0;
    header.setLevel (level);

    // Waveform of the history strip: the loudest peak of the column, -60 .. 0 dBFS
    historySample.level = juce::jmax (historySample.level,
                                      (float) juce::jlimit (0.0, 1.0, (juce::Decibels::gainToDecibels (anyFramePeak, -200.0) + 60.0) / 60.0));

    // Bass under 200 Hz against the loudest of the last seconds: the background follows it, slowly
    bassRecentPeak = juce::jmax (bassFramePeak, bassRecentPeak * std::exp (-dt / 6.0));
    {
        const double target = bassRecentPeak > 1e-6 ? std::pow (bassFramePeak / bassRecentPeak, 1.5) : 0.0;
        bassDrive += (target > bassDrive ? 1.0 - std::exp (-dt / 0.35) : 1.0 - std::exp (-dt / 1.6)) * (target - bassDrive);
    }

    header.setBass (bassDrive);
    header.advance (dt);

    {
        // How hard each group plays: L and R together, the centre
        std::array<double, HeaderBar::numGroups> peak {};
        peak[HeaderBar::groupLR] = juce::jmax (framePeak[0], framePeak[2]);
        peak[HeaderBar::groupCentre] = framePeak[1];

        for (int g = 0; g < HeaderBar::numGroups; ++g)
        {
            auto& recent = groupRecent[(size_t) g];
            auto& drive = groupDrive[(size_t) g];
            recent = juce::jmax (peak[(size_t) g], recent * std::exp (-dt / 3.0));
            const double target = recent > 1e-6 ? peak[(size_t) g] / recent : 0.0;     // under -120 dBFS: still
            drive += (target > drive ? 1.0 - std::exp (-dt / 0.015) : 1.0 - std::exp (-dt / 0.12)) * (target - drive);
            header.group (g).setDrive (drive);
        }
    }

    const auto alerting = alertOptions();

    if (haveData)
    {
        const auto& measured = snapshot.analysis;

        // Nothing in the LFE any more: the engine has cleared what it measured
        // against it (so that the next passage starts clean), but the display
        // is not wiped: alerts are held at their peak for a moment, then fade
        // with the Decay setting, so that a short LFE hit followed by digital
        // silence can still be read.
        if (snapshot.autoReset)
            snapshot.autoReset = false;

        alerts.update (measured, alerting, dt);

        // Spectrum as displayed: the measured one, smoothed by the Inertia slider (10 to 600 ms)
        {
            const double tau = 0.010 * std::pow (60.0, inertia.value() / 100.0);
            const double k = 1.0 - std::exp (-dt / tau);
            const auto smooth = [k] (std::vector<double>& shown, const std::vector<double>& now)
            {
                if (shown.size() != now.size())
                {
                    shown = now;
                    return;
                }

                for (size_t i = 0; i < now.size(); ++i)
                    shown[i] += k * (now[i] - shown[i]);
            };

            smooth (shownFacade, measured.facadeDb);
            smooth (shownLfe, measured.lfeDb);
            auto shown = measured;
            shown.facadeDb = shownFacade;
            shown.lfeDb = shownLfe;
            if (! displayFrozen)
                spectrum.update (shown, alerts, dt);
        }

        // Everything shown as a curve or a number goes through the display
        // inertia: flicker is averaged out, real changes are followed quickly.
        auto shownAlerts = alerts;

        for (size_t c = 0; c < 3; ++c)
        {
            auto& filters = curveInertia[c];
            filters.resize (alerts.curves[c].size());

            for (size_t i = 0; i < filters.size(); ++i)
                shownAlerts.curves[c][i] = filters[i].update (alerts.curves[c][i], dt);
        }

        if (! displayFrozen)
            correlation.update (measured, shownAlerts, alerting.threshold, alerting.outOfPhaseOnly);

        // Playback chains, robustness, LFE dependence, overlap
        ChainsInfo info;
        simulator.setEarStep (dt);      // the ear's time behaviour (Moore et al. 2018)
        info.translation = simulator.compute (measured, currentLevel(), lfeGainToggle.getToggleState() ? lfeInBandGainDb : 0.0);

        // Room Sim: a window only, outside the score; computed when shown
        if (roomMode)
            roomResult = roomSim.compute (measured, info.translation, simulator.tuning, currentLevel(),
                                          lfeGainToggle.getToggleState() ? lfeInBandGainDb : 0.0);

        info.sessionCorrelation = snapshot.globalCorrelation;
        info.sessionSeconds = snapshot.globalSeconds;
        auto& t = info.translation;

        if (! t.hasBass)
        {
            for (auto& filter : readoutInertia)
                filter.reset();

            chainInertia.clear();
            slowScore = -1.0;
            displayedScore = -1;
        }
        else
        {
            // The score shown is the short-term value itself (3 s, EBU Tech 3341), the one the
            // verdict reads offline: no display smoothing on it, so that the live number and the
            // report agree. Score speed (Dev, off by default) is the only option that slows it.
            // Score speed: an extra, plain smoothing on top, up to about ten seconds
            if (scoreSpeed.value() > 0.0 && slowScore >= 0.0)
                slowScore += (1.0 - std::exp (-dt / (10.0 * scoreSpeed.value() * scoreSpeed.value()))) * (t.robustness - slowScore);
            else
                slowScore = t.robustness;

            t.robustness = slowScore;
            t.interaction = readoutInertia[1].update (t.interaction, dt);
            t.dependence = readoutInertia[2].update (t.dependence, dt);
            t.lfeBalanceDb = readoutInertia[3].update (t.lfeBalanceDb, dt);
            t.lfeShare = readoutInertia[4].update (t.lfeShare, dt);
            t.levelDependence = readoutInertia[5].update (t.levelDependence, dt);
            chainInertia.resize (t.chains.size() * 2);

            for (size_t k = 0; k < t.chains.size(); ++k)
            {
                t.chains[k].changeDb = chainInertia[k * 2].update (t.chains[k].changeDb, dt);
                t.chains[k].penalty = chainInertia[k * 2 + 1].update (t.chains[k].penalty, dt);
            }

            displayedScore = juce::roundToInt (t.robustness);
        }

        // Event log: one observation per analysis step, stamped with the timecode
        if (fresh)
        {
            double now = 0.0;
            juce::String source;

            if (logClock (now, source))
            {
                const auto x = EventLog::observation (alerts, t, snapshot.events);
                eventLog.rules.minMatch = tMatch.value();
                eventLog.rules.french = currentLanguage() == Language::french;
                eventLog.observe (now, snapshot.audioSeconds, x);
            }
        }

        if (cards[chainsCard].isVisible() && ! displayFrozen)
            chainsView.update (info);

        if (cards[devCard].isVisible())
        {
            // What the listening level makes of the bass playing now, band by band
            devLoudness.set (t);
        }

        if (! displayFrozen)
            spectrum.setScore ((double) displayedScore);

        // Why: the term that costs the most (one or two), or a bass too quiet to judge
        if (! displayFrozen)
        {
            std::vector<std::pair<juce::String, juce::Colour>> reasons;

            if (t.hasBass && displayedScore >= 0)
            {
                double heard = 0.0;

                for (double v : t.bandAudible)
                    heard = juce::jmax (heard, v);

                const auto colourFor = [] (double loss)
                {
                    // Under 50: out of the norms (red); under 75: within them, not perfect (orange)
                    return loss > 0.5 ? juce::Colour (0xffff6b5b) : loss > 0.25 ? juce::Colour (0xffffa24a) : juce::Colour (0xff7fd18b);
                };

                if (heard < 0.5)       // under the median listener's threshold (ISO 226, ISO 28961)
                {
                    reasons.push_back ({ tr ("Bass barely heard at ") + juce::String ((int) listeningDbC)
                                             + tr (" dB(C): little to judge. The Phase Alert shows the phase whatever the level."),
                                         theme::text });
                }
                else
                {
                    struct Factor { double loss; juce::String text; };
                    std::vector<Factor> factors;
                    const auto percent = [] (double v) { return juce::String (juce::roundToInt (100.0 * v)) + " %"; };

                    // The LFE dependence: the bands that become inaudible without the LFE (detectability)
                    {
                        const char* bandNames[] = { "20-30 Hz", "30-60 Hz", "60-90 Hz", "90-120 Hz" };
                        juce::StringArray lost;

                        for (const auto& c : t.chains)
                            if (c.kind == ChainResult::Kind::stereo)
                                for (int b = 0; b < ChainResult::numBands; ++b)
                                    if (c.bandRated[(size_t) b] > 0.0)
                                        lost.add (bandNames[b]);

                        factors.push_back ({ t.dependence, tr ("Without the LFE, inaudible: ") + lost.joinIntoString (", ")
                                                               + tr ("; the LFE carries ") + percent (t.lfeShare) + tr (" of the bass") });
                    }

                    // The worst system, by its band that moves most
                    juce::String worst;

                    if (t.worstChain >= 0 && (size_t) t.worstChain < t.chains.size())
                    {
                        const auto& c = t.chains[(size_t) t.worstChain];
                        const double db = std::abs (c.minChangeDb) > std::abs (c.maxChangeDb) ? c.minChangeDb : c.maxChangeDb;
                        worst = tr (juce::String (c.name)) + " (" + (db >= 0.0 ? "+" : "") + juce::String (db, 1) + " dB)";
                    }

                    factors.push_back ({ t.interaction, tr ("LFE and screen interfere") + (worst.isNotEmpty() ? tr (": worst on ") + worst : juce::String()) });
                    factors.push_back ({ simulator.tuning.levelDependenceWeight * t.levelDependence,
                                         tr ("A subwoofer set off its level moves the bass (mean ") + juce::String (t.levelMeanDb, 1) + " dB)" });

                    std::sort (factors.begin(), factors.end(), [] (const Factor& x, const Factor& y) { return x.loss > y.loss; });

                    for (const auto& f : factors)
                        if (f.loss > 0.0 && reasons.size() < 2)
                            reasons.push_back ({ f.text, colourFor (f.loss) });
                }
            }

            spectrum.setScoreReasons (std::move (reasons));
        }

        if (roomMode && ! displayFrozen)
        {
            roomView.update (roomResult, (double) displayedScore, t.hasBass && displayedScore >= 0);
            layoutRoomView();      // as tall as its rows (a row more or less, a description that wraps)
        }
        if (! displayFrozen)
            spectrum.setOverlap ({ { t.overlap[0].amount, t.overlap[1].amount, t.overlap[2].amount } });

        // History: the strongest value of each indicator over the column
        double alert = 0.0;
        bool outOfPhase = false;

        for (size_t i = 0; i < alerts.heatLevel.size(); ++i)
            if (alerts.heatLevel[i] > alert)
            {
                alert = alerts.heatLevel[i];
                outOfPhase = alerts.heatSign[i] < 0.0;
            }

        if ((float) alert > historySample.alert)
        {
            historySample.alert = (float) alert;
            historySample.outOfPhase = outOfPhase;
        }

        if (t.hasBass)
        {
            const auto score = (float) (t.robustness / 100.0);
            historySample.score = historySample.scored ? juce::jmin (historySample.score, score) : score;
            historySample.scored = true;
            historySample.dependence = juce::jmax (historySample.dependence,
                                                   (float) juce::jlimit (0.0, 1.0, (t.lfeShare - 0.5) / 0.5));
        }
    }

    historyClock += dt;

    if (historyClock >= HistoryStrip::secondsPerColumn)
    {
        historyClock -= HistoryStrip::secondsPerColumn;
        history.push (historySample);
        historySample = {};
    }

    // Transient engine: one event per attack of the mix
    for (const auto& event : snapshot.events)
    {
        transientStrip.show (event);

        // A fault lights the screen speakers that carry the attack (within 20 dB of the loudest), not the silent ones
        if (transientStrip.isFault (event))
        {
            const double loudest = juce::jmax (framePeak[0], framePeak[1], framePeak[2]);

            if (juce::jmax (framePeak[0], framePeak[2]) >= 0.1 * loudest && loudest > 0.0)
                groupFlash[HeaderBar::groupLR] = 1.0;

            if (framePeak[1] >= 0.1 * loudest && loudest > 0.0)
                groupFlash[HeaderBar::groupCentre] = 1.0;
        }
    }

    {
        HistoryStrip::WavePoint live;
        live.lo = (float) waveMin;
        live.hi = (float) waveMax;
        history.setClock (historyClock, waveClock, historySample, live);
    }
    snapshot.events.clear();        // each event is shown once
    transientStrip.advance (dt);
    // The lamps: L and R share one (the stronger)
    {
        const double lamps[HeaderBar::numGroups] = { juce::jmax (alerts.speakerLevel[0], alerts.speakerLevel[2]), alerts.speakerLevel[1] };

        for (int g = 0; g < HeaderBar::numGroups; ++g)
        {
            auto& flash = groupFlash[(size_t) g];
            flash = juce::jmax (0.0, flash - dt / 0.6);
            header.group (g).setLevel (juce::jmax (lamps[g], flash));
        }
    }

    if (options.snapshotFile != juce::File() && ++framesShown == snapshotFrames)
    {
        const auto image = createComponentSnapshot (getLocalBounds());
        options.snapshotFile.deleteFile();
        juce::FileOutputStream stream (options.snapshotFile);

        if (stream.openedOk())
            juce::PNGImageFormat().writeImageToStream (image, stream);

        juce::JUCEApplicationBase::quit();
    }
}

//==============================================================================
void MainComponent::loadState()
{
    auto* settings = properties.getUserSettings();

    if (settings == nullptr || options.demoSignal)
        return;

    restoring = true;
    formatBox.setSelectedId (settings->getIntValue ("format", 1), juce::dontSendNotification);
    fpsBox.setSelectedId (settings->getIntValue ("fps", 60), juce::dontSendNotification);
    windowBox.setSelectedId (settings->getIntValue ("window", 2), juce::dontSendNotification);
    lfeGainToggle.setToggleState (settings->getBoolValue ("lfeGainEverywhere", true), juce::dontSendNotification);
    zwickerToggle.setToggleState (settings->getBoolValue ("zwickerLoudness", false), juce::dontSendNotification);

    {
        const char* keys[] = { "devTolSoft", "devTolMedium", "devTolStrong", "devLate", "devEarly", "devCeiling",
                               "devLevelWeight", "devRoomWorstWeight", "devRoomWorstShare", "devDipAllowance" };
        int index = 0;

        for (auto* slider : devSliders())
        {
            const auto* key = keys[index++];

            // Values saved before the sourced defaults (version 2) are dropped: they would bring the old guesses back
            if (settings->getIntValue ("devVersion", 1) >= devSettingsVersion && settings->containsKey (key))
                slider->setValue (settings->getDoubleValue (key));
        }

        applyDevSettings();
    }
    inertia.setValue (settings->getDoubleValue ("inertia", 50.0));
    integration.setValue (settings->getDoubleValue ("integration", 2.0));
    // Medium is the reference: a level saved before it was (key "alertSensitivity") is not brought back
    levelButtons[(size_t) juce::jlimit (0, 2, settings->getIntValue ("level", 2) - 1)].setToggleState (true, juce::dontSendNotification);
    decay.setValue (settings->getDoubleValue ("decay", 1.0));
    scoreSpeed.setValue (settings->getDoubleValue ("scoreSpeed", 0.0));


    setListeningLevel (settings->getDoubleValue ("listeningLevel", settings->getDoubleValue ("devListening", 85.0)));
    ltcChannel = juce::jlimit (-1, 255, settings->getIntValue ("ltcChannel", -1));
    logRateChoice = juce::jlimit (-1, (int) FrameRate::numRates - 1, settings->getIntValue ("logRate", -1));
    sessionStart = juce::jlimit (0.0, 86399.0, settings->getDoubleValue ("logStart", 3600.0));
    input.setLtcChannel (ltcChannel);
    logView.setChoices (ltcChannel, logRateChoice, sessionStart, juce::jmax (0, knownInputs));
    transientToggle.setToggleState (settings->getBoolValue ("transientCheck", false), juce::dontSendNotification);
    tAttack.setValue (settings->getDoubleValue ("transientAttack", 40.0));
    tHoldProfile.setValue (settings->getDoubleValue ("transientHoldProfile", 25.0));
    tRelease.setValue (settings->getDoubleValue ("transientRelease", 50.0));
    tSensitivity.setValue (settings->getDoubleValue ("transientSensitivity", 70.0));
    tSearch.setValue (settings->getDoubleValue ("transientSearchMs", 250.0));
    tMatch.setValue (settings->getDoubleValue ("transientMinMatch", 0.3));
    tHold.setValue (settings->getDoubleValue ("transientHold", 4.0));
    applyTransientSettings();
    rangeBox.setSelectedId (settings->getIntValue ("levelRange", 96), juce::dontSendNotification);
    alertModeBox.setSelectedId (settings->getIntValue ("alertMode", 1), juce::dontSendNotification);
    peakHoldToggle.setToggleState (settings->getBoolValue ("peakHold", true), juce::dontSendNotification);
    tiltToggle.setToggleState (settings->getBoolValue ("tilt", false), juce::dontSendNotification);
    levelWeightToggle.setToggleState (settings->getBoolValue ("levelWeighted", false), juce::dontSendNotification);
    spectrum.setFloorDb (-(double) rangeBox.getSelectedId());
    spectrum.setPeakHold (peakHoldToggle.getToggleState());
    spectrum.setTilt (tiltToggle.getToggleState());
    restoring = false;
}

void MainComponent::saveState()
{
    auto* settings = properties.getUserSettings();

    if (settings == nullptr || options.demoSignal)
        return;

    settings->setValue ("format", formatBox.getSelectedId());
    settings->setValue ("fps", fpsBox.getSelectedId());
    settings->setValue ("window", windowBox.getSelectedId());
    settings->setValue ("lfeGainEverywhere", lfeGainToggle.getToggleState());
    settings->setValue ("zwickerLoudness", zwickerToggle.getToggleState());

    {
        const char* keys[] = { "devTolSoft", "devTolMedium", "devTolStrong", "devLate", "devEarly", "devCeiling",
                               "devLevelWeight", "devRoomWorstWeight", "devRoomWorstShare", "devDipAllowance" };
        int index = 0;

        for (auto* slider : devSliders())
            settings->setValue (keys[index++], slider->value());

        settings->setValue ("devVersion", devSettingsVersion);

        for (const char* gone : { "devInfraWeight", "devInfraLo", "devInfraHi", "devLevelRed", "devInfraHz", "devInfraOrder", "devHighPass" })
            settings->removeValue (gone);
    }
    settings->setValue ("inertia", inertia.value());
    settings->setValue ("integration", integration.value());
    settings->setValue ("level", (int) currentLevel() + 1);
    settings->removeValue ("alertSensitivity");
    settings->setValue ("decay", decay.value());
    settings->setValue ("scoreSpeed", scoreSpeed.value());

    settings->removeValue ("roomSelection");
    settings->removeValue ("roomPro");
    settings->setValue ("listeningLevel", listeningDbC);
    settings->setValue ("ltcChannel", ltcChannel);
    settings->setValue ("logRate", logRateChoice);
    settings->setValue ("logStart", sessionStart);
    settings->setValue ("transientCheck", transientToggle.getToggleState());
    settings->setValue ("transientAttack", tAttack.value());
    settings->setValue ("transientHoldProfile", tHoldProfile.value());
    settings->setValue ("transientRelease", tRelease.value());
    settings->setValue ("transientSensitivity", tSensitivity.value());
    settings->setValue ("transientSearchMs", tSearch.value());
    settings->setValue ("transientMinMatch", tMatch.value());
    settings->setValue ("transientHold", tHold.value());
    settings->setValue ("levelRange", rangeBox.getSelectedId());
    settings->setValue ("alertMode", alertModeBox.getSelectedId());
    settings->setValue ("peakHold", peakHoldToggle.getToggleState());
    settings->setValue ("tilt", tiltToggle.getToggleState());
    settings->setValue ("levelWeighted", levelWeightToggle.getToggleState());

    if (auto xml = deviceManager.createStateXml())
        settings->setValue ("audioDevice", xml.get());

    settings->saveIfNeeded();
}

} // namespace subguard
