// The offline analysis in its own window: the progress while the reels are
// analysed, then the HTML report shown as it is (system web view), with a
// button to save it (and the CSV / EDL next to it) and one to analyse more.

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_gui_extra/juce_gui_extra.h>

#include "Lang.h"
#include "Widgets.h"

namespace subguard
{

class ReportView : public juce::Component
{
public:
    ReportView()
    {
        status.setFont (uiFont (14.0f, true));
        status.setColour (juce::Label::textColourId, theme::text);
        addAndMakeVisible (status);
        addAndMakeVisible (progressBar);
        progressBar.setVisible (false);

        for (auto* b : { &analyseButton, &saveButton, &cancelButton })
            addAndMakeVisible (*b);

        saveButton.setEnabled (false);
        cancelButton.setVisible (false);

        // The analysis settings, shown and chosen here (the report states them)
        levelBox.addItem (tr ("Soft (3 dB)"), 1);
        levelBox.addItem (tr ("Medium (2 dB, reference)"), 2);
        levelBox.addItem (tr ("Strong (1 dB)"), 3);
        levelBox.setSelectedId (2, juce::dontSendNotification);
        levelBox.setTooltip (tr ("Tolerance of the verdict (SMPTE ST 202). Medium is the reference."));
        lfeGainBox.setToggleState (true, juce::dontSendNotification);
        lfeGainBox.setTooltip (tr ("The LFE played 10 dB above a screen channel, as in a cinema (SMPTE RP 200). Off: taken as recorded."));
        listeningBox.addItem ("85 dB(C) (SMPTE RP 200, cinema)", 85);
        listeningBox.addItem ("82 dB(C)", 82);
        listeningBox.addItem ("79 dB(C)", 79);
        listeningBox.setSelectedId (85, juce::dontSendNotification);
        listeningBox.setTooltip (tr ("Sound pressure of a screen channel playing -20 dBFS RMS: what is heard, and how loud."));

        for (auto* c : { (juce::Component*) &levelBox, (juce::Component*) &lfeGainBox, (juce::Component*) &listeningBox })
            addAndMakeVisible (*c);
        analyseButton.onClick = [this] { if (onAnalyse) onAnalyse(); };
        saveButton.onClick = [this] { if (onSave) onSave(); };
        cancelButton.onClick = [this] { if (onCancel) onCancel(); };
        addAndMakeVisible (browser);
        setSize (1180, 820);
    }

    std::function<void()> onAnalyse, onSave, onCancel;

    int levelChoice() const             { return levelBox.getSelectedId() - 1; }        // 0 Soft, 1 Medium, 2 Strong
    bool lfeGainChoice() const          { return lfeGainBox.getToggleState(); }
    double listeningChoice() const      { return (double) listeningBox.getSelectedId(); }

    /** Starts from the live settings, so that the report and the live score are read alike. */
    void setChoices (int level, bool lfeGain, double listeningDbC)
    {
        levelBox.setSelectedId (juce::jlimit (0, 2, level) + 1, juce::dontSendNotification);
        lfeGainBox.setToggleState (lfeGain, juce::dontSendNotification);

        if (const int id = juce::roundToInt (listeningDbC); listeningBox.indexOfItemId (id) >= 0)
            listeningBox.setSelectedId (id, juce::dontSendNotification);
    }

    /** While the reels are analysed. */
    void showProgress (const juce::String& text, double fraction)
    {
        progress = juce::jlimit (0.0, 1.0, fraction);
        status.setText (text, juce::dontSendNotification);
        progressBar.setVisible (true);
        cancelButton.setVisible (true);
        analyseButton.setEnabled (false);
        saveButton.setEnabled (false);
    }

    /** The report, as written to a file. */
    void showReport (const juce::File& html, const juce::String& text)
    {
        progressBar.setVisible (false);
        cancelButton.setVisible (false);
        analyseButton.setEnabled (true);
        saveButton.setEnabled (html.existsAsFile());
        status.setText (text, juce::dontSendNotification);

        if (html.existsAsFile())
            browser.goToURL (juce::URL (html).toString (false));
    }

    void stopped (const juce::String& text)
    {
        progressBar.setVisible (false);
        cancelButton.setVisible (false);
        analyseButton.setEnabled (true);
        status.setText (text, juce::dontSendNotification);
    }

    void paint (juce::Graphics& g) override     { g.fillAll (theme::window); }

    void resized() override
    {
        auto r = getLocalBounds();
        auto settings = r.removeFromTop (40).reduced (10, 6);
        levelBox.setBounds (settings.removeFromLeft (230));
        settings.removeFromLeft (10);
        lfeGainBox.setBounds (settings.removeFromLeft (130));
        settings.removeFromLeft (10);
        listeningBox.setBounds (settings.removeFromLeft (260));
        auto bar = r.removeFromTop (44).reduced (10, 8);
        analyseButton.setBounds (bar.removeFromLeft (150));
        bar.removeFromLeft (8);
        saveButton.setBounds (bar.removeFromLeft (170));
        bar.removeFromLeft (8);
        cancelButton.setBounds (bar.removeFromRight (100));
        bar.removeFromRight (8);
        progressBar.setBounds (bar.removeFromRight (260));
        bar.removeFromRight (8);
        status.setBounds (bar);
        browser.setBounds (r);
    }

private:
    double progress = 0.0;
    juce::Label status { {}, tr ("Choose the files to analyse: one multichannel file per reel, or one mono file per channel.") };
    juce::ProgressBar progressBar { progress };
    juce::TextButton analyseButton { tr ("Analyse files...") }, saveButton { tr ("Save the report...") }, cancelButton { tr ("Stop") };
    juce::WebBrowserComponent browser;
    juce::ComboBox levelBox, listeningBox;
    juce::ToggleButton lfeGainBox { tr ("LFE +10 dB") };
};

class ReportWindow : public juce::DocumentWindow
{
public:
    ReportWindow()
        : juce::DocumentWindow (tr ("SubGUARD - offline analysis"), theme::window, juce::DocumentWindow::allButtons)
    {
        setUsingNativeTitleBar (true);
        setContentNonOwned (&view, true);
        setResizable (true, true);
        centreWithSize (view.getWidth(), view.getHeight());
    }

    void closeButtonPressed() override      { setVisible (false); }

    ReportView view;
};

} // namespace subguard
