#pragma once
#include <juce_gui_extra/juce_gui_extra.h>
#include "PluginProcessor.h"
#include "UiBridge.h"

// Interfaccia grafica FORGE KICK: pagina HTML (cartella ui/) dentro un WebView,
// collegata ai parametri tramite UiBridge.
class WebEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit WebEditor (FoldProcessor&);
    ~WebEditor() override;
    void resized() override { web.setBounds (getLocalBounds()); }
    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff121314)); }

    static constexpr int baseW = 1472, baseH = 680;

private:
    void timerCallback() override;
    void onUi (const juce::var& msg);
    std::optional<juce::WebBrowserComponent::Resource> getResource (const juce::String& url);

    FoldProcessor& proc;
    UiBridge bridge;
    bool ready = false;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::WebBrowserComponent web;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WebEditor)
};
