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

        analyseButton.onClick = [this] { if (onAnalyse) onAnalyse(); };
        saveButton.onClick = [this] { if (onSave) onSave(); };
        cancelButton.onClick = [this] { if (onCancel) onCancel(); };
        addAndMakeVisible (browser);
        setSize (1180, 820);
    }

    std::function<void()> onAnalyse, onSave, onCancel;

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
